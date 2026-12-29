//! Everything the CLI does with the Olaf C core: one runner/stream-processor
//! lifecycle (`Session.run`) and the store / query / delete / cache
//! operations built on it, plus read-only database access. Only the public
//! core API (src/*.h) is used.
const Input = @import("audio.zig").Input;
const paths = @import("olaf_cli_paths.zig");
const std = @import("std");
const Io = std.Io;
const debug = std.log.scoped(.olaf_cli_session).debug;

const core = @import("olaf_cli_core.zig");
const c = core.c;
const output = @import("olaf_cli_output.zig");
const olaf_cli_config = @import("olaf_cli_config.zig");
const olaf_cli_util = @import("olaf_cli_util.zig");
const sven = @import("olaf_cli_sven.zig");

const Config = olaf_cli_config.Config;

pub const Match = output.Match;

// C clock() counts CPU time across all workers. Time each operation with
// a monotonic clock so overlapping files do not charge one another.
fn now() Io.Timestamp {
    return Io.Clock.awake.now(olaf_cli_util.defaultIo());
}

fn elapsed(start: Io.Timestamp) f64 {
    return @as(f64, @floatFromInt(start.durationTo(now()).toNanoseconds())) / std.time.ns_per_s;
}

/// Per-file processing statistics.
pub const RunStats = struct {
    audio_seconds: f64,
    elapsed_seconds: f64,
    fingerprints: usize,
};

pub const Mode = enum(c_int) {
    query = c.OLAF_RUNNER_MODE_QUERY,
    store = c.OLAF_RUNNER_MODE_STORE,
    delete = c.OLAF_RUNNER_MODE_DELETE,
    cache = c.OLAF_RUNNER_MODE_CACHE,
};

// ---------------------------------------------------------------------------
// Match sink: the core reports matches through a plain C callback without a
// user-data pointer, so the destination lives in a thread-local. The callback
// runs synchronously inside olaf_stream_processor_process on the same thread.
// ---------------------------------------------------------------------------

pub const Sink = struct {
    root: []const u8 = "",
    short: bool = false,
    /// Drop matches against this id (self-matches in dedup); 0 = keep all.
    exclude: u32 = 0,
    target: union(enum) {
        /// Print CSV rows as they are reported (the matchCount == 0 "no
        /// results" row too, so every query has an end marker).
        print: output.QueryInfo,
        /// Collect real matches (paths copied into `allocator`).
        collect: struct { allocator: std.mem.Allocator, list: *std.ArrayList(Match) },
    },
    err: ?anyerror = null,
    /// Whether a CSV row was printed (see `query`).
    printed: bool = false,
    /// CSV header to print before the first row, for pipelines that do not print one.
    header: ?[]const u8 = null,
};

threadlocal var current_sink: ?*Sink = null;

fn resultCallback(
    match_count: c_int,
    query_start: f32,
    query_stop: f32,
    path: [*c]const u8,
    match_identifier: u32,
    reference_start: f32,
    reference_stop: f32,
) callconv(.c) void {
    const sink = current_sink orelse return;
    if (sink.exclude != 0 and match_count > 0 and match_identifier == sink.exclude) return;
    const m = Match{
        .match_count = match_count,
        .query_start = query_start,
        .query_stop = query_stop,
        .path = if (path) |p| std.mem.span(p) else "",
        .match_identifier = match_identifier,
        .reference_start = reference_start,
        .reference_stop = reference_stop,
    };
    deliver(sink, m);
}

fn aligned(result: [*c]const c.struct_Olaf_Alignment_Result, path: [*c]const u8, step: f64) callconv(.c) void {
    const sink = current_sink orelse return;
    const r = result.*;
    if (sink.exclude != 0 and r.id == sink.exclude) return;
    const q0 = step * @as(f64, @floatFromInt(r.query_start));
    const q1 = step * @as(f64, @floatFromInt(r.query_stop));
    deliver(sink, .{ .match_count = @intCast(r.count), .query_start = @floatCast(q0), .query_stop = @floatCast(q1), .path = std.mem.span(path), .match_identifier = r.id, .reference_start = @floatCast(r.offset * step + r.time_factor * q0), .reference_stop = @floatCast(r.offset * step + r.time_factor * q1), .extended = true, .time_factor = r.time_factor, .pitch_factor = r.pitch_factor, .reference_offset = r.offset * step, .coverage = r.coverage, .score = r.score, .ambiguous = r.ambiguous, .alternative_reference_offset = r.alternative_offset * step, .alternative_score = r.alternative_score });
}

/// The header precedes the first row. A query that fails before that prints nothing.
fn printHeader(sink: *Sink) void {
    if (sink.header) |header| olaf_cli_util.print("{s}", .{header});
    sink.header = null;
}

fn failure(input: ?Input, other: anyerror) anyerror {
    return if (input) |i| i.reason(other) else other;
}

fn deliver(sink: *Sink, raw: Match) void {
    var m = raw;
    var buffer: [std.fs.max_path_bytes + 512]u8 = undefined;
    var fba = std.heap.FixedBufferAllocator.init(&buffer);
    m.path = paths.display(fba.allocator(), sink.root, raw.path, sink.short) catch |err| {
        sink.err = err;
        return;
    };
    m.label = paths.isLabel(raw.path);
    switch (sink.target) {
        .print => |q| {
            printHeader(sink);
            output.writeMatchRow(q, m);
            sink.printed = true;
        },
        .collect => |col| {
            if (m.match_count == 0) return; // the "no results" sentinel
            var owned = m;
            owned.path = col.allocator.dupe(u8, m.path) catch |e| {
                sink.err = e;
                return;
            };
            if (paths.relative(raw.path)) |sub| owned.relative_path = owned.path[owned.path.len - sub.len ..];
            col.list.append(col.allocator, owned) catch |e| {
                col.allocator.free(owned.path);
                sink.err = e;
            };
        },
    }
}

pub fn freeMatches(allocator: std.mem.Allocator, matches: []Match) void {
    for (matches) |m| allocator.free(m.path);
    allocator.free(matches);
}

// ---------------------------------------------------------------------------
// Session: C config + the single runner / stream processor lifecycle
// ---------------------------------------------------------------------------

pub const RunOptions = struct {
    live: bool = false,
    /// CACHE mode output files; ownership passes to the core, which closes
    /// them (also when the audio cannot be opened, see `run`).
    cache_files: ?struct { fingerprints: *c.FILE, meta: *c.FILE } = null,
    sink: ?*Sink = null,
    /// CSV header the core prints before each block of results.
    header: ?[:0]const u8 = null,
    /// Suppress the core's human-readable summary line on stderr.
    suppress_summary: bool = false,
};

fn strategy(cfg: *const Config) c_int {
    if (std.mem.eql(u8, cfg.preset, "robust")) return 4;
    if (std.mem.eql(u8, cfg.preset, "gabor-triplet")) return 3;
    if (std.mem.eql(u8, cfg.preset, "gabor-pair")) return 2;
    return 0;
}

/// Versioned, fixed-width extraction settings only. Separate matcher calibration
/// and query options can reuse the same fingerprint index.
pub fn extractionProfile(cfg: *const Config) [64:0]u8 {
    if (sven.selected(cfg)) return sven.profile();
    const g = strategy(cfg);
    const common = [_]u32{ 1, @intCast(g), cfg.target_sample_rate, cfg.audio_step_size, cfg.filter_size_time, cfg.filter_size_frequency, @bitCast(cfg.min_event_point_magnitude) };
    const fft = [_]u32{ cfg.number_of_eps_per_fp, cfg.audio_block_size, cfg.min_frequency_bin, cfg.max_frequency_bin, cfg.max_event_points, cfg.event_point_threshold, cfg.max_event_point_usages, cfg.min_time_distance, cfg.max_time_distance, cfg.min_freq_distance, cfg.max_freq_distance, cfg.max_fingerprints, @intFromBool(cfg.sqrt_magnitude), @intFromBool(cfg.use_magnitude_info) };
    const log = [_]u32{ cfg.bands_per_octave, cfg.minimum_frequency, cfg.maximum_frequency, cfg.reference_frequency };
    var hash = std.crypto.hash.sha2.Sha256.init(.{});
    for (common) |v| hash.update(&@as([4]u8, @bitCast(std.mem.nativeToLittle(u32, v))));
    const settings: []const u32 = if (g == 0) &fft else &log;
    for (settings) |v| hash.update(&@as([4]u8, @bitCast(std.mem.nativeToLittle(u32, v))));
    // Ranked FFT triplets store the two strongest target pairs per anchor.
    if (g == 0 and cfg.number_of_eps_per_fp == 3) hash.update("ranked-triplets-2-same-bin-power-fine-gap");
    // Keep v1 byte-for-byte for the historical five hashes per anchor.
    if (g == 4 and cfg.robust_index_triplets != 5)
        hash.update(&@as([4]u8, @bitCast(std.mem.nativeToLittle(u32, cfg.robust_index_triplets))));
    var result: [64:0]u8 = @splat(0);
    @memcpy(result[0..64], &std.fmt.bytesToHex(hash.finalResult(), .lower));
    return result;
}

pub const Session = struct {
    profile: [64:0]u8,
    gabor: c.Olaf_Gabor_Config,

    allocator: std.mem.Allocator,
    config: core.CoreConfig,

    pub fn init(allocator: std.mem.Allocator, config: *const Config) !Session {
        // Commands with their own Sven path never get here, the others need fingerprints.
        if (sven.selected(config)) {
            std.log.err("the sven preset does not support this command", .{});
            return error.NotSupportedBySven;
        }
        const g = strategy(config);
        if (g != 0 and !c.olaf_gabor_available()) return error.GaborDisabled;
        const session = Session{
            .allocator = allocator,
            .config = try core.CoreConfig.init(allocator, config),
            .profile = extractionProfile(config),
            .gabor = .{
                .strategy = g,
                .bands = @intCast(config.bands_per_octave),
                .index_triplets = @intCast(config.robust_index_triplets),
                .query_triplets = @intCast(config.robust_query_triplets),
                .low = @intCast(config.minimum_frequency),
                .high = @intCast(config.maximum_frequency),
                .reference = @intCast(config.reference_frequency),
                .threshold = config.min_score,
                .candidates = config.diagnostic_candidates,
                .lookup = if (std.mem.eql(u8, config.robust_lookup, "bounded"))
                    c.OLAF_LOOKUP_BOUNDED
                else if (std.mem.eql(u8, config.robust_lookup, "adaptive"))
                    c.OLAF_LOOKUP_ADAPTIVE
                else if (std.mem.eql(u8, config.robust_lookup, "ratio_window"))
                    c.OLAF_LOOKUP_RATIO_WINDOW
                else if (std.mem.eql(u8, config.robust_lookup, "exact_geometry"))
                    c.OLAF_LOOKUP_EXACT_GEOMETRY
                else if (std.mem.eql(u8, config.robust_lookup, "anchor_window"))
                    c.OLAF_LOOKUP_ANCHOR_WINDOW
                else
                    c.OLAF_LOOKUP_BROAD,
            },
        };
        if (g == 0 and config.diagnostic_candidates) session.config.ptr.minMatchCount = 1;
        return session;
    }

    pub fn deinit(self: *Session) void {
        self.config.deinit();
    }

    /// Borrow the supplied reader for this run. A null path signals live input to Gabor.
    pub fn run(self: *Session, mode: Mode, input: ?Input, identifier: []const u8, opts: RunOptions) !RunStats {
        const start = now();
        const files = opts.cache_files;
        // Until the core's file writer takes the cache files over (inside
        // processing), they are ours to close on any early failure.
        var own_files = files != null;
        errdefer if (own_files) {
            _ = c.fclose(files.?.meta);
            _ = c.fclose(files.?.fingerprints);
        };
        const raw_path: ?[]const u8 = if (input) |in| switch (in) {
            .raw => |path| path,
            .decoded => |decoder| blk: {
                self.config.ptr.pcmRead = c.audio_read;
                self.config.ptr.pcmContext = decoder;
                break :blk if (opts.live) null else "";
            },
        } else null;
        defer {
            self.config.ptr.pcmRead = null;
            self.config.ptr.pcmContext = null;
        }
        const c_raw = if (raw_path) |p| try self.allocator.dupeSentinel(u8, p, 0) else null;
        defer if (c_raw) |p| self.allocator.free(p);
        const c_id = try self.allocator.dupeSentinel(u8, identifier, 0);
        defer self.allocator.free(c_id);

        const runner = c.olaf_runner_new(@backingInt(mode), self.config.ptr, if (files) |f| f.fingerprints else null, if (files) |f| f.meta else null) orelse return core.constructorError(error.CoreInitializationFailed);
        defer c.olaf_runner_destroy(runner);
        if (runner.*.db) |db| try self.checkProfile(db);
        if (files) |f| {
            const line = try std.fmt.allocPrintSentinel(self.allocator, "profile={s}\n", .{&self.profile}, 0);
            defer self.allocator.free(line);
            if (c.fputs(line.ptr, f.meta) < 0) return error.CacheWriteFailed;
        }
        if (self.gabor.strategy != 0) {
            const prev = current_sink;
            current_sink = opts.sink;
            defer current_sink = prev;
            var gstats: c.Olaf_Gabor_Stats = undefined;
            if (!c.olaf_gabor_run(&self.gabor, self.config.ptr, @backingInt(mode), if (c_raw) |p| p.ptr else null, c_id.ptr, runner.*.db, if (files) |f| f.fingerprints else null, if (files) |f| f.meta else null, aligned, &gstats)) {
                if (runner.*.db) |db| {
                    c.olaf_db_abort(db);
                    runner.*.db = null;
                }
                return failure(input, error.GaborProcessingFailed);
            }
            if (files) |f| {
                own_files = false;
                const rc = c.fclose(f.fingerprints);
                if (c.fclose(f.meta) != 0 or rc != 0) return error.CacheWriteFailed;
            }
            if (opts.sink) |sink| if (sink.err) |e| return e;
            return .{ .audio_seconds = gstats.duration, .elapsed_seconds = elapsed(start), .fingerprints = gstats.fingerprints };
        }

        // (The file writer that would close the cache files is only created
        // while processing, so the errdefer above closes them here too.)
        const processor = c.olaf_stream_processor_new(runner, if (c_raw) |p| p.ptr else null, c_id.ptr) orelse return core.constructorError(error.AudioOpenFailed);
        defer c.olaf_stream_processor_destroy(processor);

        if (opts.sink != null) c.olaf_stream_processor_set_result_callback(processor, resultCallback);
        if (opts.header) |h| c.olaf_stream_processor_set_result_header(processor, h.ptr);
        if (opts.suppress_summary) c.olaf_stream_processor_set_suppress_summary(processor, true);

        const previous = current_sink;
        current_sink = opts.sink;
        defer current_sink = previous;
        own_files = false; // closed by the core's file writer from here on
        if (!c.olaf_stream_processor_run(processor)) {
            if (runner.*.db) |db| {
                c.olaf_db_abort(db);
                runner.*.db = null;
            }
            return failure(input, error.FftProcessingFailed);
        }
        if (opts.sink) |s| if (s.err) |e| return e;

        return .{
            .audio_seconds = c.olaf_stream_processor_audio_duration(processor),
            .elapsed_seconds = elapsed(start),
            .fingerprints = c.olaf_stream_processor_total_fingerprints(processor),
        };
    }

    fn checkProfile(self: *Session, db: *c.Olaf_DB) !void {
        if (!c.olaf_db_profile(db, &self.profile, false)) return error.ExtractionProfileMismatch;
    }

    /// Create the database when there is none yet, so the read-only env of a
    /// query never meets a missing data file (which exit()s in C). An
    /// existing database is left alone: queries need only read access.
    fn ensureDb(self: *Session) !void {
        if (try core.dbExists(self.allocator, self.config.db_folder)) return;
        const db = c.olaf_db_new(self.config.db_folder.ptr, false) orelse return error.DatabaseOpenFailed;
        defer c.olaf_db_destroy(db);
        try self.checkProfile(db);
    }
};

fn openCacheFiles(fingerprints_path: [:0]const u8, meta_path: [:0]const u8) !@FieldType(RunOptions, "cache_files") {
    const fp = c.fopen(fingerprints_path.ptr, "w") orelse return error.CacheFileOpenFailed;
    const meta = c.fopen(meta_path.ptr, "w") orelse {
        _ = c.fclose(fp);
        return error.CacheFileOpenFailed;
    };
    return .{ .fingerprints = fp, .meta = meta };
}

// ---------------------------------------------------------------------------
// Operations
// ---------------------------------------------------------------------------

pub const StoreResult = struct {
    internal_id: u32,
    stats: RunStats,
};

/// Store one audio file, in three phases so that `store --threads N` runs the
/// expensive part in parallel:
///
/// 1. Extract without a database. A STORE-mode runner opens the LMDB env up
///    front, holding LMDB's writer transaction until the runner is destroyed,
///    which would serialize every worker's FFT and hashing. A CACHE-mode
///    runner never opens the DB; it writes to a temporary .tdb file instead.
/// 2. Open a writer and check its profile.
/// 3. Stream the cache into this transaction, write metadata and
///    commit.
///
/// The stored keys, values and meta-data are exactly what the STORE-mode
/// path writes (see the equivalence test below). Prints nothing.
pub fn store(allocator: std.mem.Allocator, input: Input, identifier: []const u8, config: *const Config) !StoreResult {
    const start = now();
    if (sven.selected(config)) {
        const s = try sven.store(allocator, input, identifier, config);
        return .{ .internal_id = s.internal_id, .stats = svenStats(s, start) };
    }
    var session = try Session.init(allocator, config);
    defer session.deinit();

    // Phase 1: extract into <scratch>.tdb / <scratch>.meta (no DB, no lock).
    const io = olaf_cli_util.defaultIo();
    // Report unreadable audio as such, before creating the cache files next to it.
    if (input == .raw) Io.Dir.cwd().access(io, input.raw, .{}) catch return error.AudioOpenFailed;
    const scratch = try @import("olaf_cli_threading.zig").createTempPath(io, allocator, ".fp");
    defer allocator.free(scratch);

    const tdb_path = try std.fmt.allocPrintSentinel(allocator, "{s}.tdb", .{scratch}, 0);
    defer allocator.free(tdb_path);
    defer Io.Dir.cwd().deleteFile(io, tdb_path) catch {};
    const meta_path = try std.fmt.allocPrintSentinel(allocator, "{s}.meta", .{scratch}, 0);
    defer allocator.free(meta_path);
    defer Io.Dir.cwd().deleteFile(io, meta_path) catch {};

    var run_stats = try session.run(.cache, input, identifier, .{
        .cache_files = try openCacheFiles(tdb_path, meta_path),
        .suppress_summary = true,
    });

    const stored_id = try importCache(&session, tdb_path, identifier, @floatCast(run_stats.audio_seconds), @intCast(run_stats.fingerprints));
    run_stats.elapsed_seconds = elapsed(start); // Include the serialized import and commit.
    return .{ .internal_id = stored_id, .stats = run_stats };
}

fn importCache(session: *Session, path: []const u8, identifier: []const u8, duration: f32, fingerprints: i64) !u32 {
    if (fingerprints < 0 or fingerprints > std.math.maxInt(c_long)) return error.MalformedCacheFile;
    const z = try session.allocator.dupeSentinel(u8, path, 0);
    defer session.allocator.free(z);
    const db = c.olaf_db_new(session.config.db_folder.ptr, false) orelse return error.DatabaseOpenFailed;
    errdefer c.olaf_db_abort(db);
    try session.checkProfile(db);
    var key = (try (paths.Lookup{ .db = db }).resolve(identifier, true)).?;
    if (!c.olaf_db_import(db, z.ptr, key, @intCast(fingerprints))) return error.MalformedCacheFile;
    var meta: c.Olaf_Resource_Metadata = std.mem.zeroes(c.Olaf_Resource_Metadata);
    meta.duration = duration;
    meta.fingerprints = @intCast(fingerprints);
    const path_len = @min(identifier.len, meta.path.len - 1);
    @memcpy(meta.path[0..path_len], identifier[0..path_len]);
    c.olaf_db_store_meta_data(db, &key, &meta);
    c.olaf_db_destroy(db);
    return key;
}

fn svenStats(s: sven.Stats, start: Io.Timestamp) RunStats {
    return .{ .audio_seconds = s.audio_seconds, .elapsed_seconds = elapsed(start), .fingerprints = s.codes };
}

/// Run a Sven query and send its matches to the same sink as the other presets.
fn svenQuery(allocator: std.mem.Allocator, input: Input, config: *const Config, live: bool, sink: *Sink) !RunStats {
    const Target = struct {
        fn receive(context: *anyopaque, match: Match) void {
            const target: *Sink = @ptrCast(@alignCast(context));
            if (target.exclude != 0 and match.match_identifier == target.exclude) return;
            deliver(target, match);
        }
    };
    if (!try core.dbExists(allocator, config.db_folder)) try sven.ensureIndex(allocator, config);
    const start = now();
    const s = try sven.query(allocator, input, config, live, .{ .context = sink, .deliver = Target.receive });
    if (sink.err) |err| return err;
    return svenStats(s, start);
}

/// Query one audio stream, printing CSV rows (as they are reported) or one
/// JSON object per query to stdout.
pub fn query(
    allocator: std.mem.Allocator,
    info: output.QueryInfo,
    input: Input,
    identifier: []const u8,
    config: *const Config,
    exclude_identifier: u32,
    format: output.OutputFormat,
    live: bool,
) !void {
    const use_sven = sven.selected(config);
    var session: Session = if (use_sven) undefined else try Session.init(allocator, config);
    defer if (!use_sven) session.deinit();
    if (!use_sven) {
        try session.ensureDb();
        if (format == .csv and live) session.config.applyLiveStreamDefaults();
    }
    switch (format) {
        .csv => {
            var sink = Sink{ .root = config.music_dir, .short = config.relative_output, .exclude = exclude_identifier, .target = .{ .print = info } };
            // Only the FFT pipeline prints its own header.
            if (strategy(config) != 0 or use_sven) sink.header = output.query_csv_header;
            const s = if (use_sven)
                try svenQuery(allocator, input, config, live, &sink)
            else
                try session.run(.query, input, identifier, .{ .sink = &sink, .live = live, .header = output.query_csv_header, .suppress_summary = true });
            printHeader(&sink);
            std.debug.print("Matched {d} fp's from {d:.1}s ({d:.0} fp/s) in {d:.3}s ({d:.2} times realtime)\n", .{
                s.fingerprints, s.audio_seconds, if (s.audio_seconds > 0) @as(f64, @floatFromInt(s.fingerprints)) / s.audio_seconds else 0, s.elapsed_seconds, if (s.elapsed_seconds > 0) s.audio_seconds / s.elapsed_seconds else 0,
            });
            // The core only sends its "no results" row when there are no
            // matches at all; when every match was a filtered self-match the
            // query would otherwise leave no row (no end marker) at all.
            if (!sink.printed) output.writeMatchRow(info, .{
                .match_count = 0,
                .query_start = 0,
                .query_stop = 0,
                .path = "",
                .match_identifier = 0,
                .reference_start = 0,
                .reference_stop = 0,
            });
        },
        .json => {
            var list: std.ArrayList(Match) = .empty;
            defer {
                for (list.items) |m| allocator.free(m.path);
                list.deinit(allocator);
            }
            var sink = Sink{ .root = config.music_dir, .short = config.relative_output, .exclude = exclude_identifier, .target = .{ .collect = .{ .allocator = allocator, .list = &list } } };
            const run_stats = if (use_sven)
                try svenQuery(allocator, input, config, false, &sink)
            else
                try session.run(.query, input, identifier, .{ .sink = &sink, .suppress_summary = true });
            try output.writeQueryJson(allocator, info, .{
                .fingerprints = run_stats.fingerprints,
                .audio_seconds = run_stats.audio_seconds,
                .elapsed_seconds = run_stats.elapsed_seconds,
            }, list.items);
        },
    }
}

/// Query and return the matches instead of printing them (TUI). Caller frees
/// with `freeMatches`.
pub fn queryCollect(allocator: std.mem.Allocator, input: Input, identifier: []const u8, config: *const Config, exclude_identifier: u32) ![]Match {
    return (try queryCollectWithStats(allocator, input, identifier, config, exclude_identifier)).matches;
}

pub const CollectedQuery = struct {
    matches: []Match,
    stats: RunStats,
};

/// `queryCollect` plus the query's processing statistics (REST API).
pub fn queryCollectWithStats(allocator: std.mem.Allocator, input: Input, identifier: []const u8, config: *const Config, exclude_identifier: u32) !CollectedQuery {
    var list: std.ArrayList(Match) = .empty;
    errdefer {
        for (list.items) |m| allocator.free(m.path);
        list.deinit(allocator);
    }
    var sink = Sink{ .root = config.music_dir, .short = config.relative_output, .exclude = exclude_identifier, .target = .{ .collect = .{ .allocator = allocator, .list = &list } } };
    const run_stats = if (sven.selected(config)) try svenQuery(allocator, input, config, false, &sink) else blk: {
        var session = try Session.init(allocator, config);
        defer session.deinit();
        try session.ensureDb();
        break :blk try session.run(.query, input, identifier, .{ .sink = &sink, .suppress_summary = true });
    };
    return .{ .matches = try list.toOwnedSlice(allocator), .stats = run_stats };
}

pub const DeleteResult = union(enum) {
    /// Deleted; the number of fingerprints removed.
    deleted: usize,
    not_indexed,
    no_database,
};

/// Whether `identifier` can be deleted. Both other outcomes must be caught
/// before the core runs: opening a missing database, or deleting a resource
/// that is not indexed (MDB_NOTFOUND), makes it exit() mid-batch.
pub fn deleteStatus(allocator: std.mem.Allocator, identifier: []const u8, config: *const Config) !DeleteResult {
    var db = try ReadDb.open(allocator, config) orelse return .no_database;
    defer db.close();
    return if (db.isStored(identifier)) .{ .deleted = 0 } else .not_indexed;
}

/// Capture the raw identifier with the ID, then verify it under the writer lock.
pub fn deleteSven(allocator: std.mem.Allocator, config: *const Config, identifier: []const u8, by_id: bool) !DeleteResult {
    var key: u32 = undefined;
    const expected = blk: {
        var db = try ReadDb.open(allocator, config) orelse return .no_database;
        defer db.close();
        key = if (by_id) try std.fmt.parseInt(u32, identifier, 10) else db.findId(identifier) orelse return .not_indexed;
        const meta = try db.meta(allocator, key) orelse return .not_indexed;
        break :blk meta.path;
    };
    defer allocator.free(expected);
    const count = try sven.delete(allocator, key, expected, config) orelse return .not_indexed;
    return .{ .deleted = count };
}

pub fn delete(allocator: std.mem.Allocator, input: Input, identifier: []const u8, config: *const Config) !DeleteResult {
    if (sven.selected(config)) return deleteSven(allocator, config, identifier, false);
    const status = try deleteStatus(allocator, identifier, config);
    if (status != .deleted) return status;
    var session = try Session.init(allocator, config);
    defer session.deinit();
    const id = try existingId(allocator, config, identifier) orelse return .not_indexed;
    var buffer: [16]u8 = undefined;
    const stats_ = try session.run(.delete, input, try std.fmt.bufPrint(&buffer, "{d}", .{id}), .{ .suppress_summary = true });
    return .{ .deleted = stats_.fingerprints };
}

// A cache is published as two renames. Detect stale or interleaved file pairs.
fn cacheDigest(allocator: std.mem.Allocator, path: []const u8) ![64]u8 {
    const z = try allocator.dupeSentinel(u8, path, 0);
    defer allocator.free(z);
    const file = c.fopen(z.ptr, "rb") orelse return error.CacheFileOpenFailed;
    defer _ = c.fclose(file);
    var hash = std.crypto.hash.sha2.Sha256.init(.{});
    var buf: [16384]u8 = undefined;
    while (true) {
        const n = c.fread(&buf, 1, buf.len, file);
        hash.update(buf[0..n]);
        if (n < buf.len) break;
    }
    if (c.ferror(file) != 0) return error.CacheReadFailed;
    return std.fmt.bytesToHex(hash.finalResult(), .lower);
}

/// Extract fingerprints into a cache file pair (`olaf cache`).
pub fn cacheToFiles(allocator: std.mem.Allocator, input: Input, identifier: []const u8, config: *const Config, fingerprints_path: []const u8, meta_path: []const u8) !void {
    if (sven.selected(config)) {
        const files = try sven.cache(allocator, input, identifier);
        defer allocator.free(files.codes);
        defer allocator.free(files.meta);
        const io = olaf_cli_util.defaultIo();
        try Io.Dir.cwd().writeFile(io, .{ .sub_path = fingerprints_path, .data = files.codes });
        try Io.Dir.cwd().writeFile(io, .{ .sub_path = meta_path, .data = files.meta });
        return addCacheDigest(allocator, fingerprints_path, meta_path);
    }
    var session = try Session.init(allocator, config);
    defer session.deinit();
    const fp_z = try allocator.dupeSentinel(u8, fingerprints_path, 0);
    defer allocator.free(fp_z);
    const meta_z = try allocator.dupeSentinel(u8, meta_path, 0);
    defer allocator.free(meta_z);
    // The command prints its own line per file; the core's summary would
    // be a second one, on the other stream.
    _ = try session.run(.cache, input, identifier, .{ .cache_files = try openCacheFiles(fp_z, meta_z), .suppress_summary = true });
    try addCacheDigest(allocator, fingerprints_path, meta_path);
}

/// Complete the `.meta` file with the digest of the other file.
fn addCacheDigest(allocator: std.mem.Allocator, fingerprints_path: []const u8, meta_path: []const u8) !void {
    const meta_z = try allocator.dupeSentinel(u8, meta_path, 0);
    defer allocator.free(meta_z);
    const digest = try cacheDigest(allocator, fingerprints_path);
    const meta = c.fopen(meta_z.ptr, "a") orelse return error.CacheFileOpenFailed;
    const line = "sha256=" ++ digest ++ "\n";
    const written = c.fwrite(line, 1, line.len, meta);
    if (c.fclose(meta) != 0 or written != line.len) return error.CacheWriteFailed;
}

/// What a `.meta` file written by `olaf cache` records: the identifier (as
/// `path=`), the exact duration and the fingerprint count.
pub const CacheMeta = struct {
    digest: ?[64]u8 = null,
    profile: ?[64]u8 = null,
    identifier: []u8,
    duration: f32,
    fingerprints: i64,
};

/// Parse a `.meta` file; null when it has no `path=` entry. Caller owns
/// `identifier`.
pub fn readCacheMeta(io: Io, allocator: std.mem.Allocator, meta_path: []const u8) !?CacheMeta {
    const content = try Io.Dir.cwd().readFileAlloc(io, meta_path, allocator, .limited(64 * 1024));
    defer allocator.free(content);

    var digest: ?[64]u8 = null;
    var profile: ?[64]u8 = null;
    var path: ?[]const u8 = null;
    var duration: f32 = 0;
    var fingerprints: i64 = 0;
    var lines = std.mem.tokenizeAny(u8, content, "\r\n");
    while (lines.next()) |line| {
        const eq = std.mem.indexOfScalar(u8, line, '=') orelse continue;
        const value = std.mem.trim(u8, line[eq + 1 ..], " \t");
        const key = line[0..eq];
        if (std.mem.eql(u8, key, "sha256")) {
            if (value.len != 64 or digest != null) return error.MalformedCacheFile;
            digest = value[0..64].*;
        } else if (std.mem.eql(u8, key, "profile")) {
            if (value.len != 64 or profile != null) return error.MalformedCacheFile;
            profile = value[0..64].*;
        } else if (std.mem.eql(u8, key, "path")) {
            path = value;
        } else if (std.mem.eql(u8, key, "duration")) {
            duration = std.fmt.parseFloat(f32, value) catch return error.MalformedCacheFile;
        } else if (std.mem.eql(u8, key, "fingerprints")) {
            fingerprints = std.fmt.parseInt(i64, value, 10) catch return error.MalformedCacheFile;
        }
    }
    const p = path orelse return null;
    if (p.len == 0) return null;
    return .{ .digest = digest, .profile = profile, .identifier = try allocator.dupe(u8, p), .duration = duration, .fingerprints = fingerprints };
}

pub const CachedFile = struct {
    cache_path: []const u8,
    meta: CacheMeta,
};

/// Store cache files written by `olaf cache` (`olaf store_cached`), in one
/// database session, with the same content `olaf store` would write: the
/// fingerprints from the `.tdb` and the exact duration and count from the
/// `.meta`. (The core's cache writer is not used: it stores the `.tdb` header
/// line as a fingerprint and approximates the duration.)
///
/// `results[i]` receives the error for entry i (null = stored). A malformed
/// cache file rolls back its transaction, so it is skipped whole
/// and the other entries are still stored.
pub fn storeCachedFiles(allocator: std.mem.Allocator, entries: []const CachedFile, config: *const Config, results: []?anyerror) !void {
    std.debug.assert(results.len == entries.len);
    const use_sven = sven.selected(config);
    var session: Session = if (use_sven) undefined else try Session.init(allocator, config);
    defer if (!use_sven) session.deinit();
    const profile = extractionProfile(config);
    for (entries, results) |entry, *result| {
        if (if (entry.meta.profile) |v| !std.mem.eql(u8, &v, &profile) else true) {
            result.* = error.ExtractionProfileMismatch;
            continue;
        }
        if (entry.meta.digest) |expected| {
            const actual = cacheDigest(allocator, entry.cache_path) catch |err| {
                result.* = err;
                continue;
            };
            if (!std.mem.eql(u8, &expected, &actual)) {
                result.* = error.CacheDigestMismatch;
                continue;
            }
        }
        const m = entry.meta;
        _ = (if (use_sven)
            sven.storeCached(allocator, entry.cache_path, m.identifier, m.duration, m.fingerprints, config)
        else
            importCache(&session, entry.cache_path, m.identifier, m.duration, m.fingerprints)) catch |err| {
            result.* = err;
            continue;
        };
        result.* = null;
    }
}

// ---------------------------------------------------------------------------
// Read-only database access
// ---------------------------------------------------------------------------

/// Aggregated database statistics.
pub const Stats = struct {
    song_count: u32,
    total_duration: f32,
    total_fingerprints: i64,
};

/// Metadata for a stored resource, looked up by numeric audio id.
pub const ResourceMeta = struct {
    duration: f32,
    fingerprints: i64,
    path: []const u8,
};

/// A read-only database handle. `open` returns null when there is no
/// database yet (a read-only open of a missing database exit()s in C).
pub const ReadDb = struct {
    /// Exactly one of these is set, `session` goes with `db`.
    session: Session = undefined,
    db: ?*c.Olaf_DB = null,
    reader: ?sven.Reader = null,

    pub fn open(allocator: std.mem.Allocator, config: *const Config) !?ReadDb {
        if (!try core.dbExists(allocator, config.db_folder)) return null;
        if (sven.selected(config)) return .{ .reader = try sven.Reader.open(allocator, config) };
        var session = try Session.init(allocator, config);
        errdefer session.deinit();
        const db = c.olaf_db_new(session.config.db_folder.ptr, true) orelse return error.DatabaseOpenFailed;
        errdefer c.olaf_db_destroy(db);
        try session.checkProfile(db);
        return .{ .session = session, .db = db };
    }

    pub fn close(self: *ReadDb) void {
        if (self.reader) |reader| return reader.close();
        c.olaf_db_destroy(self.db);
        self.session.deinit();
    }

    pub fn findId(self: *ReadDb, identifier: []const u8) ?u32 {
        const lookup = paths.Lookup{ .db = self.db, .sven = if (self.reader) |r| r.index else null };
        return lookup.resolve(identifier, false) catch null;
    }
    pub fn isStored(self: *ReadDb, identifier: []const u8) bool {
        return self.findId(identifier) != null;
    }

    /// Metadata for `id`, or null. Caller owns `path`.
    pub fn meta(self: *ReadDb, allocator: std.mem.Allocator, id: u32) !?ResourceMeta {
        var key = id;
        var m: c.Olaf_Resource_Metadata = undefined;
        if (self.reader) |reader| {
            m = reader.metadata(id) orelse return null;
        } else {
            if (!c.olaf_db_has_meta_data(self.db, &key)) return null;
            c.olaf_db_find_meta_data(self.db, &key, &m);
        }
        return .{
            .duration = m.duration,
            .fingerprints = @intCast(m.fingerprints),
            .path = try allocator.dupe(u8, std.mem.sliceTo(&m.path, 0)),
        };
    }

    pub fn stats(self: *ReadDb) !Stats {
        if (self.reader) |reader| {
            const Sum = struct {
                fn add(context: ?*anyopaque, _: u32, row: [*c]const c.Olaf_Resource_Metadata) callconv(.c) bool {
                    const total: *Stats = @ptrCast(@alignCast(context.?));
                    total.song_count += 1;
                    total.total_duration += row[0].duration;
                    total.total_fingerprints += @intCast(row[0].fingerprints);
                    return true;
                }
            };
            var total = Stats{ .song_count = 0, .total_duration = 0, .total_fingerprints = 0 };
            if (!reader.visit(Sum.add, &total)) return error.DatabaseScanFailed;
            return total;
        }
        const s = c.olaf_db_stats_struct(self.db);
        return .{ .song_count = s.song_count, .total_duration = s.total_duration, .total_fingerprints = @intCast(s.total_fingerprints) };
    }

    pub const Storage = c.Olaf_DB_Storage;

    /// Read storage details and visit borrowed rows from this same snapshot.
    pub fn report(self: *ReadDb, sink: anytype) !Storage {
        const Visitor = struct {
            target: @TypeOf(sink),
            failure: ?anyerror = null,

            fn visit(context: ?*anyopaque, id: u32, row: [*c]const c.Olaf_Resource_Metadata) callconv(.c) bool {
                const visitor: *@This() = @ptrCast(@alignCast(context.?));
                const item = row[0];
                visitor.target.record(id, .{
                    .duration = item.duration,
                    .fingerprints = @intCast(item.fingerprints),
                    .path = std.mem.sliceTo(&item.path, 0),
                }) catch |err| {
                    visitor.failure = err;
                    return false;
                };
                return true;
            }
        };
        var visitor = Visitor{ .target = sink };
        var storage: Storage = undefined;
        if (self.reader) |reader| {
            if (!reader.visit(Visitor.visit, &visitor)) return visitor.failure orelse error.DatabaseScanFailed;
            return reader.storage() orelse error.DatabaseStatsFailed;
        }
        if (!c.olaf_db_storage(self.db, &storage)) return error.DatabaseStatsFailed;
        if (!c.olaf_db_visit_metadata(self.db, Visitor.visit, &visitor)) return visitor.failure orelse error.DatabaseScanFailed;
        return storage;
    }
};

/// Check the database before any worker starts, and create it when missing.
/// LMDB failures inside the core call exit() (src/olaf_db.c), which would
/// abort a parallel batch midway without cleanup, so the common causes are
/// reported here, cleanly, instead:
/// - with `create`, a missing database is created once, on this thread
///   (parallel queries on a fresh index would otherwise race to create it);
///   `delete` passes false: there is nothing to delete from a missing one;
/// - the folder and the data/lock files must be writable. The bundled LMDB
///   opens a write-only descriptor on data.mdb even to read, so this holds
///   for queries too.
/// Failures that cannot be foreseen (e.g. a disk filling up mid-run) still
/// end in the core's exit().
pub fn prepareDb(allocator: std.mem.Allocator, config: *const Config, create: bool) !void {
    const io = olaf_cli_util.defaultIo();
    const folder = config.db_folder;
    Io.Dir.cwd().access(io, folder, .{ .write = true }) catch |err| {
        std.log.err("database folder '{s}' is not writable ({})", .{ folder, err });
        return error.DatabaseNotWritable;
    };
    for ([_][]const u8{ "data.mdb", "lock.mdb" }) |name| {
        const path = try std.fs.path.join(allocator, &.{ folder, name });
        defer allocator.free(path);
        Io.Dir.cwd().access(io, path, .{ .read = true, .write = true }) catch |err| switch (err) {
            error.FileNotFound => {},
            else => {
                std.log.err("database file '{s}' is not readable and writable ({}); the bundled LMDB needs write access even to query", .{ path, err });
                return error.DatabaseNotWritable;
            },
        };
    }
    if (!create) return;
    if (sven.selected(config)) return sven.ensureIndex(allocator, config);
    var session = try Session.init(allocator, config);
    defer session.deinit();
    try session.ensureDb();
}

pub fn existingId(a: std.mem.Allocator, config: *const Config, id: []const u8) !?u32 {
    var db = try ReadDb.open(a, config) orelse return null;
    defer db.close();
    return db.findId(id);
}

/// For each identifier, whether it is already indexed. Caller owns the slice.
pub fn storedFlags(allocator: std.mem.Allocator, config: *const Config, identifiers: []const []const u8) ![]bool {
    const flags = try allocator.alloc(bool, identifiers.len);
    errdefer allocator.free(flags);
    @memset(flags, false);
    if (identifiers.len == 0) return flags;
    var db = try ReadDb.open(allocator, config) orelse return flags;
    defer db.close();
    for (identifiers, flags) |identifier, *flag| flag.* = db.isStored(identifier);
    return flags;
}

/// Database statistics; zeros when there is no database yet.
pub fn stats(allocator: std.mem.Allocator, config: *const Config) !Stats {
    var db = try ReadDb.open(allocator, config) orelse return .{ .song_count = 0, .total_duration = 0, .total_fingerprints = 0 };
    defer db.close();
    return try db.stats();
}

/// Metadata for `id`; null when unknown or there is no database yet.
pub fn lookupMeta(allocator: std.mem.Allocator, config: *const Config, id: u32) !?ResourceMeta {
    var db = try ReadDb.open(allocator, config) orelse return null;
    defer db.close();
    return db.meta(allocator, id);
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

test "session calls report a raw audio file that cannot be opened" {
    const allocator = std.testing.allocator;
    const io = std.testing.io;

    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const tmp_path = try tmp.dir.realPathFileAlloc(io, ".", allocator);
    defer allocator.free(tmp_path);
    const db_folder = try std.fmt.allocPrint(allocator, "{s}/", .{tmp_path});
    defer allocator.free(db_folder);

    const config = Config{ .db_folder = db_folder };
    const missing = "/nonexistent/olaf_missing_audio.raw";
    const info = output.QueryInfo{ .index = 0, .total = 1, .path = "missing", .offset = 0 };

    try std.testing.expectError(error.AudioOpenFailed, store(allocator, .{ .raw = missing }, "missing", &config));
    try std.testing.expectError(error.AudioOpenFailed, query(allocator, info, .{ .raw = missing }, "missing", &config, 0, .csv, false));
    try std.testing.expectError(error.AudioOpenFailed, query(allocator, info, .{ .raw = missing }, "missing", &config, 0, .json, false));
    // Not indexed: nothing to delete, so the (missing) audio is never read.
    try std.testing.expectEqual(DeleteResult.not_indexed, try delete(allocator, .{ .raw = missing }, "missing", &config));

    // The cache files are opened (and must be closed) before the audio fails.
    const tdb = try std.fmt.allocPrint(allocator, "{s}1.tdb", .{db_folder});
    defer allocator.free(tdb);
    const meta = try std.fmt.allocPrint(allocator, "{s}1.meta", .{db_folder});
    defer allocator.free(meta);
    try std.testing.expectError(error.AudioOpenFailed, cacheToFiles(allocator, .{ .raw = missing }, "missing", &config, tdb, meta));

    // Unopenable cache path: fails cleanly without touching the core.
    try std.testing.expectError(error.CacheFileOpenFailed, cacheToFiles(allocator, .{ .raw = missing }, "missing", &config, "/nonexistent/dir/1.tdb", meta));
    try std.testing.expectError(error.CacheFileOpenFailed, cacheToFiles(allocator, .{ .raw = missing }, "missing", &config, tdb, "/nonexistent/dir/1.meta"));
}

test "cache writes every fingerprint from a 20 second dataset excerpt" {
    const allocator = std.testing.allocator;
    const io = std.testing.io;
    const ref = "dataset/ref/11266.mp3";
    Io.Dir.cwd().access(io, ref, .{}) catch return error.SkipZigTest;
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const dir = try tmp.dir.realPathFileAlloc(io, ".", allocator);
    defer allocator.free(dir);
    const raw = try std.fs.path.join(allocator, &.{ dir, "ref.raw" });
    defer allocator.free(raw);
    const tdb = try std.fs.path.join(allocator, &.{ dir, "ref.tdb" });
    defer allocator.free(tdb);
    const meta_path = try std.fs.path.join(allocator, &.{ dir, "ref.meta" });
    defer allocator.free(meta_path);
    try writeTestExcerpt(allocator, ref, raw);
    try cacheToFiles(allocator, .{ .raw = raw }, ref, &Config{}, tdb, meta_path);
    const meta = (try readCacheMeta(io, allocator, meta_path)).?;
    defer allocator.free(meta.identifier);
    const content = try Io.Dir.cwd().readFileAlloc(io, tdb, allocator, .unlimited);
    defer allocator.free(content);
    var lines = std.mem.tokenizeAny(u8, content, "\r\n");
    _ = lines.next(); // CSV header
    var rows: i64 = 0;
    var latest: u64 = 0;
    while (lines.next()) |line| {
        if (std.mem.trim(u8, line, " \t").len == 0) continue;
        var cols = std.mem.splitScalar(u8, line, ',');
        _ = cols.next(); // hash
        const t1 = try std.fmt.parseInt(u64, std.mem.trim(u8, cols.next().?, " \t"), 10);
        latest = @max(latest, t1);
        rows += 1;
    }
    errdefer std.debug.print("\nEOF cache: metadata={d}, rows={d}, latest anchor={d:.3}s\n", .{
        meta.fingerprints, rows, @as(f64, @floatFromInt(latest)) * 128 / 16000,
    });
    try std.testing.expect(rows > 0);
    try std.testing.expectEqual(meta.fingerprints, rows);
}

test "three-phase store preserves tail matches from a 20 second dataset excerpt" {
    const allocator = std.testing.allocator;
    const io = std.testing.io;

    const ref = "dataset/ref/11266.mp3";
    Io.Dir.cwd().access(io, ref, .{}) catch return error.SkipZigTest;

    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const tmp_path = try tmp.dir.realPathFileAlloc(io, ".", allocator);
    defer allocator.free(tmp_path);

    const raw = try std.fmt.allocPrint(allocator, "{s}/ref.raw", .{tmp_path});
    defer allocator.free(raw);
    const cut = try std.fmt.allocPrint(allocator, "{s}/cut.raw", .{tmp_path});
    defer allocator.free(cut);
    try writeTestExcerpt(allocator, ref, raw);
    const samples = try Io.Dir.cwd().readFileAlloc(io, raw, allocator, .unlimited);
    defer allocator.free(samples);
    try std.testing.expectEqual(@as(usize, 20 * 16000 * 4), samples.len);
    try Io.Dir.cwd().writeFile(io, .{ .sub_path = cut, .data = samples[12 * 16000 * 4 ..] });

    const db_a = try std.fmt.allocPrint(allocator, "{s}/a/", .{tmp_path});
    defer allocator.free(db_a);
    const db_b = try std.fmt.allocPrint(allocator, "{s}/b/", .{tmp_path});
    defer allocator.free(db_b);
    try Io.Dir.cwd().createDirPath(io, db_a);
    try Io.Dir.cwd().createDirPath(io, db_b);
    const config_a = Config{ .db_folder = db_a };
    const config_b = Config{ .db_folder = db_b };

    const id = "/music/reference.mp3";
    {
        // Direct STORE-mode path: the core's own fingerprint DB writer.
        var session = try Session.init(allocator, &config_a);
        defer session.deinit();
        _ = try session.run(.store, .{ .raw = raw }, id, .{ .suppress_summary = true });
    }
    _ = try store(allocator, .{ .raw = raw }, id, &config_b); // three-phase path

    const internal_id = core.nameToId(id);
    const meta_a = (try lookupMeta(allocator, &config_a, internal_id)).?;
    defer allocator.free(meta_a.path);
    const meta_b = (try lookupMeta(allocator, &config_b, internal_id)).?;
    defer allocator.free(meta_b.path);
    try std.testing.expectEqual(meta_a.duration, meta_b.duration);
    try std.testing.expectEqual(meta_a.fingerprints, meta_b.fingerprints);
    try std.testing.expectEqualStrings(meta_a.path, meta_b.path);

    // Query the tail, where the final extraction batch contributes matches.
    const matches_a = try queryCollect(allocator, .{ .raw = cut }, "cut", &config_a, 0);
    defer freeMatches(allocator, matches_a);
    const matches_b = try queryCollect(allocator, .{ .raw = cut }, "cut", &config_b, 0);
    defer freeMatches(allocator, matches_b);
    errdefer std.debug.print("\nEOF matches: direct={any}\ncache-backed={any}\n", .{ matches_a, matches_b });
    try std.testing.expect(matches_a.len > 0);
    try std.testing.expectEqual(matches_a.len, matches_b.len);
    for (matches_a, matches_b) |ma, mb| {
        try std.testing.expectEqual(ma.match_identifier, mb.match_identifier);
        try std.testing.expectEqual(ma.match_count, mb.match_count);
        try std.testing.expectEqual(ma.query_start, mb.query_start);
        try std.testing.expectEqual(ma.query_stop, mb.query_stop);
        try std.testing.expectEqual(ma.reference_start, mb.reference_start);
        try std.testing.expectEqual(ma.reference_stop, mb.reference_stop);
    }
}

fn writeTestExcerpt(allocator: std.mem.Allocator, input: []const u8, output_path: []const u8) !void {
    const config = Config{ .fragment_duration_in_seconds = 20, .fragment_overlap_in_seconds = 0 };
    var stream = try @import("audio.zig").Stream.file(allocator, input, &config);
    defer stream.deinit();
    try std.testing.expect(try stream.next(&config) != null);
    const dest = try allocator.dupeSentinel(u8, output_path, 0);
    defer allocator.free(dest);
    try std.testing.expectEqual(0, c.audio_export(stream.decoder, dest.ptr, 0));
}

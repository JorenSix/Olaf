//! The `sven` preset: store, query and inspect an index through src/olaf_sven.h.
//! olaf_cli_session.zig hands over to this file when the preset is selected.
const std = @import("std");
const Io = std.Io;

const c = @import("olaf_c");
const Input = @import("audio.zig").Input;
const Config = @import("olaf_cli_config.zig").Config;
const Match = @import("olaf_cli_output.zig").Match;
const olaf_cli_util = @import("olaf_cli_util.zig");

/// The trained network and the cell centers, see support/eval/embedding/README.md.
const model_data align(16) = @embedFile("sven_model").*;

pub fn selected(config: *const Config) bool {
    return std.mem.eql(u8, config.preset, "sven");
}

/// Identifies the model. An index only works with the model it was made with.
pub fn profile() [64:0]u8 {
    var result: [64:0]u8 = @splat(0);
    @memcpy(&result, model_data[c.OLAF_SVEN_MODEL_MAGIC_SIZE..][0..64]);
    return result;
}

pub const Stats = struct { audio_seconds: f64, cpu_seconds: f64, codes: usize };

fn cpuSeconds(start: c.clock_t) f64 {
    return @as(f64, @floatFromInt(c.clock() - start)) / @as(f64, @floatFromInt(c.CLOCKS_PER_SEC));
}

/// Working memory of the C code. It is too large for the stack.
const Engine = struct {
    allocator: std.mem.Allocator,
    sven: *c.Olaf_Sven,
    fft: *c.PFFFT_Setup,

    fn init(allocator: std.mem.Allocator) !Engine {
        var model: c.Olaf_Sven_Model = undefined;
        if (!c.olaf_sven_model_init(&model, &model_data, model_data.len)) return error.InvalidSvenModel;
        const sven = try allocator.create(c.Olaf_Sven);
        errdefer allocator.destroy(sven);
        const fft = c.pffft_new_setup(c.OLAF_SVEN_BLOCK_SIZE, c.PFFFT_REAL) orelse return error.OutOfMemory;
        c.olaf_sven_init(sven, &model, fft);
        return .{ .allocator = allocator, .sven = sven, .fft = fft };
    }

    fn deinit(self: Engine) void {
        c.pffft_destroy_setup(self.fft);
        self.allocator.destroy(self.sven);
    }
};

/// Audio from the decoder, or from a file with 32-bit float samples.
const Source = union(enum) {
    decoder: *c.Decoder,
    file: *c.FILE,

    fn open(allocator: std.mem.Allocator, input: Input) !Source {
        switch (input) {
            .decoded => |decoder| return .{ .decoder = decoder },
            .raw => |path| {
                const name = try allocator.dupeSentinel(u8, path, 0);
                defer allocator.free(name);
                return .{ .file = c.fopen(name.ptr, "rb") orelse return error.AudioOpenFailed };
            },
        }
    }

    fn close(self: Source) void {
        switch (self) {
            .decoder => {},
            .file => |file| _ = c.fclose(file),
        }
    }

    fn read(context: ?*anyopaque, samples: [*c]f32, count: c_int) callconv(.c) c_int {
        const self: *Source = @ptrCast(@alignCast(context.?));
        switch (self.*) {
            .decoder => |decoder| return c.audio_read(decoder, samples, count),
            .file => |file| {
                const n = c.fread(samples, @sizeOf(f32), @intCast(count), file);
                return if (c.ferror(file) != 0) -1 else @intCast(n);
            },
        }
    }
};

fn fail(index: *const c.Olaf_Sven_Index) error{DatabaseOpenFailed} {
    if (c.olaf_sven_index_error(index)) |message| std.log.err("sven index: {s}", .{std.mem.span(message)});
    return error.DatabaseOpenFailed;
}

fn openIndex(index: *c.Olaf_Sven_Index, folder: [:0]const u8, readonly: bool) !void {
    // On macOS LMDB removes its semaphores when the last process closes a database.
    // Opening at that moment fails with ENOENT, although the files exist.
    var attempt: usize = 0;
    while (!c.olaf_sven_index_open(index, folder.ptr, readonly)) : (attempt += 1) {
        const retry = index.status == @as(c_int, c.ENOENT) and attempt < 1000;
        if (!retry) {
            const err = fail(index);
            _ = c.olaf_sven_index_close(index);
            return err;
        }
        _ = c.olaf_sven_index_close(index);
        olaf_cli_util.defaultIo().sleep(.fromMilliseconds(1), .awake) catch {};
    }
    if (!c.olaf_sven_index_profile(index, &profile())) {
        _ = c.olaf_sven_index_close(index);
        return error.ExtractionProfileMismatch;
    }
}

/// A process can open an LMDB folder only once at a time. Readers share the first one
/// that opens it. A writer waits for all readers and keeps new ones out.
const Shared = struct {
    var mutex: Io.Mutex = .init;
    var opened: c.Olaf_Sven_Index = undefined;
    var readers: usize = 0;

    fn read(index: *c.Olaf_Sven_Index, folder: [:0]const u8) !void {
        const io = olaf_cli_util.defaultIo();
        mutex.lockUncancelable(io);
        defer mutex.unlock(io);
        if (readers == 0) try openIndex(&opened, folder, true);
        errdefer if (readers == 0) {
            _ = c.olaf_sven_index_close(&opened);
        };
        if (!c.olaf_sven_index_share(index, &opened)) {
            _ = c.olaf_sven_index_close(index);
            return fail(index);
        }
        readers += 1;
    }

    fn release(index: *c.Olaf_Sven_Index) void {
        const io = olaf_cli_util.defaultIo();
        mutex.lockUncancelable(io);
        defer mutex.unlock(io);
        _ = c.olaf_sven_index_close(index);
        readers -= 1;
        if (readers == 0) _ = c.olaf_sven_index_close(&opened);
    }

    /// Returns with the mutex locked. Call finish() in any case.
    fn write(index: *c.Olaf_Sven_Index, folder: [:0]const u8) !void {
        const io = olaf_cli_util.defaultIo();
        while (true) {
            mutex.lockUncancelable(io);
            if (readers == 0) break;
            mutex.unlock(io);
            io.sleep(.fromMilliseconds(2), .awake) catch {};
        }
        errdefer mutex.unlock(io);
        try openIndex(index, folder, false);
    }

    /// Save the changes, or discard them after an error.
    fn finish(index: *c.Olaf_Sven_Index) !void {
        defer mutex.unlock(olaf_cli_util.defaultIo());
        if (!c.olaf_sven_index_close(index)) return fail(index);
    }
};

fn folderOf(allocator: std.mem.Allocator, config: *const Config) ![:0]u8 {
    return allocator.dupeSentinel(u8, config.db_folder, 0);
}

/// Create an empty index when there is none.
pub fn ensureIndex(allocator: std.mem.Allocator, config: *const Config) !void {
    const folder = try folderOf(allocator, config);
    defer allocator.free(folder);
    var index: c.Olaf_Sven_Index = undefined;
    try Shared.write(&index, folder);
    try Shared.finish(&index);
}

pub fn store(allocator: std.mem.Allocator, input: Input, identifier: []const u8, id: u32, config: *const Config) !Stats {
    const folder = try folderOf(allocator, config);
    defer allocator.free(folder);
    const cpu_start = c.clock();
    const engine = try Engine.init(allocator);
    defer engine.deinit();
    const recording = try allocator.create(c.Olaf_Sven_Recording);
    defer allocator.destroy(recording);

    // Many threads can extract at the same time. Only saving needs the index.
    {
        var source = try Source.open(allocator, input);
        defer source.close();
        c.olaf_sven_open(engine.sven, Source.read, &source);
        if (!c.olaf_sven_extract(engine.sven, recording)) return error.SvenProcessingFailed;
    }
    var metadata: c.Olaf_Resource_Metadata = std.mem.zeroes(c.Olaf_Resource_Metadata);
    metadata.duration = recording.duration;
    const length = @min(identifier.len, metadata.path.len - 1);
    @memcpy(metadata.path[0..length], identifier[0..length]);

    var index: c.Olaf_Sven_Index = undefined;
    try Shared.write(&index, folder);
    _ = c.olaf_sven_index_store(&index, id, &metadata, &recording.codes, &recording.cells, recording.count);
    try Shared.finish(&index);
    return .{ .audio_seconds = recording.duration, .cpu_seconds = cpuSeconds(cpu_start), .codes = recording.count };
}

/// Returns the number of deleted codes, or null when the recording is not in the index.
pub fn delete(allocator: std.mem.Allocator, id: u32, config: *const Config) !?usize {
    const folder = try folderOf(allocator, config);
    defer allocator.free(folder);
    var index: c.Olaf_Sven_Index = undefined;
    var metadata: c.Olaf_Resource_Metadata = undefined;
    try Shared.write(&index, folder);
    const found = c.olaf_sven_index_find_meta_data(&index, id, &metadata) and c.olaf_sven_index_delete(&index, id);
    try Shared.finish(&index);
    return if (found) @intCast(metadata.fingerprints) else null;
}

/// Receives accepted matches, from best to worst. The path is borrowed.
pub const Sink = struct {
    context: *anyopaque,
    deliver: *const fn (context: *anyopaque, match: Match) void,
};

/// Best match of each recording over all parts of a long query.
const Best = struct {
    match: c.Olaf_Sven_Match,
    query_start: f32,
    query_stop: f32,

    fn better(_: void, a: Best, b: Best) bool {
        return a.match.score > b.match.score;
    }
};

pub fn query(allocator: std.mem.Allocator, input: Input, config: *const Config, live: bool, sink: Sink) !Stats {
    const folder = try folderOf(allocator, config);
    defer allocator.free(folder);
    const engine = try Engine.init(allocator);
    defer engine.deinit();
    var source = try Source.open(allocator, input);
    defer source.close();
    var index: c.Olaf_Sven_Index = undefined;
    try Shared.read(&index, folder);
    defer Shared.release(&index);

    const sven = engine.sven;
    const cpu_start = c.clock();
    var best: std.ArrayList(Best) = .empty;
    defer best.deinit(allocator);
    var codes: usize = 0;
    var start: f32 = 0;
    var stop: f32 = 0;
    c.olaf_sven_open(sven, Source.read, &source);
    while (true) {
        const count = c.olaf_sven_match(sven, &index, &start, &stop);
        if (stop == start) break;
        codes += @intFromFloat(@max(1, (stop - start) * 2 - 1));
        for (sven.search.matches[0..count]) |match| {
            if (!config.diagnostic_candidates and match.score < config.min_score) continue;
            const item = Best{ .match = match, .query_start = start, .query_stop = stop };
            for (best.items) |*earlier| {
                if (earlier.match.audio_id != match.audio_id) continue;
                if (match.score > earlier.match.score) earlier.* = item;
                break;
            } else try best.append(allocator, item);
        }
        if (live) {
            try deliverBest(&index, best.items, config.max_results, sink);
            best.clearRetainingCapacity();
        }
    }
    if (sven.stream_failed) return error.SvenProcessingFailed;
    if (c.olaf_sven_index_error(&index) != null) return fail(&index);
    if (!live) try deliverBest(&index, best.items, config.max_results, sink);
    return .{ .audio_seconds = @as(f64, @floatFromInt(sven.sample_count)) / c.OLAF_SVEN_SAMPLE_RATE, .cpu_seconds = cpuSeconds(cpu_start), .codes = codes };
}

fn deliverBest(index: *c.Olaf_Sven_Index, items: []Best, limit: usize, sink: Sink) !void {
    std.mem.sort(Best, items, {}, Best.better);
    for (items[0..@min(items.len, limit)]) |item| {
        const m = item.match;
        var metadata: c.Olaf_Resource_Metadata = undefined;
        if (!c.olaf_sven_index_find_meta_data(index, m.audio_id, &metadata)) return fail(index);
        const seconds = item.query_stop - item.query_start;
        sink.deliver(sink.context, .{
            // An index has two codes per second. Report how many were compared.
            .match_count = @intFromFloat(@max(1, seconds * 2 - 1)),
            .query_start = item.query_start,
            .query_stop = item.query_stop,
            .path = std.mem.sliceTo(&metadata.path, 0),
            .match_identifier = m.audio_id,
            .reference_start = m.offset,
            .reference_stop = m.offset + m.time_factor * seconds,
            .extended = true,
            .score = m.score,
            .time_factor = m.time_factor,
            .pitch_factor = c.olaf_sven_pitch_factor(&m),
            .reference_offset = m.offset - m.time_factor * item.query_start,
            .coverage = m.similarity,
        });
    }
}

/// A snapshot for looking up recordings.
pub const Reader = struct {
    index: *c.Olaf_Sven_Index,
    allocator: std.mem.Allocator,

    pub fn open(allocator: std.mem.Allocator, config: *const Config) !Reader {
        const folder = try folderOf(allocator, config);
        defer allocator.free(folder);
        const index = try allocator.create(c.Olaf_Sven_Index);
        errdefer allocator.destroy(index);
        try Shared.read(index, folder);
        return .{ .index = index, .allocator = allocator };
    }

    pub fn close(self: Reader) void {
        Shared.release(self.index);
        self.allocator.destroy(self.index);
    }

    pub fn metadata(self: Reader, id: u32) ?c.Olaf_Resource_Metadata {
        var result: c.Olaf_Resource_Metadata = undefined;
        return if (c.olaf_sven_index_find_meta_data(self.index, id, &result)) result else null;
    }

    pub fn visit(self: Reader, callback: c.Olaf_Sven_Metadata_Callback, context: ?*anyopaque) bool {
        return c.olaf_sven_index_visit_meta_data(self.index, callback, context);
    }

    pub fn storage(self: Reader) ?c.Olaf_DB_Storage {
        var result: c.Olaf_DB_Storage = undefined;
        return if (c.olaf_sven_index_storage(self.index, &result)) result else null;
    }
};

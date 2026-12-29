//! The `sven` preset: store, query and inspect an index through src/olaf_sven.h.
//! olaf_cli_session.zig hands over to this file when the preset is selected.
const std = @import("std");
const Io = std.Io;

const c = @import("olaf_c");
const Input = @import("audio.zig").Input;
const Config = @import("olaf_cli_config.zig").Config;
const Match = @import("olaf_cli_output.zig").Match;
const olaf_cli_util = @import("olaf_cli_util.zig");
const sven_model = @import("olaf_cli_sven_model.zig");

pub fn selected(config: *const Config) bool {
    return std.mem.eql(u8, config.preset, "sven");
}

/// Identifies the model. An index only works with the model it was made with.
pub fn profile() [64:0]u8 {
    var result: [64:0]u8 = @splat(0);
    @memcpy(&result, sven_model.digest());
    return result;
}

pub const Stats = struct { audio_seconds: f64, cpu_seconds: f64, codes: usize, internal_id: u32 = 0 };

fn cpuSeconds(start: c.clock_t) f64 {
    return @as(f64, @floatFromInt(c.clock() - start)) / @as(f64, @floatFromInt(c.CLOCKS_PER_SEC));
}

/// Working memory of the C code. It is too large for the stack.
const Engine = struct {
    allocator: std.mem.Allocator,
    sven: *c.Olaf_Sven,
    fft: *c.PFFFT_Setup,

    fn init(allocator: std.mem.Allocator) !Engine {
        const data = try sven_model.data();
        var model: c.Olaf_Sven_Model = undefined;
        if (!c.olaf_sven_model_init(&model, data.ptr, data.len)) return error.InvalidSvenModel;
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

/// Calculate the codes of a recording. The caller destroys the result.
fn extract(allocator: std.mem.Allocator, context: *anyopaque, read: ReadFn) !*c.Olaf_Sven_Recording {
    const engine = try Engine.init(allocator);
    defer engine.deinit();
    const recording = try allocator.create(c.Olaf_Sven_Recording);
    errdefer allocator.destroy(recording);
    c.olaf_sven_open(engine.sven, read, context);
    if (!c.olaf_sven_extract(engine.sven, recording)) return error.SvenProcessingFailed;
    return recording;
}

const ReadFn = *const fn (?*anyopaque, [*c]f32, c_int) callconv(.c) c_int;

fn save(allocator: std.mem.Allocator, recording: *const c.Olaf_Sven_Recording, identifier: []const u8, config: *const Config) !u32 {
    var metadata: c.Olaf_Resource_Metadata = std.mem.zeroes(c.Olaf_Resource_Metadata);
    metadata.duration = recording.duration;
    const length = @min(identifier.len, metadata.path.len - 1);
    @memcpy(metadata.path[0..length], identifier[0..length]);

    const folder = try folderOf(allocator, config);
    defer allocator.free(folder);
    var index: c.Olaf_Sven_Index = undefined;
    try Shared.write(&index, folder);
    const id = (@import("olaf_cli_paths.zig").Lookup{ .sven = &index }).resolve(identifier, true) catch |err| {
        try Shared.finish(&index);
        return err;
    };
    _ = c.olaf_sven_index_store(&index, id.?, &metadata, &recording.codes, &recording.cells, recording.count);
    try Shared.finish(&index);
    return id.?;
}

pub fn store(allocator: std.mem.Allocator, input: Input, identifier: []const u8, config: *const Config) !Stats {
    const cpu_start = c.clock();
    // Many threads can extract at the same time. Only saving needs the index.
    var source = try Source.open(allocator, input);
    defer source.close();
    const recording = extract(allocator, &source, Source.read) catch |err| return input.reason(err);
    defer allocator.destroy(recording);
    const key = try save(allocator, recording, identifier, config);
    return .{ .internal_id = key, .audio_seconds = recording.duration, .cpu_seconds = cpuSeconds(cpu_start), .codes = recording.count };
}

/// First line of a cache file. Every other line has the cell and the code in hexadecimal.
const cache_header = "cell, code\n";

/// The text of the two files that `olaf cache` writes for a recording.
pub const CacheFiles = struct { codes: []u8, meta: []u8 };

/// The caller frees both texts.
pub fn cache(allocator: std.mem.Allocator, input: Input, identifier: []const u8) !CacheFiles {
    var source = try Source.open(allocator, input);
    defer source.close();
    const recording = extract(allocator, &source, Source.read) catch |err| return input.reason(err);
    defer allocator.destroy(recording);

    var codes: Io.Writer.Allocating = .init(allocator);
    defer codes.deinit();
    try codes.writer.writeAll(cache_header);
    for (recording.codes[0..recording.count], recording.cells[0..recording.count]) |*code, cell| {
        try codes.writer.print("{d}, {x}\n", .{ cell, std.mem.asBytes(code) });
    }
    const meta = try std.fmt.allocPrint(allocator, "profile={s}\npath={s}\nduration={d:.6}\nfingerprints={d}\n", .{
        sven_model.digest(), identifier, recording.duration, recording.count,
    });
    errdefer allocator.free(meta);
    return .{ .codes = try codes.toOwnedSlice(), .meta = meta };
}

/// Store a cache file. An incomplete or changed file is refused as a whole.
pub fn storeCached(allocator: std.mem.Allocator, path: []const u8, identifier: []const u8, duration: f32, count: i64, config: *const Config) !u32 {
    if (count < 1 or count > c.OLAF_SVEN_MAX_CODES) return error.MalformedCacheFile;
    const line_size = "65535, \n".len + 2 * @sizeOf(c.Olaf_Sven_Code);
    const limit = cache_header.len + @as(usize, @intCast(count)) * line_size + 1;
    const text = Io.Dir.cwd().readFileAlloc(olaf_cli_util.defaultIo(), path, allocator, .limited(limit)) catch |err|
        return if (err == error.StreamTooLong) error.MalformedCacheFile else err;
    defer allocator.free(text);
    if (!std.mem.startsWith(u8, text, cache_header)) return error.MalformedCacheFile;

    const recording = try allocator.create(c.Olaf_Sven_Recording);
    defer allocator.destroy(recording);
    recording.duration = duration;
    recording.count = 0;
    var lines = std.mem.tokenizeAny(u8, text[cache_header.len..], "\r\n");
    while (lines.next()) |line| {
        if (recording.count == count) return error.MalformedCacheFile;
        const comma = std.mem.indexOf(u8, line, ", ") orelse return error.MalformedCacheFile;
        const code = std.mem.asBytes(&recording.codes[recording.count]);
        const digits = line[comma + 2 ..];
        if (digits.len != 2 * code.len) return error.MalformedCacheFile;
        _ = std.fmt.hexToBytes(code, digits) catch return error.MalformedCacheFile;
        recording.cells[recording.count] = std.fmt.parseInt(u16, line[0..comma], 10) catch return error.MalformedCacheFile;
        recording.count += 1;
    }
    if (recording.count != count) return error.MalformedCacheFile;
    return save(allocator, recording, identifier, config);
}

/// Passes audio on to the network and prints the band levels of every frame on the way.
const Spectra = struct {
    source: *Source,
    writer: *Io.Writer,
    state: c.Olaf_Sven_Spectrum = undefined,
    frame: u64 = 0,
    failed: bool = false,

    fn read(context: ?*anyopaque, samples: [*c]f32, count: c_int) callconv(.c) c_int {
        const self: *Spectra = @ptrCast(@alignCast(context.?));
        const read_count = Source.read(self.source, samples, count);
        if (read_count > 0) self.write(samples[0..@intCast(read_count)]) catch {
            self.failed = true;
            return -1;
        };
        return read_count;
    }

    fn write(self: *Spectra, samples: []const f32) !void {
        var levels: [c.OLAF_SVEN_BANDS]f32 = undefined;
        var next: [*c]const f32 = samples.ptr;
        var left = samples.len;
        while (c.olaf_sven_spectrum_next(&self.state, &next, &left, &levels)) : (self.frame += 1) {
            try self.writer.print("{{\"type\":\"spectrum\",\"frame\":{d},\"sample\":{d},\"values\":[", .{ self.frame, self.frame * c.OLAF_SVEN_STEP_SIZE });
            for (levels, 0..) |level, band| try self.writer.print("{s}{d:.3}", .{ if (band > 0) "," else "", level });
            try self.writer.writeAll("]}\n");
        }
    }
};

/// Write the records of `olaf print`. A code has its cell as hash, which is what a search looks up.
pub fn print(allocator: std.mem.Allocator, input: Input, spectra: bool) !void {
    var buffer: [16 * 1024]u8 = undefined;
    var stdout = Io.File.stdout().writerStreaming(olaf_cli_util.defaultIo(), &buffer);
    const w = &stdout.interface;
    try w.print("{{\"type\":\"axis\",\"preset\":\"sven\",\"profile\":\"{s}\",\"sample_rate\":{d},\"hop\":{d},\"bands_per_octave\":{d},\"unit\":\"decibel\",\"latency_samples\":{d},\"block_samples\":{d},\"hz\":[", .{
        sven_model.digest(), c.OLAF_SVEN_SAMPLE_RATE, c.OLAF_SVEN_STEP_SIZE, c.OLAF_SVEN_BANDS_PER_OCTAVE, c.OLAF_SVEN_BLOCK_SIZE, c.OLAF_SVEN_BLOCK_SIZE,
    });
    for (0..c.OLAF_SVEN_BANDS) |band| try w.print("{s}{d:.4}", .{ if (band > 0) "," else "", c.olaf_sven_spectrum_frequency(@intCast(band)) });
    try w.writeAll("]}\n");

    var source = try Source.open(allocator, input);
    defer source.close();
    var printer = Spectra{ .source = &source, .writer = w };
    const fft = c.pffft_new_setup(c.OLAF_SVEN_BLOCK_SIZE, c.PFFFT_REAL) orelse return error.OutOfMemory;
    defer c.pffft_destroy_setup(fft);
    c.olaf_sven_spectrum_init(&printer.state, fft);
    const recording = extract(allocator, if (spectra) &printer else &source, if (spectra) Spectra.read else Source.read) catch |err| {
        try w.flush();
        return if (printer.failed) error.WriteFailed else input.reason(err);
    };
    defer allocator.destroy(recording);
    for (recording.codes[0..recording.count], recording.cells[0..recording.count], 0..) |*code, cell, i| {
        try w.print("{{\"type\":\"fingerprint\",\"frame\":{d},\"hash\":{d},\"code\":\"{x}\"}}\n", .{ i * c.OLAF_SVEN_FRAMES_PER_CODE, cell, std.mem.asBytes(code) });
    }
    try w.print("{{\"type\":\"end\",\"samples\":{d}}}\n", .{@as(u64, @intFromFloat(@round(recording.duration * c.OLAF_SVEN_SAMPLE_RATE)))});
    try w.flush();
}

/// Returns the number of deleted codes, or null when the recording is not in the index.
pub fn delete(allocator: std.mem.Allocator, id: u32, expected: []const u8, config: *const Config) !?usize {
    const folder = try folderOf(allocator, config);
    defer allocator.free(folder);
    var index: c.Olaf_Sven_Index = undefined;
    var metadata: c.Olaf_Resource_Metadata = undefined;
    try Shared.write(&index, folder);
    const found = c.olaf_sven_index_find_meta_data(&index, id, &metadata) and
        std.mem.eql(u8, expected, std.mem.sliceTo(&metadata.path, 0)) and
        c.olaf_sven_index_delete(&index, id);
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
    if (sven.stream_failed) return input.reason(error.SvenProcessingFailed);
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
            // The number of compared codes says nothing about a match. Other presets rank
            // matches by their count, so report the score in hundredths.
            .match_count = @intFromFloat(@round(@max(1, 100 * m.score))),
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

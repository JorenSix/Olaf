//! Every record the CLI prints, in one place: store summaries and skip
//! records (stderr), query result rows and query JSON objects (stdout), plus
//! the shared CSV / JSON escaping.
const std = @import("std");
const builtin = @import("builtin");
const Io = std.Io;

const c = @import("olaf_cli_core.zig").c;
const olaf_cli_util = @import("olaf_cli_util.zig");

/// The --format value. Store records support all three; query output has no
/// human form (`human` means CSV there).
pub const Format = enum { human, csv, json };
pub const StoreFormat = Format;
pub const OutputFormat = enum { csv, json };

// Keep the legacy cpu_seconds key in CSV and JSON for existing parsers.
pub const store_csv_header = "action,file_index,file_total,audio_identifier,internal_id,fingerprints,audio_seconds,cpu_seconds,fingerprints_per_second,realtime_factor\n";

pub const query_csv_header = "query_index, total_queries, query_path, query_offset, match_count, query_start, query_stop, path, match_identifier, reference_start, reference_stop\n";

pub fn needsCsvQuotes(s: []const u8) bool {
    return std.mem.indexOfAny(u8, s, ",\"\r\n") != null;
}

/// RFC 4180-style field: quoted only when it contains a comma, quote or line
/// break, with embedded quotes doubled.
pub fn csvField(w: *Io.Writer, s: []const u8) !void {
    if (!needsCsvQuotes(s)) return w.writeAll(s);
    try w.writeByte('"');
    for (s) |ch| {
        if (ch == '"') try w.writeByte('"');
        try w.writeByte(ch);
    }
    try w.writeByte('"');
}

/// A JSON string. Paths are bytes, not necessarily UTF-8 (e.g. Latin-1
/// file names on Linux): valid UTF-8 sequences are copied, any other byte is
/// written as \u00XX (read as Latin-1), so the output is always valid JSON.
pub fn jsonString(w: *Io.Writer, s: []const u8) !void {
    try w.writeByte('"');
    var i: usize = 0;
    while (i < s.len) {
        const ch = s[i];
        if (ch >= 0x80) {
            const n = std.unicode.utf8ByteSequenceLength(ch) catch 0;
            if (n > 0 and i + n <= s.len and std.unicode.utf8ValidateSlice(s[i .. i + n])) {
                try w.writeAll(s[i .. i + n]);
                i += n;
            } else {
                try w.print("\\u{x:0>4}", .{ch});
                i += 1;
            }
            continue;
        }
        switch (ch) {
            '"' => try w.writeAll("\\\""),
            '\\' => try w.writeAll("\\\\"),
            '\n' => try w.writeAll("\\n"),
            '\r' => try w.writeAll("\\r"),
            '\t' => try w.writeAll("\\t"),
            0x08 => try w.writeAll("\\b"),
            0x0C => try w.writeAll("\\f"),
            else => if (ch < 0x20) try w.print("\\u{x:0>4}", .{ch}) else try w.writeByte(ch),
        }
        i += 1;
    }
    try w.writeByte('"');
}

test "jsonString always produces valid JSON" {
    var buf: [256]u8 = undefined;
    var w = Io.Writer.fixed(&buf);
    // Latin-1 "é" (invalid UTF-8), UTF-8 "é", a quote and a control char.
    try jsonString(&w, "caf\xe9 / caf\xc3\xa9 \"q\" \x01");
    const out = w.buffered();
    try std.testing.expectEqualStrings("\"caf\\u00e9 / caf\xc3\xa9 \\\"q\\\" \\u0001\"", out);
    const parsed = try std.json.parseFromSlice(std.json.Value, std.testing.allocator, out, .{});
    defer parsed.deinit();
    try std.testing.expectEqualStrings("caf\xc3\xa9 / caf\xc3\xa9 \"q\" \x01", parsed.value.string);
}

/// Format a float with libc printf semantics ("%.3f"). Query output has
/// always been printed by C printf; this keeps its rounding byte-identical.
pub fn cFloat(w: *Io.Writer, comptime fmt: [:0]const u8, value: f64) !void {
    var buf: [64]u8 = undefined;
    const n = c.snprintf(&buf, buf.len, fmt.ptr, value);
    try w.writeAll(buf[0..@intCast(n)]);
}

/// Write `bytes` in one call: to stderr (store records) with the Zig writer,
/// or to libc stdout (query output), which the core also prints its result
/// header to, so header and rows stay in order.
fn emitStderr(bytes: []const u8) !void {
    try Io.File.stderr().writeStreamingAll(olaf_cli_util.defaultIo(), bytes);
}

pub fn emitStdout(bytes: []const u8) void {
    const out = cStdout();
    _ = c.fwrite(bytes.ptr, 1, bytes.len, out);
    // libc fully buffers a piped/redirected stdout: without a flush, live
    // (raw stdin) results appeared in 4 KiB chunks and were lost when the
    // process was interrupted.
    _ = c.fflush(out);
}

/// libc's `stdout`: an inline function in the macOS headers, a variable in
/// glibc/musl, and a runtime call (`__acrt_iob_func(1)`) in the Windows CRT,
/// whose translated constant cannot be evaluated at comptime.
fn cStdout() *c.FILE {
    // OpenBSD's stdout macro casts an opaque FILE pointer.
    if (builtin.os.tag == .openbsd) return @ptrCast(c.__stdout);
    if (builtin.os.tag == .windows) return __acrt_iob_func(1);
    const f: ?*c.FILE = if (@typeInfo(@TypeOf(c.stdout)) == .@"fn") c.stdout() else c.stdout;
    return f.?;
}

extern "c" fn __acrt_iob_func(index: c_uint) *c.FILE;

/// Records are built in memory and written with one call (so parallel
/// workers never interleave inside a record). Most fit on the stack; long
/// paths or identifiers spill to the heap instead of being dropped.
fn recordAllocator(buffer: *[4096]u8) std.heap.BufferFirstAllocator {
    return .init(buffer, std.heap.page_allocator);
}

// ---------------------------------------------------------------------------
// Store records (stderr)
// ---------------------------------------------------------------------------

pub const StoreSummary = struct {
    index: usize,
    total: usize,
    audio_identifier: []const u8,
    internal_id: u32,
    fingerprints: usize,
    audio_seconds: f64,
    elapsed_seconds: f64,
};

pub fn writeStoreSummary(format: StoreFormat, s: StoreSummary) !void {
    var buffer: [4096]u8 = undefined;
    var sfa = recordAllocator(&buffer);
    var record: Io.Writer.Allocating = .init(sfa.allocator());
    defer record.deinit();
    try formatStoreSummary(&record.writer, format, s);
    // One write per record: POSIX keeps writes <= PIPE_BUF atomic, so
    // threaded workers don't interleave bytes mid-record.
    try emitStderr(record.written());
}

pub fn formatStoreSummary(w: *Io.Writer, format: StoreFormat, s: StoreSummary) !void {
    const file_index = s.index + 1; // user-facing index is 1-based
    const fp_per_second: f64 = if (s.audio_seconds > 0.0) @as(f64, @floatFromInt(s.fingerprints)) / s.audio_seconds else 0.0;
    const realtime_factor: f64 = if (s.elapsed_seconds > 0.0) s.audio_seconds / s.elapsed_seconds else 0.0;

    switch (format) {
        .human => {
            try writeIndex(w, s.index, s.total);
            try w.print(" Stored {d} fp's from {d:.1}s ({d:.0} fp/s) in {d:.3}s ({d:.2} times realtime)\n", .{
                s.fingerprints, s.audio_seconds, fp_per_second, s.elapsed_seconds, realtime_factor,
            });
        },
        .csv => {
            try w.print("store,{d},{d},", .{ file_index, s.total });
            try csvField(w, s.audio_identifier);
            try w.print(",{d},{d},{d:.1},{d:.3},{d:.1},{d:.3}\n", .{
                s.internal_id, s.fingerprints, s.audio_seconds, s.elapsed_seconds, fp_per_second, realtime_factor,
            });
        },
        .json => {
            try w.print("{{\"action\":\"store\",\"file_index\":{d},\"file_total\":{d},\"audio_identifier\":", .{ file_index, s.total });
            try jsonString(w, s.audio_identifier);
            try w.print(",\"internal_id\":{d},\"fingerprints\":{d},\"audio_seconds\":{d:.1},\"cpu_seconds\":{d:.3},\"fingerprints_per_second\":{d:.1},\"realtime_factor\":{d:.3}}}\n", .{
                s.internal_id, s.fingerprints, s.audio_seconds, s.elapsed_seconds, fp_per_second, realtime_factor,
            });
        },
    }
}

/// "index/total" with the index zero-padded to the width of `total`
/// ("01/35", but "1/7"); `index` is 0-based.
fn writeIndex(w: *Io.Writer, index: usize, total: usize) !void {
    var idx_buf: [32]u8 = undefined;
    const idx_str = try std.fmt.bufPrint(&idx_buf, "{d}", .{index + 1});
    var total_buf: [32]u8 = undefined;
    const width = (try std.fmt.bufPrint(&total_buf, "{d}", .{total})).len;
    try w.splatByteAll('0', width -| idx_str.len);
    try w.print("{s}/{d}", .{ idx_str, total });
}

/// "Skipped, already indexed" record, numbered like store records. CSV rows
/// keep the store_csv_header column count with empty numeric fields.
pub fn writeStoreSkip(format: StoreFormat, index: usize, total: usize, audio_identifier: []const u8, internal_id: u32) !void {
    var buffer: [4096]u8 = undefined;
    var sfa = recordAllocator(&buffer);
    var record: Io.Writer.Allocating = .init(sfa.allocator());
    defer record.deinit();
    try formatStoreSkip(&record.writer, format, index, total, audio_identifier, internal_id);
    try emitStderr(record.written());
}

pub fn formatStoreSkip(w: *Io.Writer, format: StoreFormat, index: usize, total: usize, audio_identifier: []const u8, internal_id: u32) !void {
    switch (format) {
        .human => {
            try writeIndex(w, index, total);
            try w.print(" Skipped (already indexed, use -f to re-store): {s}\n", .{audio_identifier});
        },
        .csv => {
            try w.print("skip,{d},{d},", .{ index + 1, total });
            try csvField(w, audio_identifier);
            try w.print(",{d},,,,,\n", .{internal_id});
        },
        .json => {
            try w.print("{{\"action\":\"skip\",\"file_index\":{d},\"file_total\":{d},\"audio_identifier\":", .{ index + 1, total });
            try jsonString(w, audio_identifier);
            try w.print(",\"internal_id\":{d}}}\n", .{internal_id});
        },
    }
}

/// One line per deleted file, numbered like store records.
pub fn writeDeleteRecord(index: usize, total: usize, audio_identifier: []const u8, deleted: ?usize, reason: []const u8) !void {
    var buffer: [4096]u8 = undefined;
    var sfa = recordAllocator(&buffer);
    var record: Io.Writer.Allocating = .init(sfa.allocator());
    defer record.deinit();
    const w = &record.writer;
    try writeIndex(w, index, total);
    if (deleted) |n| {
        try w.print(" Deleted {d} fingerprints: {s}\n", .{ n, audio_identifier });
    } else {
        try w.print(" Nothing to delete ({s}): {s}\n", .{ reason, audio_identifier });
    }
    try emitStderr(record.written());
}

// ---------------------------------------------------------------------------
// Query output (stdout)
// ---------------------------------------------------------------------------

/// One match reported by the core's result callback. `path` is only valid
/// during the callback unless copied.
pub const Match = struct {
    match_count: i32,
    query_start: f32,
    query_stop: f32,
    path: []const u8,
    match_identifier: u32,
    relative_path: ?[]const u8 = null,
    label: bool = false,
    rest_response: bool = false,
    unavailable: bool = false,
    reference_start: f32,
    reference_stop: f32,
    /// Extra alignment diagnostics are emitted only for extended matches.
    extended: bool = false,
    score: f64 = 0,
    time_factor: f64 = 1,
    pitch_factor: f64 = 1,
    reference_offset: f64 = 0,
    ambiguous: bool = false,
    alternative_reference_offset: f64 = 0,
    alternative_score: f64 = 0,
    coverage: f64 = 0,
};

/// Which query a row belongs to (the first four CSV columns).
pub const QueryInfo = struct {
    index: usize,
    total: usize,
    path: []const u8,
    offset: f32,
};

/// One CSV result row:
/// "1 ,2 ,query, 0.000, 12 ,1.936 ,19.304, ref, 3517681762, 70.864, 88.232"
pub fn writeMatchRow(q: QueryInfo, m: Match) void {
    var buffer: [4096]u8 = undefined;
    var sfa = recordAllocator(&buffer);
    var record: Io.Writer.Allocating = .init(sfa.allocator());
    defer record.deinit();
    formatMatchRow(&record.writer, q, m) catch return; // only when out of memory
    emitStdout(record.written());
}

/// One query's CSV block as the core prints it: the header, then a row per
/// match, or the "no results" row (match_count 0) when there are none. Used
/// for results that did not come from the local core (`olaf rest query`).
pub fn writeQueryCsv(q: QueryInfo, matches: []const Match) !void {
    var buffer: [4096]u8 = undefined;
    var sfa = recordAllocator(&buffer);
    var record: Io.Writer.Allocating = .init(sfa.allocator());
    defer record.deinit();
    const w = &record.writer;
    try w.writeAll(query_csv_header);
    for (matches) |m| try formatMatchRow(w, q, m);
    if (matches.len == 0) try formatMatchRow(w, q, .{
        .match_count = 0,
        .query_start = 0,
        .query_stop = 0,
        .path = "",
        .match_identifier = 0,
        .reference_start = 0,
        .reference_stop = 0,
    });
    emitStdout(record.written());
}

fn formatMatchRow(w: *Io.Writer, q: QueryInfo, m: Match) !void {
    try w.print("{d} ,{d} ,", .{ q.index + 1, q.total });
    try csvField(w, q.path);
    try w.writeAll(", ");
    try cFloat(w, "%.3f", q.offset);
    try w.print(", {d} ,", .{m.match_count});
    try cFloat(w, "%.3f", m.query_start);
    try w.writeAll(" ,");
    try cFloat(w, "%.3f", m.query_stop);
    // RFC 4180 only recognises a quote directly after the separator, so a
    // quoted path must not get the usual leading space.
    try w.writeAll(if (needsCsvQuotes(m.path)) "," else ", ");
    try csvField(w, m.path);
    try w.print(", {d}, ", .{m.match_identifier});
    try cFloat(w, "%.3f", m.reference_start);
    try w.writeAll(", ");
    try cFloat(w, "%.3f", m.reference_stop);
    try w.writeAll("\n");
}

pub const QueryStats = struct {
    fingerprints: usize,
    audio_seconds: f64,
    elapsed_seconds: f64,
};

/// One pretty-printed JSON object per query (not NDJSON: callers that
/// concatenate queries see a stream of objects).
pub fn writeQueryJson(allocator: std.mem.Allocator, q: QueryInfo, stats: QueryStats, matches: []const Match) !void {
    var out: Io.Writer.Allocating = .init(allocator);
    defer out.deinit();
    try formatQueryJson(&out.writer, q, stats, matches);
    emitStdout(out.written());
}

pub fn formatQueryJson(w: *Io.Writer, q: QueryInfo, stats: QueryStats, matches: []const Match) !void {
    const fp_per_second: f64 = if (stats.audio_seconds > 0.0) @as(f64, @floatFromInt(stats.fingerprints)) / stats.audio_seconds else 0.0;
    const realtime_factor: f64 = if (stats.elapsed_seconds > 0.0) stats.audio_seconds / stats.elapsed_seconds else 0.0;

    try w.print("{{\n  \"query_index\": {d},\n  \"total_queries\": {d},\n  \"query_path\": ", .{ q.index + 1, q.total });
    try jsonString(w, q.path);
    try w.writeAll(",\n  \"query_offset\": ");
    try cFloat(w, "%.3f", q.offset);
    try w.print(",\n  \"query_fingerprints\": {d},\n  \"query_duration_seconds\": ", .{stats.fingerprints});
    try cFloat(w, "%.3f", stats.audio_seconds);
    try w.writeAll(",\n  \"fingerprints_per_second\": ");
    try cFloat(w, "%.3f", fp_per_second);
    try w.writeAll(",\n  \"search_time_seconds\": ");
    try cFloat(w, "%.3f", stats.elapsed_seconds);
    try w.writeAll(",\n  \"realtime_factor\": ");
    try cFloat(w, "%.3f", realtime_factor);
    try w.writeAll(",\n  \"matches\": [");
    for (matches, 0..) |m, i| {
        try w.print("{s}\n    {{\n      \"match_count\": {d},\n      \"query_start\": ", .{ if (i == 0) "" else ",", m.match_count });
        try cFloat(w, "%.3f", m.query_start);
        try w.writeAll(",\n      \"query_stop\": ");
        try cFloat(w, "%.3f", m.query_stop);
        try w.writeAll(",\n      \"path\": ");
        try jsonString(w, m.path);
        if (m.rest_response) {
            if (m.relative_path) |sub| {
                try w.writeAll(", \"relative_path\": ");
                try jsonString(w, sub);
            }
            if (m.label) try w.writeAll(", \"opaque_id\": true");
            if (m.label or m.unavailable) try w.writeAll(", \"audio_unavailable\": true");
        }
        try w.print(",\n      \"match_identifier\": {d},\n      \"reference_start\": ", .{m.match_identifier});
        try cFloat(w, "%.3f", m.reference_start);
        try w.writeAll(",\n      \"reference_stop\": ");
        try cFloat(w, "%.3f", m.reference_stop);
        if (m.extended) {
            if (!(m.pitch_factor > 0 and m.time_factor > 0)) return error.InvalidAlignment;
            inline for (.{ "score", "time_factor", "pitch_factor", "reference_offset", "coverage" }) |field| {
                const value = @field(m, field);
                if (!std.math.isFinite(value)) return error.InvalidAlignment;
                try w.print(",\n      \"{s}\": {d}", .{ field, value });
            }
            if (m.ambiguous) {
                if (!std.math.isFinite(m.alternative_reference_offset) or !std.math.isFinite(m.alternative_score)) return error.InvalidAlignment;
                try w.print(",\n      \"ambiguous\": true,\n      \"alternative_reference_offset\": {d},\n      \"alternative_score\": {d}", .{ m.alternative_reference_offset, m.alternative_score });
            }
            try w.print(",\n      \"pitch_cents\": {d:.3},\n      \"inlier_count\": {d}", .{ 1200 * @log2(m.pitch_factor), m.match_count });
        }
        try w.writeAll("\n    }");
    }
    if (matches.len > 0) try w.writeAll("\n  ");
    try w.writeAll("]\n}\n");
}

test "store summaries retain fractional realtime factors" {
    const stats = StoreSummary{ .index = 0, .total = 1, .audio_identifier = "sample", .internal_id = 1, .fingerprints = 2, .audio_seconds = 1, .elapsed_seconds = 4 };
    for ([_]StoreFormat{ .human, .csv, .json }, [_][]const u8{ "0.25 times realtime", ",0.250\n", "\"realtime_factor\":0.250" }) |format, expected| {
        var out: Io.Writer.Allocating = .init(std.testing.allocator);
        defer out.deinit();
        try formatStoreSummary(&out.writer, format, stats);
        try std.testing.expect(std.mem.indexOf(u8, out.written(), expected) != null);
    }
}

test "alignment JSON preserves scale and offset while legacy matches keep their shape" {
    const allocator = std.testing.allocator;
    var out: Io.Writer.Allocating = .init(allocator);
    defer out.deinit();
    const classic = Match{ .match_count = 12, .query_start = 1, .query_stop = 2, .reference_start = 3, .reference_stop = 4, .match_identifier = 7, .path = "recording" };
    var aligned = classic;
    aligned.extended = true;
    aligned.time_factor = 1.1;
    aligned.pitch_factor = 0.9;
    aligned.coverage = 0.7;
    aligned.score = 0.07328;
    aligned.reference_offset = -2.5;
    aligned.ambiguous = true;
    aligned.alternative_reference_offset = 7.25;
    aligned.alternative_score = 0.071;
    try formatQueryJson(&out.writer, .{ .index = 0, .total = 1, .path = "query", .offset = 0 }, .{ .fingerprints = 200, .audio_seconds = 4, .elapsed_seconds = 0.2 }, &.{ classic, aligned });
    const json = try std.json.parseFromSlice(std.json.Value, allocator, out.written(), .{});
    defer json.deinit();
    const matches = json.value.object.get("matches").?.array.items;
    try std.testing.expect(!matches[0].object.contains("score"));
    try std.testing.expect(!matches[0].object.contains("ambiguous"));
    const hit = matches[1].object;
    try std.testing.expect(hit.get("ambiguous").?.bool);
    try std.testing.expectEqual(@as(f64, 7.25), hit.get("alternative_reference_offset").?.float);
    try std.testing.expectEqual(@as(f64, 0.071), hit.get("alternative_score").?.float);
    try std.testing.expectEqual(@as(f64, 0.07328), hit.get("score").?.float);
    try std.testing.expectEqual(@as(f64, -2.5), hit.get("reference_offset").?.float);
    try std.testing.expectEqual(@as(f64, 1.1), hit.get("time_factor").?.float);
    try std.testing.expectApproxEqAbs(@as(f64, -182.404), hit.get("pitch_cents").?.float, 0.001);
    try std.testing.expectEqual(@as(i64, 12), hit.get("inlier_count").?.integer);
}

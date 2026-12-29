const std = @import("std");
const session = @import("../olaf_cli_session.zig");
const output = @import("../olaf_cli_output.zig");
const types = @import("../olaf_cli_types.zig");
const Writer = std.Io.Writer;

pub const CommandInfo = struct {
    pub const name = "stats";
    pub const description = "Summarize the indexed collection. File limits never change the totals.";
    pub const options = &[_]types.Option{
        .{ .name = "--relative", .text = "Show portable reference paths relative to music_dir." },
        .{ .name = "--files", .text = "List recordings in database order." },
        .{ .name = "--limit n", .text = "Show the first n recordings (implies --files)." },
        .{ .name = "--db", .text = "Include LMDB page size, tree depth and entry count." },
        .{ .name = "--verbose", .text = "Include both --files and --db (also with config verbose=true)." },
        .{ .name = "--format human|json|csv", .text = "Output format (default: human). CSV ends with a summary row." },
        .{ .name = "-h, --help", .text = "Show this help." },
    };
    pub const help = "[--files] [--relative] [--limit n] [--db] [--verbose] [--format human|json|csv]";
    pub const needs_audio_files = false;
    pub const flags = &[_]types.Flag{ .relative, .files, .limit, .db, .verbose, .format };
};

pub fn execute(allocator: std.mem.Allocator, args: *types.Args) !void {
    const config = args.config.?;
    const verbose = config.verbose or args.verbose;
    var buffer: [16384]u8 = undefined;
    var stdout = std.Io.File.stdout().writerStreaming(args.io, &buffer);
    var report = Report{
        .w = &stdout.interface,
        .root = config.music_dir,
        .short = args.relative,
        .format = args.format orelse .human,
        .files = args.files or verbose,
        .db = args.db or verbose,
        .limit = args.limit orelse std.math.maxInt(u64),
    };
    var db = try session.ReadDb.open(allocator, config);
    defer if (db) |*handle| handle.close();
    try report.begin();
    const storage = if (db) |*handle| try handle.report(&report) else std.mem.zeroes(session.ReadDb.Storage);
    try report.finish(config.db_folder, storage);
    try report.w.flush();
}

fn number(value: u64) f64 {
    return @floatFromInt(value);
}

fn grouped(buf: *[26]u8, value: u64) []const u8 {
    var n = value;
    var i = buf.len;
    while (true) {
        i -= 1;
        buf[i] = '0' + @as(u8, @intCast(n % 10));
        n /= 10;
        if (n == 0) return buf[i..];
        if ((buf.len - i) % 4 == 3) {
            i -= 1;
            buf[i] = ',';
        }
    }
}

fn size(w: *Writer, bytes: f64) !void {
    var value = bytes;
    const units = [_][]const u8{ "B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB" };
    var i: usize = 0;
    while (value >= 1024 and i + 1 < units.len) : (i += 1) value /= 1024;
    try w.print("{d:.2} {s}\n", .{ value, units[i] });
}

fn duration(w: *Writer, seconds: f64) !void {
    if (seconds >= 1e18) return w.print("{d:.1}s", .{seconds});
    const ticks: u64 = @intFromFloat(@round(seconds * 10));
    try w.print("{d}:{d:0>2}:{d:0>2}.{d}", .{ ticks / 36000, ticks / 600 % 60, ticks / 10 % 60, ticks % 10 });
}

// Rows precede the summary so every format needs just one cursor and bounded memory.
const Report = struct {
    root: []const u8 = "",
    short: bool = false,
    w: *Writer,
    format: output.Format,
    files: bool,
    db: bool,
    limit: u64,
    count: u64 = 0,
    seconds: f64 = 0,
    prints: u64 = 0,

    fn begin(self: *Report) !void {
        switch (self.format) {
            .human => {},
            .json => try self.w.writeAll(if (self.files) "{\"files\":[" else "{"),
            .csv => {
                try self.w.writeAll("type,id,path,duration_seconds,fingerprints,fingerprints_per_second,recordings,database_bytes,bytes_per_hour");
                if (self.db) try self.w.writeAll(",page_size_bytes,tree_depth,index_entries");
                try self.w.writeByte('\n');
            },
        }
    }

    pub fn record(self: *Report, id: u32, meta: session.ResourceMeta) !void {
        if (meta.fingerprints < 0 or !std.math.isFinite(meta.duration) or meta.duration < 0) return error.InvalidMetadata;
        const prints: u64 = @intCast(meta.fingerprints);
        const seconds: f64 = meta.duration;
        self.count += 1;
        self.prints = try std.math.add(u64, self.prints, prints);
        self.seconds += seconds;
        if (!self.files or self.count > self.limit) return;
        var path_buf: [std.fs.max_path_bytes + 512]u8 = undefined;
        var path_allocator = std.heap.FixedBufferAllocator.init(&path_buf);
        const a = path_allocator.allocator();
        const shown = try @import("../olaf_cli_paths.zig").display(a, self.root, meta.path, self.short);
        defer a.free(shown);
        const rate = if (seconds > 0) number(prints) / seconds else 0;
        const w = self.w;
        switch (self.format) {
            .human => {
                if (self.count == 1) try w.writeAll("        ID  Duration    Fingerprints    FP/s  Path\n");
                try w.print("{d:>10}  ", .{id});
                try duration(w, seconds);
                var buf: [26]u8 = undefined;
                try w.print("  {s:>12}  {d:>6.2}  {s}\n", .{ grouped(&buf, prints), rate, shown });
            },
            .json => {
                if (self.count > 1) try w.writeByte(',');
                try w.print("{{\"id\":{d},\"path\":", .{id});
                try output.jsonString(w, shown);
                try w.print(",\"duration_seconds\":{d},\"fingerprints\":{d},\"fingerprints_per_second\":{d}}}", .{ seconds, prints, rate });
            },
            .csv => {
                try w.print("file,{d},", .{id});
                try output.csvField(w, shown);
                try w.print(",{d},{d},{d},,,", .{ seconds, prints, rate });
                if (self.db) try w.writeAll(",,,");
                try w.writeByte('\n');
            },
        }
    }

    fn finish(self: *Report, path: []const u8, storage: session.ReadDb.Storage) !void {
        const rate = if (self.seconds > 0) number(self.prints) / self.seconds else 0;
        const per_hour = if (self.seconds > 0) number(storage.file_bytes) * 3600 / self.seconds else 0;
        const w = self.w;
        switch (self.format) {
            .human => {
                var buf: [26]u8 = undefined;
                if (self.files and self.count != 0) try w.writeByte('\n');
                try w.print("Olaf database\n  Location             {s}\n", .{path});
                try w.print("  Recordings           {s}\n", .{grouped(&buf, self.count)});
                try w.writeAll("  Audio duration       ");
                if (self.seconds >= 3600 and self.seconds < 1e18) {
                    const hours: u64 = @intFromFloat(self.seconds / 3600);
                    const minutes: u64 = @intFromFloat(self.seconds / 60);
                    try w.print("{s} h {d} min", .{ grouped(&buf, hours), minutes % 60 });
                } else try duration(w, self.seconds);
                try w.print("\n  Fingerprints         {s}\n", .{grouped(&buf, self.prints)});
                try w.print("  Fingerprints/second  {d:.2}\n", .{rate});
                try w.writeAll("  Database size        ");
                try size(w, number(storage.file_bytes));
                try w.writeAll("  Storage per hour     ");
                try size(w, per_hour);
                if (self.db) {
                    try w.print("\nLMDB\n  Page size            {s} bytes\n", .{grouped(&buf, storage.page_size)});
                    try w.print("  B-tree depth         {d}\n", .{storage.depth});
                    try w.print("  Index entries        {s}\n", .{grouped(&buf, storage.entries)});
                }
            },
            .json => {
                if (self.files) try w.writeAll("],");
                try w.writeAll("\"location\":");
                try output.jsonString(w, path);
                try w.print(",\"recordings\":{d},\"duration_seconds\":{d},\"fingerprints\":{d},\"fingerprints_per_second\":{d},\"database_bytes\":{d},\"bytes_per_hour\":{d}", .{ self.count, self.seconds, self.prints, rate, storage.file_bytes, per_hour });
                if (self.db) try w.print(",\"db\":{{\"page_size_bytes\":{d},\"tree_depth\":{d},\"index_entries\":{d}}}", .{ storage.page_size, storage.depth, storage.entries });
                try w.writeAll("}\n");
            },
            .csv => {
                try w.writeAll("summary,,");
                try output.csvField(w, path);
                try w.print(",{d},{d},{d},{d},{d},{d}", .{ self.seconds, self.prints, rate, self.count, storage.file_bytes, per_hour });
                if (self.db) try w.print(",{d},{d},{d}", .{ storage.page_size, storage.depth, storage.entries });
                try w.writeByte('\n');
            },
        }
    }
};

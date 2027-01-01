//! Fast local diagnostics. Never enumerate the collection or create storage.
const std = @import("std");
const builtin = @import("builtin");
const c = @import("olaf_c");
const config = @import("../olaf_cli_config.zig");
const session = @import("../olaf_cli_session.zig");
const types = @import("../olaf_cli_types.zig");
const util = @import("../olaf_cli_util.zig");
const Io = std.Io;
const A = std.mem.Allocator;
const Str = []const u8;
const version = @import("cli_options").version;
const platform = @tagName(builtin.os.tag) ++ " " ++ @tagName(builtin.cpu.arch);

pub const CommandInfo = struct {
    pub const name = "doctor";
    pub const description = "Check configuration, audio decoding, storage and index compatibility without scanning recordings.";
    pub const help = "[--format human|json]";
    pub const needs_audio_files = false;
    pub const flags = &[_]types.Flag{.format};
    pub const options = &[_]types.Option{
        .{ .name = "--format human|json", .text = "Print a short report (default) or JSON. Exit 1 if any check fails." },
    };
};

const Status = enum { OK, WARN, FAIL, SKIP };
const Check = struct { name: Str, status: Status, detail: Str, remedy: ?Str };
const Report = struct {
    a: A,
    io: Io,
    checks: std.ArrayList(Check) = .empty,
    ok: bool = true,
    warnings: bool = false,

    fn add(r: *Report, name: Str, status: Status, detail: Str, remedy: ?Str) !void {
        if (status == .FAIL) r.ok = false;
        if (status == .WARN) r.warnings = true;
        try r.checks.append(r.a, .{ .name = name, .status = status, .detail = detail, .remedy = remedy });
    }

    fn finish(r: *Report, json: bool) !void {
        var buf: [4096]u8 = undefined;
        var out = Io.File.stdout().writerStreaming(r.io, &buf);
        const w = &out.interface;
        if (json) {
            try std.json.Stringify.value(.{ .version = version, .platform = platform, .ok = r.ok, .checks = r.checks.items }, .{}, w);
            try w.writeByte('\n');
        } else {
            try w.writeAll("Olaf " ++ version ++ " · " ++ platform ++ "\n\n");
            for (r.checks.items) |item| {
                try w.print("[{s}]\t{s:<16} {s}\n", .{ @tagName(item.status), item.name, item.detail });
                if (item.remedy) |hint| try w.print("        {s}\n", .{hint});
            }
            try w.writeAll(if (!r.ok) "\nSome checks failed.\n" else if (r.warnings) "\nCompleted with warnings.\n" else "\nAll checks passed.\n");
        }
        try w.flush();
        if (!r.ok) return error.ProcessingFailed;
    }

    fn directory(r: *Report, name: Str, path: Str, writable: bool) !?Str {
        const parent = accessible(r.a, r.io, path, writable) catch |err| {
            try r.add(name, .FAIL, try std.fmt.allocPrint(r.a, "{s} ({s})", .{ path, @errorName(err) }), if (writable) "Check the folder setting and write permissions." else "Check music_dir and make sure the collection is mounted.");
            return null;
        };
        try r.add(name, .OK, if (parent.missing) try std.fmt.allocPrint(r.a, "{s} (can be created)", .{path}) else path, null);
        return parent.path;
    }

    fn storage(r: *Report, name: Str, space: ?Space) !void {
        if (space) |s| {
            const detail = try std.fmt.allocPrint(r.a, "{d:.2} GiB available", .{@as(f64, @floatFromInt(s.bytes)) / 1073741824});
            if (s.bytes == 0) return r.add(name, .FAIL, detail, "Free disk space before storing recordings.");
            return r.add(name, .OK, detail, null);
        }
        try r.add(name, .WARN, "Available space unknown", "Check available space on this volume.");
    }
};

const Directory = struct { path: Str, missing: bool };
fn accessible(a: A, io: Io, path: Str, writable: bool) !Directory {
    if (path.len == 0 or std.mem.indexOfScalar(u8, path, 0) != null) return error.InvalidPath;
    const cwd = Io.Dir.cwd();
    var dir: Str = path;
    var missing = false;
    while (true) {
        const stat = cwd.statFile(io, dir, .{}) catch |err| {
            if (err != error.FileNotFound or !writable) return err;
            // Do not mistake a dangling symlink for a creatable directory.
            const trimmed = std.mem.trimEnd(u8, dir, if (builtin.os.tag == .windows) "/\\" else "/");
            if (trimmed.len == 0 or std.mem.eql(u8, dir, ".")) return err;
            if (cwd.statFile(io, trimmed, .{ .follow_symlinks = false })) |_| return error.BrokenLink else |e| if (e != error.FileNotFound) return e;
            dir = std.fs.path.dirname(trimmed) orelse ".";
            missing = true;
            continue;
        };
        if (stat.kind != .directory) return error.NotDir;
        if (builtin.os.tag == .windows) {
            // Zig 0.17 Dir.access on Windows only tests existence.
            const name = try std.unicode.wtf8ToWtf16LeAllocZ(a, dir);
            const access: u32 = if (!writable) 1 else if (missing) 4 else 3; // list, add directory, list + add file
            const handle = CreateFileW(name, access, 7, null, 3, 0x02000000, null);
            if (handle == std.os.windows.INVALID_HANDLE_VALUE) return error.AccessDenied;
            std.os.windows.CloseHandle(handle);
        } else try cwd.access(io, dir, .{ .read = !missing, .write = writable, .execute = true });
        return .{ .path = try util.canonicalPath(a, io, dir), .missing = missing };
    }
}

const HANDLE = std.os.windows.HANDLE;
extern "kernel32" fn CreateFileW([*:0]const u16, u32, u32, ?*anyopaque, u32, u32, ?HANDLE) callconv(.winapi) HANDLE;
extern "kernel32" fn GetDiskFreeSpaceExW([*:0]const u16, *u64, ?*u64, ?*u64) callconv(.winapi) i32;
extern "kernel32" fn GetVolumePathNameW([*:0]const u16, [*]u16, u32) callconv(.winapi) i32;

const Space = struct { id: u64, bytes: u64 };
fn available(a: A, dir: Str) !?Space {
    if (builtin.os.tag == .windows) {
        const name = try std.unicode.wtf8ToWtf16LeAllocZ(a, dir);
        var bytes: u64 = undefined;
        var root: [1024]u16 = undefined;
        if (GetDiskFreeSpaceExW(name, &bytes, null, null) == 0 or GetVolumePathNameW(name, &root, root.len) == 0) return null;
        return .{ .bytes = bytes, .id = std.hash.Wyhash.hash(0, std.mem.sliceAsBytes(std.mem.sliceTo(&root, 0))) };
    }
    // musl's statvfs contains a bitfield and translates to an opaque Zig type.
    if (builtin.os.tag == .linux) {
        var s: c.struct_statfs = undefined;
        if (c.statfs(try a.dupeSentinel(u8, dir, 0), &s) != 0) return null;
        return .{
            .id = std.hash.Wyhash.hash(0, std.mem.asBytes(&s.f_fsid)),
            .bytes = s.f_bavail *| @as(u64, @intCast(s.f_bsize)),
        };
    } else if (comptime @hasDecl(c, "statvfs")) {
        var s: c.struct_statvfs = undefined;
        if (c.statvfs(try a.dupeSentinel(u8, dir, 0), &s) == 0)
            return .{ .id = s.f_fsid, .bytes = s.f_bavail *| s.f_frsize };
    }
    return null;
}

// A small known mono PCM16 WAV exercises the actual decoder with no file or external tool.
fn decoder() bool {
    const wav = "RIFF\x24\x02\x00\x00WAVEfmt \x10\x00\x00\x00\x01\x00\x01\x00" ++
        "\x80\x3e\x00\x00\x00\x7d\x00\x00\x02\x00\x10\x00data\x00\x02\x00\x00" ++ "\x00\x40\x00\xc0" ++ @as([508]u8, @splat(0));
    const stream = @import("../audio.zig").Stream.memory(wav, &.{}) catch return false;
    defer stream.deinit();
    var samples: [256]f32 = undefined;
    return c.audio_read(stream.decoder, &samples, samples.len) == samples.len and samples[0] == 0.5 and samples[1] == -0.5;
}

// The classic C reader exits on LMDB errors. Keep that failure inside a
// short-lived copy of the running executable, using the normal profile checks.
pub const probe_arg = "--internal-index-probe";
pub fn probe(a: A, io: Io, home: ?Str, launcher: ?Str) !void {
    var cfg = try config.olafWrapperConfig(a, io, home, launcher, null);
    defer cfg.deinit();
    if (!try indexExists(a, io, &cfg)) return error.ProcessingFailed;
    var db = (session.ReadDb.open(a, &cfg) catch |err| {
        util.print("{s}", .{@errorName(err)});
        return error.ProcessingFailed;
    }) orelse return error.ProcessingFailed;
    db.close();
}

fn indexExists(a: A, io: Io, cfg: *const config.Config) !bool {
    const data = try std.fs.path.join(a, &.{ cfg.db_folder, "data.mdb" });
    defer a.free(data);
    const cwd = Io.Dir.cwd();
    const st = cwd.statFile(io, data, .{}) catch |err| {
        if (err != error.FileNotFound) return err;
        _ = cwd.statFile(io, data, .{ .follow_symlinks = false }) catch |e| {
            if (e == error.FileNotFound) return false;
            return e;
        };
        return error.BrokenLink;
    };
    if (st.kind != .file or st.size == 0) return error.InvalidDatabaseFile;
    return true;
}

fn indexCheck(r: *Report, cfg: *const config.Config) !void {
    if (!try indexExists(r.a, r.io, cfg))
        return r.add("Profile", .SKIP, "No index yet", "Run 'olaf store <audio-file-or-directory>' to create an index.");
    try session.prepareDb(r.a, cfg, false);
    const exe = try std.process.executablePathAlloc(r.io, r.a);
    const result = try std.process.run(r.a, r.io, .{
        .argv = &.{ exe, "doctor", probe_arg },
        .stdout_limit = .limited(4096),
        .stderr_limit = .limited(16384),
        .timeout = .{ .duration = .{ .clock = .awake, .raw = .fromSeconds(10) } },
    });
    if (result.term == .exited and result.term.exited == 0) return r.add("Profile", .OK, "Compatible", null);
    if (std.mem.eql(u8, result.stdout, "ExtractionProfileMismatch"))
        return r.add("Profile", .FAIL, "Incompatible extraction profile", "Restore the original settings or reindex into a new database folder.");
    return error.DatabaseOpenFailed;
}

pub fn execute(allocator: A, args: *types.Args) !void {
    if (args.storeFormat() == .csv) {
        util.print("Usage: olaf doctor [--format human|json]\n", .{});
        return error.Usage;
    }
    var arena = std.heap.ArenaAllocator.init(allocator);
    defer arena.deinit();
    const a = arena.allocator();
    var r = Report{ .a = a, .io = args.io };
    const json = args.storeFormat() == .json;
    try r.add("Sven kernels", .OK, @import("olaf_cli_cmd_config.zig").svenKernels(), null);
    if (decoder()) try r.add("Audio decoder", .OK, "Built-in FFmpeg (WAV)", null) else try r.add("Audio decoder", .FAIL, "WAV decoding failed", "Reinstall Olaf with its built-in audio decoder.");
    var diag: config.Diagnostics = .{};
    var cfg = config.olafWrapperConfig(a, args.io, args.config_source.home, args.config_source.launcher, &diag) catch |err| {
        try r.add("Configuration", .FAIL, try std.fmt.allocPrint(a, "{s} ({s}, {s})", .{ diag.path orelse "Defaults", diag.field orelse "configuration", @errorName(err) }), if (err == error.NoHomeDirectory) "Set HOME or USERPROFILE, or use absolute paths." else "Check the JSON syntax and settings against olaf_config.schema.json.");
        try r.add("Storage", .SKIP, "Configuration unavailable", null);
        return r.finish(json);
    };
    defer cfg.deinit();
    try r.add("Configuration", .OK, cfg.config_path orelse "Built-in defaults", null);
    for (diag.unknown.items) |key| try r.add("Unknown setting", .WARN, key, "Correct or remove this ignored setting.");
    const enabled = !std.mem.eql(u8, cfg.spectral_backend, "gabor") or c.olaf_gabor_available();
    try r.add("Preset", if (enabled) .OK else .FAIL, try std.fmt.allocPrint(a, "{s} · {d} Hz", .{ cfg.preset, cfg.target_sample_rate }), if (enabled) null else "Use a build with Gabor enabled.");
    if (@import("../olaf_cli_sven.zig").selected(&cfg)) {
        const model: ?[]align(16) const u8 = @import("../olaf_cli_sven_model.zig").data() catch null;
        var net: c.Olaf_Sven_Model = undefined;
        if (model) |bytes| {
            if (c.olaf_sven_model_init(&net, bytes.ptr, bytes.len)) try r.add("Sven model", .OK, "Loaded", null) else try r.add("Sven model", .FAIL, "Invalid model", "Reinstall Olaf.");
        } else try r.add("Sven model", .FAIL, "Unavailable", "Check the Olaf installation and launcher.");
    }
    if (cfg.music_dir.len == 0) try r.add("Music directory", .SKIP, "music_dir unset", null) else _ = try r.directory("Music directory", cfg.music_dir, false);
    const db = try r.directory("Database", cfg.db_folder, true);
    const cache = try r.directory("Cache", cfg.cache_folder, true);
    if (db != null and enabled) {
        indexCheck(&r, &cfg) catch |err| try r.add("Profile", .FAIL, @errorName(err), "Check the database files, permissions and selected preset.");
    } else try r.add("Profile", .SKIP, "Database or preset unavailable", null);
    const db_space = if (db) |dir| try available(a, dir) else null;
    const cache_space = if (cache) |dir| try available(a, dir) else null;
    if (db_space != null and cache_space != null and db_space.?.id == cache_space.?.id) {
        try r.storage("Storage", db_space);
    } else {
        if (db != null) try r.storage("Database space", db_space);
        if (cache != null) try r.storage("Cache space", cache_space);
    }
    try r.finish(json);
}

const std = @import("std");
const builtin = @import("builtin");
const Io = std.Io;
const json = std.json;
const olaf_cli_util = @import("olaf_cli_util.zig");

const debug = std.log.scoped(.olaf_cli).debug;

const IntFieldError = error{ IntOutOfRange, NotAnInteger };

/// Convert a JSON value to integer type `T`, rejecting other JSON types and
/// values outside `T`'s range (which `@intCast` would turn into a panic/UB).
fn castInt(comptime T: type, val: std.json.Value) IntFieldError!T {
    return switch (val) {
        .integer => |v| std.math.cast(T, v) orelse error.IntOutOfRange,
        else => error.NotAnInteger,
    };
}

/// Read an integer JSON field, coercing to `T`. Returns `cur` when the key is
/// absent; an invalid value is a config error rather than a silent fallback.
fn getInt(obj: std.json.ObjectMap, key: []const u8, comptime T: type, cur: T) !T {
    const val = obj.get(key) orelse return cur;
    return castInt(T, val) catch |err| {
        switch (err) {
            error.IntOutOfRange => std.log.err("config: '{s}' = {d} is out of range ({d}..{d})", .{ key, val.integer, std.math.minInt(T), std.math.maxInt(T) }),
            error.NotAnInteger => std.log.err("config: '{s}' must be an integer", .{key}),
        }
        return error.InvalidConfigValue;
    };
}

pub const Config = struct {
    // Absolute path of the config file actually loaded, or null when defaults are used.
    config_path: ?[]const u8 = null,

    // Resolved value of $HOME (owned, dup'd), captured once at config load so
    // path expansion ("~/...") works without global env access (removed in 0.16).
    // Null when HOME is unset. Borrowed by expandPath callers; freed in deinit.
    home: ?[]const u8 = null,

    // Path configurations
    music_dir: []const u8 = "",
    relative_output: bool = false,
    db_folder: []const u8 = "~/.olaf/db/",
    cache_folder: []const u8 = "~/.olaf/cache",

    // CLI specific configurations
    /// Reserved: currently has no effect (kept so existing configs stay valid).
    check_incoming_audio: bool = true,
    skip_duplicates: bool = true,
    fragment_duration_in_seconds: u32 = 30,
    fragment_overlap_in_seconds: u32 = 5,
    target_sample_rate: u32 = 16000,
    allowed_audio_file_extensions: []const []const u8 = &.{
        ".3g2",    ".3gp",  ".aac",   ".ac3",  ".aif", ".aifc", ".aiff", ".amr",
        ".ape",    ".asf",  ".au",    ".avi",  ".awb", ".caf",  ".dff",  ".dfpwm",
        ".dsf",    ".dts",  ".dtshd", ".eac3", ".ec3", ".flac", ".flv",  ".loas",
        ".m2a",    ".m2ts", ".m4a",   ".m4b",  ".m4v", ".mka",  ".mkv",  ".mlp",
        ".mov",    ".mp1",  ".mp2",   ".mp3",  ".mp4", ".mpa",  ".mpc",  ".mpeg",
        ".mpg",    ".mts",  ".oga",   ".ogg",  ".ogv", ".opus", ".qoa",  ".ra",
        ".raw",    ".rm",   ".rmvb",  ".shn",  ".snd", ".spx",  ".tak",  ".thd",
        ".truehd", ".ts",   ".tta",   ".vob",  ".voc", ".w64",  ".wav",  ".wave",
        ".weba",   ".webm", ".wma",   ".wmv",  ".wv",  ".xwma",
    },

    // REST API (`olaf rest serve`) and load balancer (`olaf rest serve-lb`)
    // Listen addresses: "host:port", or a port alone for 127.0.0.1.
    rest_listen: []const u8 = "127.0.0.1:8920",
    // `olaf rest serve` keeps its database in db_folder/<host>_<port>/
    // (127-0-0-1_8920/), so instances on one machine do not share one.
    rest_append_db_path_with_addr: bool = true,
    rest_max_body_mb: u32 = 512,
    rest_workers: u32 = 4,
    // The web page at /ui (upload, matches, playback); it plays excerpts of
    // the indexed audio to anyone reaching the port, so it is off by default.
    rest_ui: bool = false,
    rest_lb_listen: []const u8 = "127.0.0.1:9920",
    rest_lb_backends: []const []const u8 = &.{ "http://127.0.0.1:8921", "http://127.0.0.1:8920" },
    rest_lb_store_strategy: []const u8 = "random",

    // `olaf has` / `olaf rest has`: a match needs at least this match_count.
    has_min_match_count: u32 = 20,

    // Resolved together after all explicit fields have been read.
    preset: []const u8 = "olaf",
    spectral_backend: []const u8 = "fft",
    fingerprint_strategy: []const u8 = "triplet",
    matching_strategy: []const u8 = "offset",
    robust_lookup: []const u8 = "broad",
    robust_index_triplets: u32 = 5,
    robust_query_triplets: u32 = 5,
    bands_per_octave: u32 = 24,
    minimum_frequency: u32 = 100,
    maximum_frequency: u32 = 4000,
    reference_frequency: u32 = 440,
    diagnostic_candidates: bool = false,
    min_score: f32 = 0.05,

    // Audio configurations
    audio_block_size: u32 = 1024,
    audio_step_size: u32 = 128,
    bytes_per_audio_sample: u32 = 4,

    // Event point configurations
    max_event_points: u32 = 60,
    event_point_threshold: u32 = 30,
    sqrt_magnitude: bool = false,
    filter_size_frequency: u32 = 103,
    filter_size_time: u32 = 24,
    min_event_point_magnitude: f32 = 0.001,
    max_event_point_usages: u32 = 10,
    min_frequency_bin: u32 = 9,
    max_frequency_bin: u32 = 470,

    // Debug configuration
    verbose: bool = false,

    // Fingerprint configurations
    number_of_eps_per_fp: u32 = 3,
    use_magnitude_info: bool = false,
    min_time_distance: u32 = 2,
    max_time_distance: u32 = 33,
    min_freq_distance: u32 = 1,
    max_freq_distance: u32 = 128,
    max_fingerprints: u32 = 300,

    // Matcher configurations
    max_results: u32 = 50,
    search_range: u32 = 4,
    min_match_count: u32 = 6,
    min_pair_frame_runs: u32 = 1,
    min_match_time_diff: f32 = 0,
    keep_matches_for: f32 = 0,
    print_result_every: f32 = 0,
    max_db_collisions: u32 = 2500,

    /// Owns every string of a loaded config (null for a `Config{}` literal).
    arena: ?std.heap.ArenaAllocator = null,

    pub fn deinit(self: *Config) void {
        if (self.arena) |*a| a.deinit();
        self.arena = null;
    }

    /// Print every setting as "  name: value" (lists one entry per line).
    fn writeSettings(self: *const Config, w: *Io.Writer) !void {
        if (self.config_path) |p| {
            try w.print("Config file: {s}\n", .{p});
        } else {
            try w.print("Config file: <defaults — no config file found>\n", .{});
        }
        try w.writeAll("Current Config:\n");
        inline for (@typeInfo(Config).@"struct".field_names) |field_name| {
            if (comptime isSetting(field_name)) {
                const value = @field(self, field_name);
                switch (@FieldType(Config, field_name)) {
                    []const u8 => try w.print("  {s}: {s}\n", .{ field_name, value }),
                    []const []const u8 => {
                        try w.print("  {s}:\n", .{field_name});
                        for (value) |item| try w.print("    {s}\n", .{item});
                    },
                    f32 => try w.print("  {s}: {d}\n", .{ field_name, value }),
                    else => try w.print("  {s}: {}\n", .{ field_name, value }),
                }
            }
        }
    }

    pub fn debugPrint(self: *const Config) void {
        var buf: [8192]u8 = undefined;
        var w = Io.Writer.fixed(&buf);
        self.writeSettings(&w) catch {};
        debug("{s}", .{w.buffered()});
    }

    pub fn infoPrint(self: *const Config) !void {
        var stdout_buffer: [4096]u8 = undefined;
        var stdout_writer = Io.File.stdout().writerStreaming(olaf_cli_util.defaultIo(), &stdout_buffer);
        try self.writeSettings(&stdout_writer.interface);
        try stdout_writer.interface.flush();
    }
};

/// Config fields that are settings (read from JSON and printed), as opposed
/// to bookkeeping about where the config came from.
fn isSetting(comptime name: []const u8) bool {
    return !std.mem.eql(u8, name, "relative_output") and !std.mem.eql(u8, name, "config_path") and !std.mem.eql(u8, name, "home") and !std.mem.eql(u8, name, "arena");
}

/// The JSON type a setting of type `T` must have, for error messages.
fn expectedJsonType(comptime T: type) []const u8 {
    return switch (T) {
        []const u8 => "string",
        []const []const u8 => "list of strings",
        bool => "boolean",
        f32 => "number",
        else => "integer",
    };
}

/// Whether `v` has the JSON type a setting of type `T` needs (integer range
/// checks are separate, see castInt). A float setting also accepts an
/// integer literal like `4`.
fn hasSettingType(comptime T: type, v: std.json.Value) bool {
    return switch (T) {
        []const u8 => v == .string,
        []const []const u8 => v == .array and for (v.array.items) |item| {
            if (item != .string) break false;
        } else true,
        bool => v == .bool,
        f32 => v == .float or v == .integer,
        else => v == .integer,
    };
}

/// The value of setting `name` from the JSON object (`obj` null: no config
/// file), or its default `cur`. Strings are always copied into `a`, so a
/// loaded config owns all of them. A present value of the wrong JSON type,
/// or an integer out of range, is a config error rather than a silent
/// fallback to the default.
fn loadField(comptime T: type, a: std.mem.Allocator, obj: ?std.json.ObjectMap, comptime name: []const u8, cur: T) !T {
    const val: ?std.json.Value = if (obj) |o| o.get(name) else null;
    if (val) |v| if (!hasSettingType(T, v)) {
        std.log.err("config: '{s}' must be a {s}", .{ name, expectedJsonType(T) });
        return error.InvalidConfigValue;
    };
    switch (T) {
        []const u8 => return a.dupe(u8, if (val) |v| v.string else cur),
        []const []const u8 => {
            const src: []const []const u8 = if (val) |v| blk: {
                const items = try a.alloc([]const u8, v.array.items.len);
                for (v.array.items, items) |item, *dst| dst.* = item.string;
                break :blk items;
            } else cur;
            const list = try a.alloc([]const u8, src.len);
            for (src, list) |item, *dst| dst.* = try a.dupe(u8, item);
            return list;
        },
        bool => return if (val) |v| v.bool else cur,
        f32 => {
            const value: f64 = if (val) |v| switch (v) {
                .float => v.float,
                .integer => @floatFromInt(v.integer),
                else => unreachable,
            } else cur;
            if (!std.math.isFinite(value) or value < 0 or value > std.math.floatMax(f32)) {
                std.log.err("config: '{s}' = {d} must be finite, nonnegative and fit f32", .{ name, value });
                return error.InvalidConfigValue;
            }
            return @floatCast(value);
        },
        else => {
            const v = if (obj) |o| try getInt(o, name, T, cur) else cur;
            if (val != null and !inBounds(name, v)) {
                const b = comptime boundsOf(name);
                std.log.err("config: '{s}' = {d} is out of range ({d}..{d})", .{ name, v, b.min orelse 0, b.max orelse std.math.maxInt(c_int) });
                return error.InvalidConfigValue;
            }
            return v;
        },
    }
}

/// Numeric bounds of settings, enforced when loading and documented as
/// minimum/maximum in targets/cli/olaf_config.schema.json (a test keeps both equal).
/// Every integer setting must in addition fit the C `int` it is copied into.
const setting_bounds = .{
    .{ "robust_index_triplets", 1, 10 },
    .{ "robust_query_triplets", 1, 10 },
    .{ "bands_per_octave", 1, 96 },
    .{ "minimum_frequency", 1, 23999 },
    .{ "maximum_frequency", 2, 23999 },
    .{ "reference_frequency", 1, 23999 },
    .{ "fragment_duration_in_seconds", 1, null },
    .{ "fragment_overlap_in_seconds", 0, null },
    .{ "target_sample_rate", 4000, 48000 },
    .{ "audio_block_size", 1024, 1024 },
    .{ "audio_step_size", 1, 1024 },
    .{ "bytes_per_audio_sample", 4, 4 },
    .{ "max_event_points", 1, null },
    .{ "event_point_threshold", 0, null },
    .{ "filter_size_frequency", 1, null },
    .{ "filter_size_time", 2, null },
    .{ "max_event_point_usages", 1, null },
    .{ "min_frequency_bin", 0, 511 },
    .{ "max_frequency_bin", 9, 511 },
    .{ "number_of_eps_per_fp", 2, 3 },
    .{ "min_time_distance", 1, null },
    .{ "max_time_distance", 1, null },
    .{ "min_freq_distance", 0, null },
    .{ "max_freq_distance", 0, null },
    .{ "max_fingerprints", 1, null },
    .{ "max_results", 1, null },
    .{ "search_range", 0, null },
    .{ "min_match_count", 1, null },
    .{ "min_pair_frame_runs", 1, 5 },
    .{ "max_db_collisions", 1, null },
    .{ "has_min_match_count", 1, null },
    .{ "rest_max_body_mb", 1, 4096 },
    .{ "rest_workers", 1, null },
};

const Bounds = struct { min: ?i64, max: ?i64 };

fn boundsOf(comptime name: []const u8) Bounds {
    @setEvalBranchQuota(10000);
    inline for (setting_bounds) |b| {
        if (comptime std.mem.eql(u8, b[0], name)) return .{ .min = b[1], .max = b[2] };
    }
    return .{ .min = null, .max = null };
}

/// Whether integer `v` is allowed for setting `name` (pure, for tests).
fn inBounds(comptime name: []const u8, v: i64) bool {
    const b = comptime boundsOf(name);
    if (v > std.math.maxInt(c_int)) return false;
    if (b.min) |min| if (v < min) return false;
    if (b.max) |max| if (v > max) return false;
    return true;
}

fn isSettingName(name: []const u8) bool {
    inline for (@typeInfo(Config).@"struct".field_names) |field_name| {
        if (comptime isSetting(field_name)) {
            if (std.mem.eql(u8, name, field_name)) return true;
        }
    }
    return false;
}

const Preset = struct { name: []const u8, backend: []const u8, fingerprint: []const u8, matcher: []const u8 };
const presets = [_]Preset{
    .{ .name = "olaf", .backend = "fft", .fingerprint = "triplet", .matcher = "offset" },
    .{ .name = "olaf-lite", .backend = "fft", .fingerprint = "pair", .matcher = "offset" },
    .{ .name = "gabor-pair", .backend = "gabor", .fingerprint = "pair", .matcher = "offset" },
    .{ .name = "gabor-triplet", .backend = "gabor", .fingerprint = "triplet", .matcher = "offset" },
    .{ .name = "robust", .backend = "gabor", .fingerprint = "invariant_triplet", .matcher = "affine" },
    .{ .name = "sven", .backend = "network", .fingerprint = "vector", .matcher = "sequence" },
};

fn invalidSelection(message: []const u8) error{InvalidConfigValue} {
    if (!builtin.is_test) std.log.err("config: {s}", .{message});
    return error.InvalidConfigValue;
}

fn resolvePreset(c: *Config, explicit: json.ObjectMap) !void {
    const eq = std.mem.eql;
    if (!explicit.contains("fragment_overlap_in_seconds") and c.fragment_duration_in_seconds <= 5) c.fragment_overlap_in_seconds = 0;
    const base = for (presets) |candidate| {
        if (eq(u8, c.preset, candidate.name)) break candidate;
    } else return invalidSelection("unknown preset, expected olaf, olaf-lite, gabor-pair, gabor-triplet, robust or sven");
    if (!explicit.contains("spectral_backend")) c.spectral_backend = base.backend;
    if (!explicit.contains("matching_strategy")) c.matching_strategy = base.matcher;
    if (!explicit.contains("fingerprint_strategy")) {
        c.fingerprint_strategy = base.fingerprint;
        if (explicit.contains("number_of_eps_per_fp") and !explicit.contains("preset"))
            c.fingerprint_strategy = if (c.number_of_eps_per_fp == 2) "pair" else "triplet";
    }
    const count: u32 = if (eq(u8, c.fingerprint_strategy, "pair")) 2 else 3;
    if (explicit.contains("number_of_eps_per_fp") and c.number_of_eps_per_fp != count)
        return invalidSelection("number_of_eps_per_fp conflicts with the selected fingerprint strategy");
    c.number_of_eps_per_fp = count;
    for (presets) |candidate| {
        if (eq(u8, c.spectral_backend, candidate.backend) and eq(u8, c.fingerprint_strategy, candidate.fingerprint) and eq(u8, c.matching_strategy, candidate.matcher)) {
            c.preset = candidate.name;
            if (eq(u8, candidate.name, "sven")) {
                // The network listens to 8 kHz audio. One accepted match is enough evidence.
                if (!explicit.contains("target_sample_rate")) c.target_sample_rate = 8000;
                if (!explicit.contains("min_score")) c.min_score = 0.13;
                if (!explicit.contains("has_min_match_count")) c.has_min_match_count = 1;
            }
            if (!explicit.contains("search_range") and !eq(u8, candidate.name, "olaf")) c.search_range = 5;
            if (eq(u8, c.spectral_backend, "gabor")) {
                const robust = eq(u8, candidate.name, "robust");
                if (robust) {
                    if (!explicit.contains("robust_lookup")) c.robust_lookup = "adaptive";
                    if (!explicit.contains("bands_per_octave")) c.bands_per_octave = 36;
                    if (!explicit.contains("filter_size_time")) c.filter_size_time = 32;
                    if (!explicit.contains("robust_index_triplets")) c.robust_index_triplets = 2;
                } else if (!explicit.contains("min_match_count")) c.min_match_count = 32;
                if (!explicit.contains("min_event_point_magnitude")) c.min_event_point_magnitude = if (robust) 0.00001 else 0.0001;
                if (!explicit.contains("filter_size_frequency")) c.filter_size_frequency = if (robust) 13 else 9;
                if (!explicit.contains("min_frequency_bin")) c.min_frequency_bin = 0;
            }
            return;
        }
    }
    return invalidSelection("unsupported spectral_backend, fingerprint_strategy or matching_strategy combination. Affine matching requires Gabor invariant triplets");
}

/// Reads a JSON config file from the given `path`; a missing file means all
/// defaults. Every setting absent from the file keeps its default. db_folder
/// and cache_folder have "~/" expanded, and db_folder always ends in '/'
/// (the C core and "{db_folder}data.mdb" lookups need it). Returns an error
/// if the JSON is invalid or the file cannot be read.
pub fn readJsonConfigOrDefault(allocator: std.mem.Allocator, io: Io, home: ?[]const u8, path: []const u8) !Config {
    return loadConfig(allocator, io, home, path, null);
}

/// Optional context for doctor, retained even when configuration loading fails.
pub const Diagnostics = struct {
    path: ?[]const u8 = null,
    field: ?[]const u8 = null,
    unknown: std.ArrayList([]const u8) = .empty,
};

fn loadConfig(allocator: std.mem.Allocator, io: Io, home: ?[]const u8, path: []const u8, diagnostics: ?*Diagnostics) !Config {
    var arena = std.heap.ArenaAllocator.init(allocator);
    errdefer arena.deinit();
    const a = arena.allocator();

    var config = Config{};
    config.home = if (home) |h| try a.dupe(u8, h) else null;

    var parsed: ?std.json.Parsed(std.json.Value) = null;
    defer if (parsed) |p| p.deinit();

    if (Io.Dir.cwd().openFile(io, path, .{})) |file| {
        defer file.close(io);

        // Record the absolute path of the file actually loaded to show it later.
        var abs_buf: [std.fs.max_path_bytes]u8 = undefined;
        const abs_len = Io.Dir.cwd().realPathFile(io, path, &abs_buf) catch null;
        config.config_path = try a.dupe(u8, if (abs_len) |n| abs_buf[0..n] else path);

        var read_buf: [16 * 1024]u8 = undefined;
        var file_reader = file.reader(io, &read_buf);
        const contents = try file_reader.interface.allocRemaining(a, .limited(1024 * 1024));
        parsed = try json.parseFromSlice(json.Value, allocator, contents, .{});
        if (parsed.?.value != .object) return error.InvalidJson;
    } else |err| switch (err) {
        error.FileNotFound => {
            if (diagnostics) |d| d.path = null;
            debug("No config file found at \"{s}\" — using defaults.", .{path});
        },
        else => return err,
    }

    const obj: ?std.json.ObjectMap = if (parsed) |p| p.value.object else null;
    inline for (@typeInfo(Config).@"struct".field_names) |field_name| {
        if (comptime isSetting(field_name)) {
            errdefer if (diagnostics) |d| {
                d.field = field_name;
            };
            @field(config, field_name) = try loadField(@FieldType(Config, field_name), a, obj, field_name, @field(config, field_name));
        }
    }
    // A misspelled setting would otherwise be ignored silently. Keys starting
    // with '$' (e.g. "$schema" for editor support) are not settings.
    if (obj) |o| {
        var it = o.iterator();
        while (it.next()) |entry| {
            const key = entry.key_ptr.*;
            if (!std.mem.startsWith(u8, key, "$") and !isSettingName(key)) {
                if (diagnostics) |d| {
                    try d.unknown.append(allocator, try allocator.dupe(u8, key));
                    continue;
                }
                std.log.warn("config: unknown setting '{s}' in {s} is ignored", .{ key, path });
            }
        }
    }
    if (obj) |o| resolvePreset(&config, o) catch |err| {
        if (diagnostics) |d| d.field = "preset and strategy selection";
        return err;
    };
    validate(&config) catch |err| {
        if (diagnostics) |d| if (validationIssue(&config)) |issue| {
            d.field = issue.field;
        };
        return err;
    };
    if (config.music_dir.len != 0) config.music_dir = try olaf_cli_util.canonicalPath(a, io, try olaf_cli_util.expandPath(a, home, config.music_dir));
    config.db_folder = try olaf_cli_util.ensureTrailingSlash(a, try olaf_cli_util.expandPath(a, config.home, config.db_folder));
    config.cache_folder = try olaf_cli_util.expandPath(a, config.home, config.cache_folder);

    config.arena = arena;
    return config;
}

/// Attempts to load config from ~/.olaf/olaf_config.json, then from olaf_config.json in the executable's directory.
/// `home` is the resolved $HOME value (or null), captured by the caller from
/// the process environment (no longer globally accessible in 0.16).
/// When neither file exists the built-in defaults are used; an unreadable or
/// invalid config file is an error.
pub fn olafWrapperConfig(allocator: std.mem.Allocator, io: Io, home: ?[]const u8, launcher: ?[]const u8, diagnostics: ?*Diagnostics) !Config {
    // 1. Try ~/.olaf/olaf_config.json
    var home_buf: [std.fs.max_path_bytes]u8 = undefined;

    if (home) |h| {
        const config_home_dir = try std.fmt.bufPrint(&home_buf, "{s}/.olaf/olaf_config.json", .{h});

        if (diagnostics) |d| d.path = try allocator.dupe(u8, config_home_dir);
        if (Io.Dir.cwd().openFile(io, config_home_dir, .{})) |file| {
            file.close(io);

            debug("Config: found config at: {s}", .{config_home_dir});
            return loadConfig(allocator, io, home, config_home_dir, diagnostics);
        } else |err| switch (err) {
            error.FileNotFound => {
                debug("Config: No config in home dir: {s}", .{config_home_dir});
            },
            else => return err, // Propagate other errors
        }
    }

    // 2. Try olaf_config.json in the executable's directory
    var exe_path_buf: [std.fs.max_path_bytes]u8 = undefined;
    const exe_path_len = try std.process.executablePath(io, &exe_path_buf);
    const exe_path = launcher orelse exe_path_buf[0..exe_path_len];
    const exe_dir = std.fs.path.dirname(exe_path) orelse ".";
    var config_path2_buf: [std.fs.max_path_bytes]u8 = undefined;
    const config_exe_dir = try std.fmt.bufPrint(&config_path2_buf, "{s}/olaf_config.json", .{exe_dir});
    debug("Try reading config at: {s}", .{config_exe_dir});
    if (diagnostics) |d| d.path = try allocator.dupe(u8, config_exe_dir);
    return loadConfig(allocator, io, home, config_exe_dir, diagnostics);
}

test "castInt / getInt: range and type checks" {
    const parsed = try json.parseFromSlice(json.Value, std.testing.allocator,
        \\{"neg":-1,"big":4294967296,"float":2.5,"str":"50","ok":7}
    , .{});
    defer parsed.deinit();
    const obj = parsed.value.object;

    try std.testing.expectEqual(@as(u32, 7), try getInt(obj, "ok", u32, 5));
    try std.testing.expectEqual(@as(u32, 5), try getInt(obj, "missing", u32, 5));
    // castInt carries the same checks as getInt without logging (the test
    // runner fails any test that emits log.err).
    try std.testing.expectError(error.IntOutOfRange, castInt(u32, obj.get("neg").?));
    try std.testing.expectError(error.IntOutOfRange, castInt(u32, obj.get("big").?));
    try std.testing.expectError(error.NotAnInteger, castInt(u32, obj.get("float").?));
    try std.testing.expectError(error.NotAnInteger, castInt(u32, obj.get("str").?));
}

fn alternateString(comptime field: []const u8) []const u8 {
    if (std.mem.eql(u8, field, "preset")) return "olaf-lite";
    if (std.mem.eql(u8, field, "spectral_backend")) return "fft";
    if (std.mem.eql(u8, field, "fingerprint_strategy")) return "pair";
    if (std.mem.eql(u8, field, "matching_strategy")) return "offset";
    if (std.mem.eql(u8, field, "robust_lookup")) return "broad";
    return "/x/" ++ field;
}

test "readJsonConfigOrDefault loads every setting" {
    const allocator = std.testing.allocator;
    const io = std.testing.io;
    const defaults = Config{};

    // A JSON object giving every setting a non-default value.
    var json_out: Io.Writer.Allocating = .init(allocator);
    defer json_out.deinit();
    const w = &json_out.writer;
    try w.writeAll("{");
    var first = true;
    inline for (@typeInfo(Config).@"struct".field_names) |field_name| {
        if (comptime isSetting(field_name)) {
            if (!first) try w.writeAll(",");
            first = false;
            try w.print("\"{s}\":", .{field_name});
            const d = @field(defaults, field_name);
            switch (@FieldType(Config, field_name)) {
                []const u8 => try w.print("\"{s}\"", .{alternateString(field_name)}),
                []const []const u8 => try w.writeAll("[\".x1\",\".x2\"]"),
                bool => try w.print("{}", .{!d}),
                f32 => try w.print("{d}", .{d + 0.5}),
                else => try w.print("{d}", .{alternateInt(field_name, d)}),
            }
        }
    }
    try w.writeAll("}");

    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const dir = try tmp.dir.realPathFileAlloc(io, ".", allocator);
    defer allocator.free(dir);
    const path = try std.fmt.allocPrint(allocator, "{s}/olaf_config.json", .{dir});
    defer allocator.free(path);
    {
        const f = try Io.Dir.cwd().createFile(io, path, .{});
        defer f.close(io);
        try f.writeStreamingAll(io, json_out.written());
    }

    var config = try readJsonConfigOrDefault(allocator, io, null, path);
    defer config.deinit();

    inline for (@typeInfo(Config).@"struct".field_names) |field_name| {
        if (comptime isSetting(field_name)) {
            const got = @field(config, field_name);
            const d = @field(defaults, field_name);
            switch (@FieldType(Config, field_name)) {
                []const u8 => {
                    // db_folder is normalized to end in '/'.
                    const want = if (comptime std.mem.eql(u8, field_name, "db_folder")) "/x/db_folder/" else alternateString(field_name);
                    try std.testing.expectEqualStrings(want, got);
                },
                []const []const u8 => {
                    try std.testing.expectEqual(@as(usize, 2), got.len);
                    try std.testing.expectEqualStrings(".x2", got[1]);
                },
                bool => try std.testing.expectEqual(!d, got),
                f32 => try std.testing.expectEqual(d + 0.5, got),
                else => try std.testing.expectEqual(alternateInt(field_name, d), got),
            }
        }
    }
}

test "hasSettingType: every setting type rejects the wrong JSON type" {
    const parsed = try json.parseFromSlice(json.Value, std.testing.allocator,
        \\{"str":"x","num":4,"flt":0.5,"bool":true,"list":[".a"],"mixed":[".a",3]}
    , .{});
    defer parsed.deinit();
    const o = parsed.value.object;

    try std.testing.expect(hasSettingType([]const u8, o.get("str").?));
    try std.testing.expect(!hasSettingType([]const u8, o.get("bool").?));
    try std.testing.expect(hasSettingType(bool, o.get("bool").?));
    try std.testing.expect(!hasSettingType(bool, o.get("str").?));
    try std.testing.expect(hasSettingType(f32, o.get("flt").?));
    try std.testing.expect(hasSettingType(f32, o.get("num").?));
    try std.testing.expect(!hasSettingType(f32, o.get("str").?));
    try std.testing.expect(hasSettingType([]const []const u8, o.get("list").?));
    try std.testing.expect(!hasSettingType([]const []const u8, o.get("mixed").?));
    try std.testing.expect(!hasSettingType([]const []const u8, o.get("num").?));
    try std.testing.expect(!hasSettingType(u32, o.get("flt").?));
    try std.testing.expect(isSettingName("max_results"));
    try std.testing.expect(!isSettingName("max_result"));
    try std.testing.expect(!isSettingName("arena"));
}

test "inBounds: schema bounds and the C int limit" {
    try std.testing.expect(inBounds("target_sample_rate", 16000));
    try std.testing.expect(!inBounds("target_sample_rate", 2000));
    try std.testing.expect(!inBounds("target_sample_rate", 96000));
    try std.testing.expect(!inBounds("fragment_duration_in_seconds", 0));
    try std.testing.expect(inBounds("max_results", 50));
    try std.testing.expect(!inBounds("max_results", 3000000000));
}

test "example matches default verbosity and audio extensions" {
    try std.testing.expect(!(Config{}).verbose);
    const allocator = std.testing.allocator;
    const text = try Io.Dir.cwd().readFileAlloc(std.testing.io, "targets/cli/olaf_config.example.json", allocator, .limited(1 << 20));
    defer allocator.free(text);
    const parsed = try json.parseFromSlice(json.Value, allocator, text, .{});
    defer parsed.deinit();
    try std.testing.expect(!parsed.value.object.get("verbose").?.bool);
    const extensions = parsed.value.object.get("allowed_audio_file_extensions").?.array.items;
    const defaults = (Config{}).allowed_audio_file_extensions;
    try std.testing.expectEqual(defaults.len, extensions.len);
    for (defaults, extensions) |expected, actual| try std.testing.expectEqualStrings(expected, actual.string);
}

test "default audio filter accepts additional formats case-insensitively" {
    const extensions = (Config{}).allowed_audio_file_extensions;
    for ([_][]const u8{ "song.AIFF", "song.aac", "song.Opus", "song.ac3", "song.dts", "song.amr", "song.mka", "song.mkv", "song.webm", "song.thd" }) |path| {
        try std.testing.expect(olaf_cli_util.isAudioFile(path, extensions));
    }
    try std.testing.expect(!olaf_cli_util.isAudioFile("song.mp3.txt", extensions));
}

// Keeps targets/cli/olaf_config.schema.json in step with the Config struct: every
// setting documented with its type, default and bounds, and nothing else.
test "olaf_config.schema.json matches the Config struct" {
    const allocator = std.testing.allocator;
    const text = Io.Dir.cwd().readFileAlloc(std.testing.io, "targets/cli/olaf_config.schema.json", allocator, .limited(1 << 20)) catch return error.SkipZigTest;
    defer allocator.free(text);
    const parsed = try json.parseFromSlice(json.Value, allocator, text, .{});
    defer parsed.deinit();
    const props = parsed.value.object.get("properties").?.object;

    const defaults = Config{};
    var settings: usize = 0;
    inline for (@typeInfo(Config).@"struct".field_names) |field_name| {
        if (comptime isSetting(field_name)) {
            settings += 1;
            const prop = (props.get(field_name) orelse {
                std.debug.print("schema is missing setting '{s}'\n", .{field_name});
                return error.SchemaMismatch;
            }).object;
            const want_type = switch (@FieldType(Config, field_name)) {
                []const u8 => "string",
                []const []const u8 => "array",
                bool => "boolean",
                f32 => "number",
                else => "integer",
            };
            try std.testing.expectEqualStrings(want_type, prop.get("type").?.string);

            const d = @field(defaults, field_name);
            {
                const sd = prop.get("default") orelse {
                    std.debug.print("schema has no default for '{s}'\n", .{field_name});
                    return error.SchemaMismatch;
                };
                switch (@FieldType(Config, field_name)) {
                    []const u8 => try std.testing.expectEqualStrings(d, sd.string),
                    []const []const u8 => {
                        try std.testing.expectEqual(d.len, sd.array.items.len);
                        for (d, sd.array.items) |x, y| try std.testing.expectEqualStrings(x, y.string);
                    },
                    bool => try std.testing.expectEqual(d, sd.bool),
                    f32 => try std.testing.expectEqual(d, @as(f32, switch (sd) {
                        .float => @floatCast(sd.float),
                        .integer => @floatFromInt(sd.integer),
                        else => return error.SchemaMismatch,
                    })),
                    else => try std.testing.expectEqual(@as(i64, d), sd.integer),
                }
            }

            if (@FieldType(Config, field_name) == u32) {
                const b = comptime boundsOf(field_name);
                const smin: ?i64 = if (prop.get("minimum")) |m| m.integer else null;
                const smax: ?i64 = if (prop.get("maximum")) |m| m.integer else null;
                std.testing.expectEqual(b.min, smin) catch |e| {
                    std.debug.print("minimum of '{s}' differs between code and schema\n", .{field_name});
                    return e;
                };
                try std.testing.expectEqual(b.max, smax);
            }
        }
    }
    try std.testing.expectEqual(settings, props.count());
}

fn alternateInt(comptime name: []const u8, default: u32) u32 {
    if (comptime std.mem.eql(u8, name, "audio_block_size") or std.mem.eql(u8, name, "bytes_per_audio_sample")) return default;
    if (comptime std.mem.eql(u8, name, "number_of_eps_per_fp")) return 2;
    return default + 1;
}

pub const ValidationIssue = struct { field: []const u8, requirement: []const u8 };

/// Pure checks also cover Config literals, before any C narrowing casts.
pub fn validationIssue(config: *const Config) ?ValidationIssue {
    inline for (@typeInfo(Config).@"struct".field_names) |field_name| {
        if (comptime isSetting(field_name)) {
            const value = @field(config, field_name);
            if (@FieldType(Config, field_name) == u32) {
                if (!inBounds(field_name, value)) return .{ .field = field_name, .requirement = "must satisfy its documented bounds and fit C int" };
            } else if (@FieldType(Config, field_name) == f32) {
                if (!std.math.isFinite(value) or value < 0) return .{ .field = field_name, .requirement = "must be finite and nonnegative" };
            }
        }
    }
    if (config.fragment_overlap_in_seconds >= config.fragment_duration_in_seconds) return .{ .field = "fragment_overlap_in_seconds", .requirement = "must be smaller than fragment_duration_in_seconds" };
    if (config.max_frequency_bin < config.min_frequency_bin)
        return .{ .field = "max_frequency_bin", .requirement = "must be at least min_frequency_bin" };
    if (!std.mem.eql(u8, config.robust_lookup, "broad")) {
        if (!std.mem.eql(u8, config.robust_lookup, "anchor_window") and
            !std.mem.eql(u8, config.robust_lookup, "exact_geometry") and
            !std.mem.eql(u8, config.robust_lookup, "ratio_window") and
            !std.mem.eql(u8, config.robust_lookup, "adaptive") and
            !std.mem.eql(u8, config.robust_lookup, "bounded"))
            return .{ .field = "robust_lookup", .requirement = "must be broad, anchor_window, exact_geometry, ratio_window, adaptive or bounded" };
        if (!std.mem.eql(u8, config.preset, "robust"))
            return .{ .field = "robust_lookup", .requirement = "only broad is supported outside the robust preset" };
    }
    if (std.mem.eql(u8, config.preset, "sven") and config.target_sample_rate != 8000)
        return .{ .field = "target_sample_rate", .requirement = "must be 8000 for the sven preset" };
    if (config.min_score > 1) return .{ .field = "min_score", .requirement = "must be at most one" };
    if (std.mem.eql(u8, config.spectral_backend, "gabor")) {
        if (config.minimum_frequency >= config.maximum_frequency) return .{ .field = "minimum_frequency", .requirement = "must be below maximum_frequency" };
        if (config.maximum_frequency * 2 >= config.target_sample_rate) return .{ .field = "maximum_frequency", .requirement = "must be below Nyquist" };
        if (config.filter_size_frequency % 2 == 0) return .{ .field = "filter_size_frequency", .requirement = "must be odd for a logarithmic spectrum" };
        const width = @as(f64, @floatFromInt(config.bands_per_octave)) * @log2(@as(f64, @floatFromInt(config.maximum_frequency)) / @as(f64, @floatFromInt(config.minimum_frequency)));
        if (width >= 512) return .{ .field = "bands_per_octave", .requirement = "selected band range must fit the nine-bit frequency field" };
        if (width + 1 < @as(f64, @floatFromInt(config.filter_size_frequency))) return .{ .field = "filter_size_frequency", .requirement = "must fit the Gabor frequency range" };
    }
    if (config.event_point_threshold >= config.max_event_points) return .{ .field = "event_point_threshold", .requirement = "must be below max_event_points" };
    if (config.min_time_distance > config.max_time_distance) return .{ .field = "min_time_distance", .requirement = "must not exceed max_time_distance" };
    if (config.min_freq_distance > config.max_freq_distance) return .{ .field = "min_freq_distance", .requirement = "must not exceed max_freq_distance" };
    if (@as(u64, config.max_event_point_usages) + config.max_fingerprints > std.math.maxInt(c_int)) return .{ .field = "max_event_point_usages", .requirement = "plus max_fingerprints must fit C int" };
    // Sizes mirror the portable C eventpoint/fingerprint structs (4/9 scalars).
    inline for (.{ .{ "max_event_points", 4 * @sizeOf(c_int) }, .{ "max_fingerprints", 9 * @sizeOf(c_int) }, .{ "max_results", @sizeOf(?*anyopaque) }, .{ "max_db_collisions", @sizeOf(u64) }, .{ "filter_size_time", @max(@sizeOf(?*anyopaque), @sizeOf(f32)) } }) |pair| {
        if (@as(u64, @field(config, pair[0])) > std.math.maxInt(usize) / pair[1]) return .{ .field = pair[0], .requirement = "allocation size must fit size_t" };
    }
    inline for (.{ "keep_matches_for", "print_result_every" }) |name| {
        const blocks = @as(f64, @field(config, name)) * @as(f64, @floatFromInt(config.target_sample_rate)) / @as(f64, @floatFromInt(config.audio_step_size));
        if (blocks > std.math.maxInt(c_int)) return .{ .field = name, .requirement = "duration in audio blocks must fit C int" };
    }
    return null;
}

pub fn validate(config: *const Config) !void {
    if (validationIssue(config)) |issue| {
        inline for (@typeInfo(Config).@"struct".field_names) |field_name| {
            if (comptime @FieldType(Config, field_name) == u32 or @FieldType(Config, field_name) == f32) {
                if (std.mem.eql(u8, issue.field, field_name) and !builtin.is_test)
                    std.log.err("config: '{s}' = {d}: {s}", .{ issue.field, @field(config, field_name), issue.requirement });
            }
        }
        return error.InvalidConfigValue;
    }
}

test "config validation rejects unsafe literals before C casts" {
    try validate(&Config{});
    inline for (.{ .{ "audio_block_size", 2048 }, .{ "audio_step_size", 0 }, .{ "bytes_per_audio_sample", 8 }, .{ "max_results", 0 }, .{ "number_of_eps_per_fp", 4 }, .{ "filter_size_time", 1 }, .{ "event_point_threshold", 60 }, .{ "min_frequency_bin", 512 }, .{ "max_frequency_bin", 512 }, .{ "min_frequency_bin", 471 }, .{ "min_time_distance", 34 }, .{ "min_freq_distance", 129 }, .{ "max_fingerprints", std.math.maxInt(u32) } }) |pair| {
        var config = Config{};
        @field(config, pair[0]) = pair[1];
        try std.testing.expectError(error.InvalidConfigValue, validate(&config));
    }
    inline for (.{ "min_event_point_magnitude", "min_match_time_diff", "keep_matches_for", "print_result_every" }) |name| {
        for ([_]f32{ -1, std.math.nan(f32), std.math.inf(f32) }) |value| {
            var config = Config{};
            @field(config, name) = value;
            try std.testing.expectError(error.InvalidConfigValue, validate(&config));
        }
    }
    var config = Config{};
    config.keep_matches_for = std.math.floatMax(f32);
    try std.testing.expectError(error.InvalidConfigValue, validate(&config));
    for ([_]u32{ 2, 3, 4, 13, 24 }) |size| {
        config = .{ .filter_size_time = size };
        try validate(&config);
    }
}

test "preset selection honors explicit dimensions, legacy counts and Gabor defaults" {
    const allocator = std.testing.allocator;
    const io = std.testing.io;
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const dir = try tmp.dir.realPathFileAlloc(io, ".", allocator);
    defer allocator.free(dir);
    const path = try std.fmt.allocPrint(allocator, "{s}/olaf_config.json", .{dir});
    defer allocator.free(path);
    const cases = [_]struct { text: []const u8, want: ?[]const u8 }{
        .{ .text = "{}", .want = "olaf" },
        .{ .text = "{\"preset\":\"robust\",\"robust_lookup\":\"broad\"}", .want = "robust" },
        .{ .text = "{\"preset\":\"robust\",\"robust_lookup\":\"adaptive\"}", .want = "robust" },
        .{ .text = "{\"preset\":\"robust\",\"robust_lookup\":\"ratio_window\"}", .want = "robust" },
        .{ .text = "{\"preset\":\"robust\",\"robust_lookup\":\"exact_geometry\"}", .want = "robust" },
        .{ .text = "{\"preset\":\"robust\",\"robust_lookup\":\"anchor_window\"}", .want = "robust" },
        .{ .text = "{\"robust_lookup\":\"anchor_window\"}", .want = null },
        .{ .text = "{\"preset\":\"robust\",\"robust_lookup\":\"other\"}", .want = null },
        .{ .text = "{\"preset\":\"robust\",\"min_event_point_magnitude\":0.009}", .want = "robust" },
        .{ .text = "{\"number_of_eps_per_fp\":2}", .want = "olaf-lite" },
        .{ .text = "{\"preset\":\"robust\"}", .want = "robust" },
        .{ .text = "{\"spectral_backend\":\"gabor\"}", .want = "gabor-triplet" },
        .{ .text = "{\"preset\":\"gabor-triplet\",\"fingerprint_strategy\":\"pair\"}", .want = "gabor-pair" },
        .{ .text = "{\"preset\":\"robust\",\"number_of_eps_per_fp\":2}", .want = null },
        .{ .text = "{\"matching_strategy\":\"affine\"}", .want = null },
        .{ .text = "{\"preset\":\"robust\",\"maximum_frequency\":8000}", .want = null },
        .{ .text = "{\"preset\":\"gabor-pair\",\"filter_size_frequency\":8}", .want = null },
    };
    for (cases) |case| {
        {
            const f = try Io.Dir.cwd().createFile(io, path, .{});
            defer f.close(io);
            try f.writeStreamingAll(io, case.text);
        }
        if (case.want) |want| {
            var c = try readJsonConfigOrDefault(allocator, io, dir, path);
            defer c.deinit();
            try std.testing.expectEqualStrings(want, c.preset);
            try std.testing.expectEqual(@as(u32, if (std.mem.eql(u8, want, "olaf")) 4 else 5), c.search_range);
            if (std.mem.indexOf(u8, case.text, "robust_lookup") == null) {
                try std.testing.expectEqualStrings(if (std.mem.eql(u8, want, "robust")) "adaptive" else "broad", c.robust_lookup);
            } else {
                try std.testing.expect(std.mem.indexOf(u8, case.text, c.robust_lookup) != null);
            }
            if (std.mem.eql(u8, c.spectral_backend, "gabor")) {
                const robust = std.mem.eql(u8, want, "robust");
                try std.testing.expectEqual(@as(u32, if (robust) 13 else 9), c.filter_size_frequency);
                try std.testing.expectEqual(@as(u32, if (robust) 36 else 24), c.bands_per_octave);
                try std.testing.expectEqual(@as(u32, if (robust) 32 else 24), c.filter_size_time);
                if (robust) {
                    try std.testing.expectEqual(@as(u32, 2), c.robust_index_triplets);
                    try std.testing.expectEqual(@as(u32, 5), c.robust_query_triplets);
                }
                const threshold: f32 = if (std.mem.indexOf(u8, case.text, "min_event_point_magnitude") != null) 0.009 else if (std.mem.eql(u8, want, "robust")) 0.00001 else 0.0001;
                try std.testing.expectEqual(threshold, c.min_event_point_magnitude);
            }
        } else try std.testing.expectError(error.InvalidConfigValue, readJsonConfigOrDefault(allocator, io, dir, path));
    }
}

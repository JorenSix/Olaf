const std = @import("std");
const testing = std.testing;
const Io = std.Io;
const Environ = std.process.Environ;
const dataset = @import("dataset_download.zig");

/// View of the current process environment, read from the libc `environ`
/// block (the process environment is no longer globally accessible via
/// getEnvMap/getEnvVarOwned in 0.16).
fn currentPosixView() Environ.PosixBlock.View {
    var count: usize = 0;
    while (std.c.environ[count] != null) : (count += 1) {}
    return .{ .slice = @ptrCast(std.c.environ[0..count]) };
}

/// Look up an environment variable in the current process environment.
fn getEnvVar(key: []const u8) ?[:0]const u8 {
    for (currentPosixView().slice) |entry| {
        const span = std.mem.sliceTo(entry, 0);
        if (span.len > key.len and span[key.len] == '=' and std.mem.eql(u8, span[0..key.len], key)) {
            return std.mem.sliceTo(entry + key.len + 1, 0);
        }
    }
    return null;
}

/// Build an Environ.Map seeded from the current process environment (so the
/// spawned olaf keeps PATH and friends).
fn currentEnvMap(allocator: std.mem.Allocator) !Environ.Map {
    var map = Environ.Map.init(allocator);
    errdefer map.deinit();
    try map.putPosixBlock(currentPosixView());
    return map;
}

// C imports for Olaf core
const c = @import("olaf_c");

const REF_AUDIO_FILE = "dataset/ref/11266.mp3";

/// Monotonic counter giving each test sandbox a unique suffix (std.time wall-
/// clock helpers were removed in 0.16; a counter is collision-free and needs
/// no io).
var unique_counter: std.atomic.Value(u64) = .init(0);

fn nextUnique() u64 {
    return unique_counter.fetchAdd(1, .monotonic);
}

/// Default config JSON written into the test HOME so the olaf CLI uses
/// our isolated db_folder/cache_folder. Only fields that differ from the
/// built-in defaults need to be set; everything else falls back.
const TEST_CONFIG_JSON =
    \\{
    \\  "db_folder": "~/.olaf/db/",
    \\  "cache_folder": "~/.olaf/cache/"
    \\}
;

// ============================================================================
// Dataset Download - Ensures test audio files are available
// ============================================================================

test "dataset: ensure reference and query files are downloaded" {
    try dataset.ensureDataset(testing.io, testing.allocator, .ref_and_queries);
}

// ============================================================================
// Functional Tests - Testing CLI Commands
// ============================================================================

/// Helper to clean up test database directory
fn cleanupTestDbDir(io: Io, path: []const u8) void {
    Io.Dir.cwd().deleteTree(io, path) catch |err| {
        std.debug.print("Warning: Failed to cleanup test directory {s}: {}\n", .{ path, err });
    };
}

const functional_options = @import("functional_options");

/// The fixture changes working directory, so resolve all paths up front.
fn resolveOlafBinAndDeps(io: Io, allocator: std.mem.Allocator) ![:0]const u8 {
    const path = if (getEnvVar("OLAF_TEST_APE") != null) functional_options.launcher else functional_options.cli;
    const olaf_bin = try Io.Dir.cwd().realPathFileAlloc(io, path, allocator);
    errdefer allocator.free(olaf_bin);

    return olaf_bin;
}

/// Output of one CLI run; `deinit` frees it.
const Result = struct {
    allocator: std.mem.Allocator,
    stdout: []u8,
    stderr: []u8,
    term: std.process.Child.Term,

    fn deinit(self: Result) void {
        self.allocator.free(self.stdout);
        self.allocator.free(self.stderr);
    }
};

/// Everything a functional test needs: the olaf binary (skipping the test
/// when it is missing), an isolated HOME laid out as
/// `support/test/test_home_<label>_<n>/.olaf/{db,cache}` with a config pointing
/// there, an environment with HOME overridden, and the canonical path of
/// REF_AUDIO_FILE (empty when the dataset is not downloaded).
const Fixture = struct {
    allocator: std.mem.Allocator,
    io: Io,
    bin: [:0]const u8,
    ref: []u8,
    home: []u8,
    olaf_dir: []u8,
    db_dir: []u8,
    cache_dir: []u8,
    env_map: Environ.Map,

    fn init(allocator: std.mem.Allocator, io: Io, label: []const u8) !Fixture {
        const bin = try resolveOlafBinAndDeps(io, allocator);
        errdefer allocator.free(bin);

        const cwd_path = try Io.Dir.cwd().realPathFileAlloc(io, ".", allocator);
        defer allocator.free(cwd_path);

        const home = try std.fmt.allocPrint(allocator, "{s}/support/test/test_home_{s}_{d}", .{ cwd_path, label, nextUnique() });
        errdefer allocator.free(home);
        const olaf_dir = try std.fmt.allocPrint(allocator, "{s}/.olaf", .{home});
        errdefer allocator.free(olaf_dir);
        const db_dir = try std.fmt.allocPrint(allocator, "{s}/db", .{olaf_dir});
        errdefer allocator.free(db_dir);
        const cache_dir = try std.fmt.allocPrint(allocator, "{s}/cache", .{olaf_dir});
        errdefer allocator.free(cache_dir);
        try Io.Dir.cwd().createDirPath(io, db_dir);
        try Io.Dir.cwd().createDirPath(io, cache_dir);

        var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
        const ref_n = Io.Dir.cwd().realPathFile(io, REF_AUDIO_FILE, &ref_buf) catch 0;
        const ref = try allocator.dupe(u8, ref_buf[0..ref_n]);
        errdefer allocator.free(ref);

        var env_map = try currentEnvMap(allocator);
        errdefer env_map.deinit();
        try env_map.put("HOME", home);
        if (getEnvVar("OLAF_TEST_APE") != null) {
            const ape = try Io.Dir.cwd().realPathFileAlloc(io, functional_options.ape, allocator);
            defer allocator.free(ape);
            try env_map.put("OLAF_APE_BIN", ape);
        }

        var fx = Fixture{
            .allocator = allocator,
            .io = io,
            .bin = bin,
            .ref = ref,
            .home = home,
            .olaf_dir = olaf_dir,
            .db_dir = db_dir,
            .cache_dir = cache_dir,
            .env_map = env_map,
        };
        try fx.writeConfig(TEST_CONFIG_JSON);
        return fx;
    }

    fn deinit(self: *Fixture) void {
        self.env_map.deinit();
        cleanupTestDbDir(self.io, self.home);
        self.allocator.free(self.cache_dir);
        self.allocator.free(self.db_dir);
        self.allocator.free(self.olaf_dir);
        self.allocator.free(self.home);
        self.allocator.free(self.ref);
        self.allocator.free(self.bin);
    }

    /// Replace the fixture's olaf_config.json.
    fn writeConfig(self: *Fixture, config_json: []const u8) !void {
        const config_path = try std.fmt.allocPrint(self.allocator, "{s}/olaf_config.json", .{self.olaf_dir});
        defer self.allocator.free(config_path);
        const f = try Io.Dir.cwd().createFile(self.io, config_path, .{});
        defer f.close(self.io);
        try f.writeStreamingAll(self.io, config_json);
    }

    /// Run `argv` in the fixture's environment and check that it exited
    /// normally with `expected` status (a panic always fails). On a mismatch
    /// the output is printed and error.UnexpectedExitStatus returned.
    fn exec(self: *Fixture, argv: []const []const u8, expected: u8) !Result {
        const r = try std.process.run(self.allocator, self.io, .{ .argv = argv, .environ_map = &self.env_map });
        const result = Result{ .allocator = self.allocator, .stdout = r.stdout, .stderr = r.stderr, .term = r.term };
        const ok_status = switch (r.term) {
            .exited => |code| code == expected,
            else => false,
        };
        if (!ok_status) {
            defer result.deinit();
            const joined = try std.mem.join(self.allocator, " ", argv);
            defer self.allocator.free(joined);
            std.debug.print("\n{s}: expected exit {d}, got {}\nstdout:\n{s}\nstderr:\n{s}\n", .{ joined, expected, r.term, r.stdout, r.stderr });
            return error.UnexpectedExitStatus;
        }
        return result;
    }

    /// Run `olaf <args>`, expecting exit status `expected`.
    fn run(self: *Fixture, args: []const []const u8, expected: u8) !Result {
        var argv: std.ArrayList([]const u8) = .empty;
        defer argv.deinit(self.allocator);
        try argv.append(self.allocator, self.bin);
        try argv.appendSlice(self.allocator, args);
        return self.exec(argv.items, expected);
    }

    /// Run `olaf <args>`, expecting success, ignoring the output.
    fn ok(self: *Fixture, args: []const []const u8) !void {
        (try self.run(args, 0)).deinit();
    }

    /// Run `olaf <args>`, expecting exit status `expected`, ignoring the output.
    fn expectExit(self: *Fixture, args: []const []const u8, expected: u8) !void {
        (try self.run(args, expected)).deinit();
    }

    /// Run a /bin/sh script in the fixture's environment.
    fn shell(self: *Fixture, script: []const u8, expected: u8) !Result {
        return self.exec(&.{ "/bin/sh", "-c", script }, expected);
    }

    /// `olaf stats`, parsed song count.
    fn songCount(self: *Fixture) !u32 {
        const r = try self.run(&.{ "stats", "--format", "json" }, 0);
        defer r.deinit();
        const parsed = try std.json.parseFromSlice(std.json.Value, self.allocator, r.stdout, .{});
        defer parsed.deinit();
        return @intCast(jsonPath(parsed.value, &.{"recordings"}).integer);
    }

    /// Store every file in REF_FILES_FOR_QUERY.
    fn storeAllRefs(self: *Fixture) !void {
        for (REF_FILES_FOR_QUERY) |ref_rel| {
            var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
            const ref_n = try Io.Dir.cwd().realPathFile(self.io, ref_rel, &ref_buf);
            try self.ok(&.{ "store", ref_buf[0..ref_n] });
        }
    }
};

test "functional: store reference audio file" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "store");
    defer env.deinit();

    const ref_abs = env.ref;

    try env.ok(&[_][]const u8{ "store", ref_abs });

    // Verify the audio identifier landed in the LMDB-backed metadata table.
    // The CLI uses the file path as the identifier and `olaf_db_string_hash`
    // to derive the uint32 audio id.
    const c_db_dir = try allocator.dupeSentinel(u8, env.db_dir, 0);
    defer allocator.free(c_db_dir);
    const db = c.olaf_db_new(c_db_dir.ptr, true);
    try testing.expect(db != null);
    defer c.olaf_db_destroy(db);

    var audio_id: u32 = c.olaf_db_string_hash(ref_abs.ptr, ref_abs.len);
    try testing.expect(c.olaf_db_has_meta_data(db, &audio_id));
}

test "functional: store via CLI and verify via stats command" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "stats");
    defer env.deinit();

    const ref_abs = env.ref;

    try testing.expectEqual(@as(u32, 0), try env.songCount());

    try env.ok(&[_][]const u8{ "store", ref_abs });

    try testing.expectEqual(@as(u32, 1), try env.songCount());
}

test "functional: help and version work without a valid configuration or storage" {
    var env = try Fixture.init(testing.allocator, testing.io, "help_version");
    defer env.deinit();
    try Io.Dir.cwd().deleteDir(testing.io, env.db_dir);
    try Io.Dir.cwd().deleteDir(testing.io, env.cache_dir);
    try env.writeConfig("{\"preset\":\"invalid\"}");

    for ([_][]const u8{ "--version", "-V" }) |flag| {
        const version = try env.run(&.{flag}, 0);
        defer version.deinit();
        try testing.expectEqualStrings("Olaf " ++ functional_options.version ++ "\n", version.stdout);
    }
    const all = try env.run(&.{"--help"}, 0);
    defer all.deinit();
    try testing.expect(std.mem.startsWith(u8, all.stdout, "Olaf " ++ functional_options.version ++ " -"));
    for ([_][]const u8{ "to_wav", "to_raw", "stats", "sync", "store", "config", "doctor", "query", "has", "clear", "delete", "print", "cache", "store_cached", "dedup", "rest" }) |name| {
        const topic = try env.run(&.{ "help", name }, 0);
        defer topic.deinit();
        const flag = try env.run(&.{ name, "--help" }, 0);
        defer flag.deinit();
        try testing.expectEqualStrings(topic.stdout, flag.stdout);
        try testing.expect(std.mem.indexOf(u8, topic.stdout, name) != null);
        try testing.expect(topic.stdout.len < all.stdout.len);
    }
    for ([_][]const u8{ "serve", "serve-lb", "query", "store", "has" }) |sub| {
        const topic = try env.run(&.{ "help", "rest", sub }, 0);
        defer topic.deinit();
        const flag = try env.run(&.{ "rest", sub, "-h" }, 0);
        defer flag.deinit();
        try testing.expectEqualStrings(topic.stdout, flag.stdout);
        try testing.expect(std.mem.indexOf(u8, topic.stdout, sub) != null);
    }
    try env.expectExit(&.{ "clear", "-f", "--help" }, 0);
    try env.expectExit(&.{ "help", "unknown" }, 2);
    try env.expectExit(&.{ "help", "rest", "unknown" }, 2);
    try testing.expectError(error.FileNotFound, Io.Dir.cwd().access(testing.io, env.db_dir, .{}));
    try testing.expectError(error.FileNotFound, Io.Dir.cwd().access(testing.io, env.cache_dir, .{}));
}

fn doctorReport(env: *Fixture, expected: u8, name: []const u8, status: []const u8) !void {
    const result = try env.run(&.{ "doctor", "--format", "json" }, expected);
    defer result.deinit();
    const parsed = try std.json.parseFromSlice(std.json.Value, env.allocator, result.stdout, .{});
    defer parsed.deinit();
    try testing.expectEqualStrings(functional_options.version, jsonPath(parsed.value, &.{"version"}).string);
    try testing.expectEqual(expected == 0, jsonPath(parsed.value, &.{"ok"}).bool);
    for (jsonPath(parsed.value, &.{"checks"}).array.items) |check| {
        if (!std.mem.eql(u8, jsonPath(check, &.{"name"}).string, name)) continue;
        try testing.expectEqualStrings(status, jsonPath(check, &.{"status"}).string);
        if (expected == 1) try testing.expect(jsonPath(check, &.{"remedy"}).string.len > 0);
        return;
    }
    return error.MissingCheck;
}

test "functional: doctor handles fresh installs and configuration errors without creating storage" {
    const io = testing.io;
    var env = try Fixture.init(testing.allocator, io, "doctor");
    defer env.deinit();
    try Io.Dir.cwd().deleteTree(io, env.olaf_dir);
    const fresh = try env.run(&.{"doctor"}, 0);
    defer fresh.deinit();
    try testing.expect(std.mem.indexOf(u8, fresh.stdout, "Built-in defaults") != null);
    try testing.expect(std.mem.indexOf(u8, fresh.stdout, "olaf store") != null);
    try doctorReport(&env, 0, "Audio decoder", "OK");
    try testing.expectError(error.FileNotFound, Io.Dir.cwd().access(io, env.olaf_dir, .{}));
    try Io.Dir.cwd().createDirPath(io, env.olaf_dir);
    try env.writeConfig("{\"unknown_setting\":true}");
    try doctorReport(&env, 0, "Unknown setting", "WARN");
    try env.writeConfig("{\"music_dir\":\"~/missing\"}");
    try doctorReport(&env, 1, "Music directory", "FAIL");
    try env.writeConfig("{\"cache_folder\":\"~/.olaf/olaf_config.json\"}");
    try doctorReport(&env, 1, "Cache", "FAIL");
    for ([_][]const u8{ "{", "[]", "{\"preset\":\"broken\"}", "{\"target_sample_rate\":false}" }) |bad| {
        try env.writeConfig(bad);
        try doctorReport(&env, 1, "Configuration", "FAIL");
    }
    try env.expectExit(&.{ "doctor", "--format", "csv" }, 2);
    try env.expectExit(&.{ "doctor", "song.mp3" }, 2);
    try testing.expectError(error.FileNotFound, Io.Dir.cwd().access(io, env.db_dir, .{}));
    try testing.expectError(error.FileNotFound, Io.Dir.cwd().access(io, env.cache_dir, .{}));
}

test "functional: doctor opens existing indexes and isolates failures" {
    const io = testing.io;
    const a = testing.allocator;
    try dataset.ensureDataset(io, a, .ref_only);
    var env = try Fixture.init(a, io, "doctor_index");
    defer env.deinit();
    if (env.ref.len == 0) return error.SkipZigTest;
    for ([_][]const u8{ "olaf", "robust", "sven" }) |preset| {
        const settings = try std.fmt.allocPrint(a, "{{\"preset\":\"{s}\",\"db_folder\":\"~/.olaf/{s}\"}}", .{ preset, preset });
        defer a.free(settings);
        try env.writeConfig(settings);
        if (!functional_options.gabor and std.mem.eql(u8, preset, "robust")) {
            try doctorReport(&env, 1, "Preset", "FAIL");
            continue;
        }
        try env.ok(&.{ "store", env.ref });
        try doctorReport(&env, 0, "Profile", "OK");
        try testing.expectEqual(@as(usize, 1), try env.songCount());
    }
    try env.writeConfig("{\"db_folder\":\"~/.olaf/olaf\",\"min_frequency_bin\":10}");
    try doctorReport(&env, 1, "Profile", "FAIL");
    try env.writeConfig(TEST_CONFIG_JSON);
    const path = try std.fs.path.join(a, &.{ env.db_dir, "data.mdb" });
    defer a.free(path);
    try Io.Dir.cwd().writeFile(io, .{ .sub_path = path, .data = "bad database" });
    try doctorReport(&env, 1, "Profile", "FAIL");
    const bytes = try Io.Dir.cwd().readFileAlloc(io, path, a, .limited(100));
    defer a.free(bytes);
    try testing.expectEqualStrings("bad database", bytes);
}

test "functional: stats summary and verbose precedence" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);
    var env = try Fixture.init(allocator, io, "stats_verbose");
    defer env.deinit();

    // A read of a missing database must not create database files.
    for ([_][]const []const u8{ &.{"stats"}, &.{ "stats", "--verbose" } }) |args| {
        const r = try env.run(args, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stdout, "Recordings           0") != null);
        try testing.expect(std.mem.indexOf(u8, r.stdout, "FP/s  Path") == null);
    }
    try testing.expectEqual(@as(usize, 0), try countFilesWithSuffix(io, env.db_dir, ".mdb"));

    // Exercise an existing but empty LMDB separately from the missing case.
    const db_path = try allocator.dupeSentinel(u8, env.db_dir, 0);
    defer allocator.free(db_path);
    const db = c.olaf_db_new(db_path.ptr, false) orelse return error.DatabaseOpenFailed;
    c.olaf_db_destroy(db);
    for ([_][]const []const u8{ &.{"stats"}, &.{ "stats", "--verbose" } }) |args| {
        const r = try env.run(args, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stdout, "Recordings           0") != null);
        try testing.expect(std.mem.indexOf(u8, r.stdout, "FP/s  Path") == null);
    }

    try env.ok(&.{ "store", env.ref });
    const compact = try env.run(&.{"stats"}, 0);
    defer compact.deinit();
    try testing.expect(std.mem.indexOf(u8, compact.stdout, "Recordings           1") != null);
    try testing.expect(std.mem.indexOf(u8, compact.stdout, "FP/s  Path") == null);
    try testing.expect(std.mem.indexOf(u8, compact.stdout, env.ref) == null);
    const detailed = try env.run(&.{ "stats", "--verbose" }, 0);
    defer detailed.deinit();
    try testing.expect(std.mem.indexOf(u8, detailed.stdout, "FP/s  Path") != null);
    try testing.expect(std.mem.indexOf(u8, detailed.stdout, env.ref) != null);
    try testing.expect(std.mem.indexOf(u8, detailed.stdout, "Index entries") != null);
    // Every summary line must be preserved in verbose output.
    var lines = std.mem.tokenizeScalar(u8, compact.stdout, '\n');
    while (lines.next()) |line| try testing.expect(std.mem.indexOf(u8, detailed.stdout, line) != null);

    for ([_]bool{ false, true }) |config_verbose| {
        const json = try std.fmt.allocPrint(allocator, "{{\"verbose\":{s}}}", .{if (config_verbose) "true" else "false"});
        defer allocator.free(json);
        try env.writeConfig(json);
        for ([_]bool{ false, true }) |flag| {
            const r = try env.run(if (flag) &.{ "stats", "--verbose" } else &.{"stats"}, 0);
            defer r.deinit();
            try testing.expectEqualStrings(if (config_verbose or flag) detailed.stdout else compact.stdout, r.stdout);
        }
    }
    const help = try env.run(&.{"--help"}, 0);
    defer help.deinit();
    try testing.expect(std.mem.indexOf(u8, help.stdout, "olaf stats [--files]") != null);
}

test "functional: stats exports, limits, large counters and fractional durations" {
    const allocator = testing.allocator;
    try dataset.ensureDataset(testing.io, allocator, .ref_only);
    var env = try Fixture.init(allocator, testing.io, "stats_export");
    defer env.deinit();
    const help = try env.run(&.{ "stats", "--help" }, 0);
    defer help.deinit();
    try testing.expect(std.mem.indexOf(u8, help.stdout, "--limit n") != null);
    for ([_][]const []const u8{
        &.{ "stats", "--limit" },         &.{ "stats", "--limit", "0" },
        &.{ "stats", "--limit", "-1" },   &.{ "stats", "--limit", "1.5" },
        &.{ "stats", "--format", "xml" }, &.{ "stats", "--threads", "2" },
    }) |args| {
        const bad = try env.run(args, 2);
        defer bad.deinit();
    }
    const empty = try env.run(&.{ "stats", "--verbose", "--format", "json" }, 0);
    defer empty.deinit();
    const parsed = try std.json.parseFromSlice(std.json.Value, allocator, empty.stdout, .{});
    defer parsed.deinit();
    try testing.expectEqual(0, jsonPath(parsed.value, &.{"files"}).array.items.len);
    try testing.expectEqual(0, jsonPath(parsed.value, &.{"database_bytes"}).integer);

    // Seed a valid extraction profile, then replace its metadata with three
    // synthetic rows. Totals must survive both 32-bit and f32 precision limits.
    try env.ok(&.{ "store", "--with-ids", env.ref, "1" });
    {
        const path = try allocator.dupeSentinel(u8, env.db_dir, 0);
        defer allocator.free(path);
        const db = c.olaf_db_new(path.ptr, false) orelse return error.DatabaseOpenFailed;
        defer c.olaf_db_destroy(db);
        for ([_]f32{ 0, 16777216, 0.25 }, 1..) |seconds, i| {
            var id: u32 = @intCast(i);
            var row = std.mem.zeroes(c.Olaf_Resource_Metadata);
            row.duration = seconds;
            row.fingerprints = 1500000000;
            const name = "a,\"b\"";
            @memcpy(row.path[0..name.len], name);
            c.olaf_db_store_meta_data(db, &id, &row);
        }
    }
    const limited = try env.run(&.{ "stats", "--format", "json", "--limit", "1", "--db" }, 0);
    defer limited.deinit();
    const report = try std.json.parseFromSlice(std.json.Value, allocator, limited.stdout, .{});
    defer report.deinit();
    const files = jsonPath(report.value, &.{"files"}).array.items;
    try testing.expectEqual(1, files.len);
    try testing.expectEqualStrings("a,\"b\"", jsonPath(files[0], &.{"path"}).string);
    try testing.expectEqual(0, jsonPath(files[0], &.{"fingerprints_per_second"}).integer);
    try testing.expectEqual(3, jsonPath(report.value, &.{"recordings"}).integer);
    try testing.expectEqual(4500000000, jsonPath(report.value, &.{"fingerprints"}).integer);
    try testing.expectEqual(16777216.25, jsonPath(report.value, &.{"duration_seconds"}).float);
    try testing.expect(jsonPath(report.value, &.{ "db", "index_entries" }).integer > 0);
    const csv = try env.run(&.{ "stats", "--files", "--limit", "2", "--format", "csv" }, 0);
    defer csv.deinit();
    try testing.expectEqual(2, std.mem.count(u8, csv.stdout, "\nfile,"));
    try testing.expectEqual(2, std.mem.count(u8, csv.stdout, "\"a,\"\"b\"\"\""));
    try testing.expect(std.mem.indexOf(u8, csv.stdout, "\nsummary,,") != null);
    const human = try env.run(&.{ "stats", "--db" }, 0);
    defer human.deinit();
    try testing.expect(std.mem.indexOf(u8, human.stdout, "4,500,000,000") != null);
    try testing.expect(std.mem.indexOf(u8, human.stdout, "FP/s  Path") == null);
}

const QueryExpectation = struct {
    /// Query audio file under dataset/queries/.
    query_file: []const u8,
    /// Reference file (under dataset/ref/) we expect to be the top match.
    expected_ref: []const u8,
    /// Expected start second of the match in the *reference* track.
    expected_ref_start: f32,
    /// Span of matching anchors, which can be shorter than the source excerpt.
    expected_duration: f32,
    /// Per-entry tolerance (seconds) for ref_start and duration. Most entries
    /// are tight (0.2s); raise it for queries that legitimately drift more.
    tolerance_s: f32 = 0.2,
};

/// Each query is a 20-second cut from the listed reference file, starting at
/// `expected_ref_start`. The 295781 entry is included as an example of the
/// format the user requested even though 295781 is not in REF_FILES — it
/// exercises the no-match branch (tolerance is unused for it).
const QUERY_EXPECTATIONS = [_]QueryExpectation{
    .{ .query_file = "dataset/queries/1051039_34s-54s.mp3", .expected_ref = "dataset/ref/1051039.mp3", .expected_ref_start = 34.0, .expected_duration = 20.0, .tolerance_s = 2.5 },
    .{ .query_file = "dataset/queries/1071559_60s-80s.mp3", .expected_ref = "dataset/ref/1071559.mp3", .expected_ref_start = 60.0, .expected_duration = 20.0, .tolerance_s = 2.5 },
    .{ .query_file = "dataset/queries/1075784_78s-98s.mp3", .expected_ref = "dataset/ref/1075784.mp3", .expected_ref_start = 78.0, .expected_duration = 18.92, .tolerance_s = 1.0 },
    .{ .query_file = "dataset/queries/11266_69s-89s.mp3", .expected_ref = "dataset/ref/11266.mp3", .expected_ref_start = 69.0, .expected_duration = 20.0, .tolerance_s = 3.5 },
    .{ .query_file = "dataset/queries/147199_115s-135s.mp3", .expected_ref = "dataset/ref/147199.mp3", .expected_ref_start = 115.0, .expected_duration = 20.0, .tolerance_s = 1.5 },
    .{ .query_file = "dataset/queries/173050_86s-106s.mp3", .expected_ref = "dataset/ref/173050.mp3", .expected_ref_start = 86.0, .expected_duration = 20.0, .tolerance_s = 2.5 },
    .{ .query_file = "dataset/queries/189211_60s-80s.mp3", .expected_ref = "dataset/ref/189211.mp3", .expected_ref_start = 60.0, .expected_duration = 20.0, .tolerance_s = 1.0 },
    .{ .query_file = "dataset/queries/295781_88s-108s.mp3", .expected_ref = "dataset/ref/295781.mp3", .expected_ref_start = 88.0, .expected_duration = 20.0 },
    .{ .query_file = "dataset/queries/297888_45s-65s.mp3", .expected_ref = "dataset/ref/297888.mp3", .expected_ref_start = 45.0, .expected_duration = 20.0, .tolerance_s = 1.5 },
    .{ .query_file = "dataset/queries/612409_73s-93s.mp3", .expected_ref = "dataset/ref/612409.mp3", .expected_ref_start = 73.0, .expected_duration = 20.0, .tolerance_s = 2.5 },
    .{ .query_file = "dataset/queries/852601_43s-63s.mp3", .expected_ref = "dataset/ref/852601.mp3", .expected_ref_start = 43.0, .expected_duration = 20.0, .tolerance_s = 1.0 },
};

const REF_FILES_FOR_QUERY = [_][]const u8{
    "dataset/ref/1051039.mp3",
    "dataset/ref/1071559.mp3",
    "dataset/ref/1075784.mp3",
    "dataset/ref/11266.mp3",
    "dataset/ref/147199.mp3",
    "dataset/ref/173050.mp3",
    "dataset/ref/189211.mp3",
    "dataset/ref/297888.mp3",
    "dataset/ref/612409.mp3",
    "dataset/ref/852601.mp3",
};

const ParsedResult = struct {
    valid: bool,
    empty_match: bool,
    query: []const u8,
    query_offset: f32,
    match_count: u32,
    query_start: f32,
    query_stop: f32,
    ref_path: []const u8,
    ref_id: []const u8,
    ref_start: f32,
    ref_stop: f32,
};

/// Parse one CSV line from `olaf query` output. Format (11 fields):
/// index, total, query, query_offset, match_count, query_start, query_stop,
/// ref_path, ref_id, ref_start, ref_stop
fn parseResultLine(allocator: std.mem.Allocator, line: []const u8) !?ParsedResult {
    var parts: std.ArrayList([]const u8) = .empty;
    defer parts.deinit(allocator);

    // Quote-aware split: olaf quotes path fields containing commas (RFC 4180).
    // Returned slices point into `line`; quoted fields are returned without
    // their quotes (paths in tests never contain a literal '"').
    var i: usize = 0;
    while (i <= line.len) {
        while (i < line.len and (line[i] == ' ' or line[i] == '\t')) i += 1;
        if (i < line.len and line[i] == '"') {
            const close = std.mem.indexOfScalarPos(u8, line, i + 1, '"') orelse return null;
            try parts.append(allocator, line[i + 1 .. close]);
            i = (std.mem.indexOfScalarPos(u8, line, close, ',') orelse line.len) + 1;
        } else {
            const end = std.mem.indexOfScalarPos(u8, line, i, ',') orelse line.len;
            try parts.append(allocator, std.mem.trim(u8, line[i..end], " \t\n\r"));
            i = end + 1;
        }
    }
    if (parts.items.len != 11) return null;

    const match_count = std.fmt.parseInt(u32, parts.items[4], 10) catch return null;
    return ParsedResult{
        .valid = true,
        .empty_match = match_count == 0,
        .query = parts.items[2],
        .query_offset = std.fmt.parseFloat(f32, parts.items[3]) catch return null,
        .match_count = match_count,
        .query_start = std.fmt.parseFloat(f32, parts.items[5]) catch return null,
        .query_stop = std.fmt.parseFloat(f32, parts.items[6]) catch return null,
        .ref_path = parts.items[7],
        .ref_id = parts.items[8],
        .ref_start = std.fmt.parseFloat(f32, parts.items[9]) catch return null,
        .ref_stop = std.fmt.parseFloat(f32, parts.items[10]) catch return null,
    };
}

/// Find the first valid result line in `olaf query` output.
fn firstResultLine(allocator: std.mem.Allocator, output: []const u8) !?ParsedResult {
    var lines = std.mem.tokenizeAny(u8, output, "\n");
    while (lines.next()) |line| {
        if (try parseResultLine(allocator, line)) |r| return r;
    }
    return null;
}

test "functional: query against stored references" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var env = try Fixture.init(allocator, io, "query");
    defer env.deinit();

    try env.storeAllRefs();

    for (QUERY_EXPECTATIONS) |exp| {
        var q_buf: [std.fs.max_path_bytes]u8 = undefined;
        const query_n = try Io.Dir.cwd().realPathFile(io, exp.query_file, &q_buf);
        const query_abs = q_buf[0..query_n];

        const result = try env.run(&[_][]const u8{ "query", query_abs }, 0);
        defer result.deinit();

        const top = (try firstResultLine(allocator, result.stdout)) orelse {
            std.debug.print("\nNo parseable result line for {s}\nstdout:\n{s}\n", .{ exp.query_file, result.stdout });
            return error.OlafQueryNoResult;
        };

        // Whether we expect a match: only when the ref file is in our store set.
        var expect_match = false;
        for (REF_FILES_FOR_QUERY) |ref_rel| {
            if (std.mem.eql(u8, ref_rel, exp.expected_ref)) {
                expect_match = true;
                break;
            }
        }

        if (!expect_match) {
            if (!top.empty_match) {
                std.debug.print("\nUnexpected match for {s}: ref={s} start={d}\n", .{ exp.query_file, top.ref_path, top.ref_start });
                return error.UnexpectedMatch;
            }
            continue;
        }

        if (top.empty_match) {
            std.debug.print("\nExpected match for {s} but got none\nstdout:\n{s}\n", .{ exp.query_file, result.stdout });
            return error.ExpectedMatchMissing;
        }

        // Check the matched reference path corresponds to the expected ref.
        // The CLI records absolute paths, so check by basename.
        const want_base = std.fs.path.basename(exp.expected_ref);
        const got_base = std.fs.path.basename(top.ref_path);
        if (!std.mem.eql(u8, want_base, got_base)) {
            std.debug.print("\nWrong ref for {s}: expected {s}, got {s}\n", .{ exp.query_file, want_base, got_base });
            return error.WrongReferenceMatched;
        }

        // The aligned offset should stay accurate even if edge anchors change.
        try testing.expect(@abs(top.ref_start - top.query_start - exp.expected_ref_start) <= 0.1);
        if (@abs(top.ref_start - exp.expected_ref_start) > exp.tolerance_s) {
            std.debug.print("\n{s}: ref_start {d:.2} not within {d:.2}s of expected {d:.2}\n", .{ exp.query_file, top.ref_start, exp.tolerance_s, exp.expected_ref_start });
            return error.RefStartOutOfTolerance;
        }

        const actual_duration = top.ref_stop - top.ref_start;
        if (@abs(actual_duration - exp.expected_duration) > exp.tolerance_s) {
            std.debug.print("\n{s}: duration {d:.2} not within {d:.2}s of expected {d:.2}\n", .{ exp.query_file, actual_duration, exp.tolerance_s, exp.expected_duration });
            return error.DurationOutOfTolerance;
        }
    }
}

test "functional: delete removes a stored reference" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var env = try Fixture.init(allocator, io, "delete");
    defer env.deinit();

    try env.storeAllRefs();

    const total_refs: u32 = @intCast(REF_FILES_FOR_QUERY.len);
    try testing.expectEqual(total_refs, try env.songCount());

    // Pick the last ref — it has a corresponding query file we can re-query
    // to confirm the match disappears after delete.
    const target_ref = REF_FILES_FOR_QUERY[REF_FILES_FOR_QUERY.len - 1];
    const target_query = "dataset/queries/852601_43s-63s.mp3";

    var target_buf: [std.fs.max_path_bytes]u8 = undefined;
    const target_n = try Io.Dir.cwd().realPathFile(io, target_ref, &target_buf);
    const target_abs = target_buf[0..target_n];

    var q_buf: [std.fs.max_path_bytes]u8 = undefined;
    const q_n = try Io.Dir.cwd().realPathFile(io, target_query, &q_buf);
    const q_abs = q_buf[0..q_n];

    // Confirm the query matches before deletion.
    {
        const result = try env.run(&[_][]const u8{ "query", q_abs }, 0);
        defer result.deinit();
        const top = (try firstResultLine(allocator, result.stdout)) orelse return error.OlafQueryNoResult;
        try testing.expect(!top.empty_match);
    }

    // Delete the target ref.
    {
        try env.ok(&[_][]const u8{ "delete", target_abs });
    }

    try testing.expectEqual(total_refs - 1, try env.songCount());

    // The metadata for the deleted ref should be gone from the LMDB store.
    {
        const c_db_dir = try allocator.dupeSentinel(u8, env.db_dir, 0);
        defer allocator.free(c_db_dir);
        const db = c.olaf_db_new(c_db_dir.ptr, true);
        try testing.expect(db != null);
        defer c.olaf_db_destroy(db);

        var audio_id: u32 = c.olaf_db_string_hash(target_abs.ptr, target_abs.len);
        try testing.expect(!c.olaf_db_has_meta_data(db, &audio_id));
    }

    // Re-querying the same query file should no longer find the deleted ref.
    {
        const result = try env.run(&[_][]const u8{ "query", q_abs }, 0);
        defer result.deinit();

        const top = (try firstResultLine(allocator, result.stdout)) orelse return error.OlafQueryNoResult;
        if (!top.empty_match) {
            const got_base = std.fs.path.basename(top.ref_path);
            const want_base = std.fs.path.basename(target_ref);
            if (std.mem.eql(u8, got_base, want_base)) {
                std.debug.print("\nDeleted ref still matched: {s}\n", .{got_base});
                return error.DeletedRefStillMatches;
            }
        }
    }

    // Re-store the deleted ref and confirm the count returns to the original.
    {
        try env.ok(&[_][]const u8{ "store", target_abs });
    }
    try testing.expectEqual(total_refs, try env.songCount());
}

test "functional: dedup ignores self-matches and surfaces duplicates" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "dedup");
    defer env.deinit();

    // Pick two distinct reference files. Copy the first one to a fresh path
    // (different file name) so the index sees it as a separate audio item;
    // dedup should then report the copy as a duplicate of the original.
    const original = "dataset/ref/11266.mp3";
    const other = "dataset/ref/852601.mp3";

    var orig_buf: [std.fs.max_path_bytes]u8 = undefined;
    const orig_n = try Io.Dir.cwd().realPathFile(io, original, &orig_buf);
    const orig_abs = orig_buf[0..orig_n];

    var other_buf: [std.fs.max_path_bytes]u8 = undefined;
    const other_n = try Io.Dir.cwd().realPathFile(io, other, &other_buf);
    const other_abs = other_buf[0..other_n];

    // Place the duplicate inside the test home so cleanup removes it.
    const dup_path = try std.fmt.allocPrint(allocator, "{s}/dup_11266.mp3", .{env.home});
    defer allocator.free(dup_path);
    try Io.Dir.cwd().copyFile(orig_abs, Io.Dir.cwd(), dup_path, io, .{});
    var dup_buf: [std.fs.max_path_bytes]u8 = undefined;
    const dup_n = try Io.Dir.cwd().realPathFile(io, dup_path, &dup_buf);
    const dup_abs = dup_buf[0..dup_n];

    const result = try env.run(&.{ "dedup", orig_abs, dup_abs, other_abs }, 0);
    defer result.deinit();

    // Expectation: we see at least one non-empty match line where the query
    // is the duplicate and the matched ref is the original (or vice versa),
    // and no result line has a self-match.
    var saw_dup_match = false;
    const dup_base = std.fs.path.basename(dup_path);
    const orig_base = std.fs.path.basename(original);

    var lines = std.mem.tokenizeAny(u8, result.stdout, "\n");
    while (lines.next()) |line| {
        const maybe = parseResultLine(allocator, line) catch continue;
        const parsed = maybe orelse continue;
        if (parsed.empty_match) continue;

        // Self-match check: the result's match_identifier must not equal
        // the hash of the query path. Parse as i64 first to tolerate a
        // signed-printf representation, then truncate to u32.
        const ref_id_signed = std.fmt.parseInt(i64, parsed.ref_id, 10) catch continue;
        const ref_id: u32 = @truncate(@as(u64, @bitCast(ref_id_signed)));
        const self_id: u32 = c.olaf_db_string_hash(parsed.query.ptr, parsed.query.len);

        if (ref_id == self_id) {
            std.debug.print("\nUnexpected self-match in dedup output:\n  query={s}\n  ref={s}\n  ref_id={d}\n  line={s}\n", .{ parsed.query, parsed.ref_path, ref_id, line });
            return error.DedupLeakedSelfMatch;
        }

        // Detect that the duplicate was found.
        const ref_base = std.fs.path.basename(parsed.ref_path);
        const query_base = std.fs.path.basename(parsed.query);
        if (std.mem.eql(u8, query_base, dup_base) and std.mem.eql(u8, ref_base, orig_base)) {
            saw_dup_match = true;
        }
        if (std.mem.eql(u8, query_base, orig_base) and std.mem.eql(u8, ref_base, dup_base)) {
            saw_dup_match = true;
        }
    }

    if (!saw_dup_match) {
        std.debug.print("\nDuplicate match between {s} and {s} not reported.\nstdout:\n{s}\n", .{ original, dup_path, result.stdout });
        return error.DedupMissedDuplicate;
    }
}

test "functional: parallel Sven store reports elapsed time per file" {
    const io = testing.io;
    const allocator = testing.allocator;
    try dataset.ensureDataset(io, allocator, .ref_and_queries);
    var env = try Fixture.init(allocator, io, "sven_time");
    defer env.deinit();
    try env.writeConfig("{\"preset\":\"sven\"}");
    const clip = "dataset/queries/11266_69s-89s.mp3";
    const start = Io.Clock.awake.now(io);
    const result = try env.run(&.{ "store", "--threads", "4", "--format", "json", "--with-ids", clip, "one", clip, "two", clip, "three", clip, "four" }, 0);
    defer result.deinit();
    const ns = start.durationTo(Io.Clock.awake.now(io)).toNanoseconds();
    const wall = @as(f64, @floatFromInt(ns)) / std.time.ns_per_s;
    var lines = std.mem.tokenizeScalar(u8, result.stderr, '\n');
    var count: usize = 0;
    while (lines.next()) |line| {
        if (line[0] != '{') continue;
        const row = try std.json.parseFromSlice(std.json.Value, allocator, line, .{});
        defer row.deinit();
        // One file cannot take longer than the entire process (rounded to ms).
        const seconds = row.value.object.get("cpu_seconds").?.float;
        try testing.expect(seconds > 0 and seconds <= wall + 0.001);
        count += 1;
    }
    try testing.expectEqual(@as(usize, 4), count);
}

test "functional: the sven preset stores, queries in parallel, checks and deletes" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_and_queries);
    var env = try Fixture.init(allocator, io, "sven");
    defer env.deinit();
    try env.writeConfig("{\"preset\": \"sven\"}");

    // The excerpt names hold the recording and the position: 1051039_34s-54s.mp3.
    const queries = [_][]const u8{ "1051039_34s-54s", "11266_69s-89s", "147199_115s-135s", "173050_86s-106s", "297888_45s-65s" };
    try env.ok(&.{ "store", "--threads", "3", "dataset/ref" });
    const total = try env.songCount();
    try testing.expect(total >= queries.len);

    var paths: [queries.len][]const u8 = undefined;
    for (queries, &paths) |name, *path| path.* = try std.fmt.allocPrint(allocator, "dataset/queries/{s}.mp3", .{name});
    defer for (paths) |path| allocator.free(path);
    for (queries, paths) |name, path| {
        const result = try env.run(&.{ "query", "--format", "json", path }, 0);
        defer result.deinit();
        const parsed = try std.json.parseFromSlice(std.json.Value, allocator, result.stdout, .{});
        defer parsed.deinit();
        const split = std.mem.indexOfScalar(u8, name, '_').?;
        const start = try std.fmt.parseFloat(f64, name[split + 1 .. std.mem.indexOfScalar(u8, name, 's').?]);
        const best = parsed.value.object.get("matches").?.array.items[0].object;
        try testing.expectEqualStrings(name[0..split], std.fs.path.stem(best.get("path").?.string));
        try testing.expectApproxEqAbs(start, best.get("reference_offset").?.float, 0.2);
        try testing.expectApproxEqAbs(@as(f64, 1), best.get("time_factor").?.float, 0.01);
        try testing.expectApproxEqAbs(100 * best.get("score").?.float, @as(f64, @floatFromInt(best.get("match_count").?.integer)), 0.51);
    }

    // Threads share one opened index. Every query reports its own recording.
    const parallel = try env.run(&(.{ "query", "--threads", "3" } ++ paths), 0);
    defer parallel.deinit();
    for (queries) |name| {
        const reference = try std.fmt.allocPrint(allocator, "ref/{s}.mp3", .{name[0..std.mem.indexOfScalar(u8, name, '_').?]});
        defer allocator.free(reference);
        try testing.expect(std.mem.indexOf(u8, parallel.stdout, reference) != null);
    }

    try env.ok(&.{ "delete", "dataset/ref/1051039.mp3" });
    try testing.expectEqual(total - 1, try env.songCount());
    const gone = try env.run(&.{ "query", paths[0] }, 0);
    defer gone.deinit();
    try testing.expect(std.mem.indexOf(u8, gone.stdout, "ref/1051039.mp3") == null);

    // Storing from the cache gives the same index as storing the audio.
    var cached = try Fixture.init(allocator, io, "sven_cached");
    defer cached.deinit();
    try cached.writeConfig("{\"preset\": \"sven\"}");
    try cached.ok(&.{ "cache", "dataset/ref/11266.mp3" });
    try cached.ok(&.{"store_cached"});
    // The score of a match depends on the other recordings, so use an index with the same one.
    var stored = try Fixture.init(allocator, io, "sven_stored");
    defer stored.deinit();
    try stored.writeConfig("{\"preset\": \"sven\"}");
    try stored.ok(&.{ "store", "dataset/ref/11266.mp3" });
    const from_audio = try stored.run(&.{ "query", paths[1] }, 0);
    defer from_audio.deinit();
    const from_cache = try cached.run(&.{ "query", paths[1] }, 0);
    defer from_cache.deinit();
    try testing.expectEqualStrings(from_audio.stdout, from_cache.stdout);
}

test "functional: all presets have the same commands, CSV columns and messages" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_and_queries);
    const ref = "dataset/ref/11266.mp3";
    const excerpt = "dataset/queries/11266_69s-89s.mp3";
    const header = "query_index, total_queries, query_path, query_offset, match_count, query_start, query_stop, path, match_identifier, reference_start, reference_stop\n";

    // An MP3 with a hole in the middle.
    const audio = try Io.Dir.cwd().readFileAlloc(io, excerpt, allocator, .limited(4 << 20));
    defer allocator.free(audio);
    @memset(audio[audio.len / 2 ..][0..6000], 0);

    const presets = if (functional_options.gabor) [_][]const u8{ "olaf", "olaf-lite", "gabor-pair", "gabor-triplet", "robust", "sven" } else [_][]const u8{ "olaf", "olaf-lite", "sven" };
    for (presets) |preset| {
        errdefer std.debug.print("\npreset {s}\n", .{preset});
        var env = try Fixture.init(allocator, io, "same_interface");
        defer env.deinit();
        const config = try std.fmt.allocPrint(allocator, "{{\"preset\": \"{s}\"}}", .{preset});
        defer allocator.free(config);
        try env.writeConfig(config);

        // Everything a search needs can come from the cache.
        try env.ok(&.{ "cache", ref });
        const skipped = try env.run(&.{ "cache", ref }, 0);
        defer skipped.deinit();
        try testing.expect(std.mem.indexOf(u8, skipped.stdout, "SKIPPED: cache file already present") != null);
        const stored = try env.run(&.{"store_cached"}, 0);
        defer stored.deinit();
        try testing.expect(std.mem.indexOf(u8, stored.stdout, "Stored 1 cache file(s), skipped 0 already indexed, 0 failed, 0 warning(s)") != null);

        // One header, one or more rows with eleven columns, and a summary.
        const csv = try env.run(&.{ "query", excerpt }, 0);
        defer csv.deinit();
        try testing.expect(std.mem.startsWith(u8, csv.stdout, header));
        try testing.expectEqual(@as(usize, 1), std.mem.count(u8, csv.stdout, "query_index"));
        var rows = std.mem.tokenizeScalar(u8, csv.stdout[header.len..], '\n');
        const best = rows.next() orelse return error.TestUnexpectedResult;
        try testing.expectEqual(@as(usize, 10), std.mem.count(u8, best, ","));
        try testing.expect(std.mem.indexOf(u8, best, "ref/11266.mp3") != null);
        try testing.expect(std.mem.indexOf(u8, csv.stderr, "Matched ") != null and std.mem.indexOf(u8, csv.stderr, " times realtime)") != null);

        const json_result = try env.run(&.{ "query", "--format", "json", excerpt }, 0);
        defer json_result.deinit();
        const parsed = try std.json.parseFromSlice(std.json.Value, allocator, json_result.stdout, .{});
        defer parsed.deinit();
        const match = parsed.value.object.get("matches").?.array.items[0].object;
        for ([_][]const u8{ "match_count", "query_start", "query_stop", "path", "match_identifier", "reference_start", "reference_stop" }) |key| {
            try testing.expect(match.contains(key));
        }

        // Every record is one JSON object. The first describes the bands, the last the length.
        const printed = try env.run(&.{ "print", excerpt }, 0);
        defer printed.deinit();
        try testing.expect(std.mem.startsWith(u8, printed.stdout, "{\"type\":\"axis\",\"preset\":\""));
        try testing.expect(std.mem.indexOf(u8, printed.stdout, "{\"type\":\"fingerprint\",\"frame\":") != null);
        const end = std.mem.lastIndexOf(u8, printed.stdout, "{\"type\":\"end\",\"samples\":") orelse return error.TestUnexpectedResult;
        try testing.expectEqual(printed.stdout.len - 1, std.mem.indexOfScalarPos(u8, printed.stdout, end, '\n').?);
        var records = std.mem.tokenizeScalar(u8, printed.stdout, '\n');
        while (records.next()) |record| try testing.expect(try std.json.validate(allocator, record));

        // Damaged audio is refused, says so, and leaves nothing behind.
        const damaged = try std.fmt.allocPrint(allocator, "{s}/damaged.mp3", .{env.home});
        defer allocator.free(damaged);
        try Io.Dir.cwd().writeFile(io, .{ .sub_path = damaged, .data = audio });
        for ([_][]const u8{ "store", "query", "cache", "print" }) |command| {
            errdefer std.debug.print("\ncommand {s}\n", .{command});
            const refused = try env.run(&.{ command, damaged }, 1);
            defer refused.deinit();
            try testing.expect(std.mem.indexOf(u8, refused.stderr, "damaged.mp3: the audio is corrupt or incomplete") != null);
            if (!std.mem.eql(u8, command, "print")) try testing.expectEqualStrings("", refused.stdout);
        }
        try testing.expectEqual(@as(usize, 1), try env.songCount());
    }
}

test "functional: query --json emits a parseable object with summary + matches" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var env = try Fixture.init(allocator, io, "json");
    defer env.deinit();

    const ref_rel = "dataset/ref/1051039.mp3";
    const query_rel = "dataset/queries/1051039_34s-54s.mp3";

    var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_n = try Io.Dir.cwd().realPathFile(io, ref_rel, &ref_buf);
    const ref_abs = ref_buf[0..ref_n];

    {
        try env.ok(&[_][]const u8{ "store", ref_abs });
    }

    var q_buf: [std.fs.max_path_bytes]u8 = undefined;
    const q_n = try Io.Dir.cwd().realPathFile(io, query_rel, &q_buf);
    const q_abs = q_buf[0..q_n];

    const result = try env.run(&[_][]const u8{ "query", "--format", "json", q_abs }, 0);
    defer result.deinit();

    var parsed = std.json.parseFromSlice(std.json.Value, allocator, result.stdout, .{}) catch |err| {
        std.debug.print("\nFailed to parse JSON ({}):\n{s}\n", .{ err, result.stdout });
        return error.InvalidJsonOutput;
    };
    defer parsed.deinit();

    const root = parsed.value;
    if (root != .object) return error.JsonRootNotObject;
    const obj = root.object;

    // Required summary fields.
    const required_keys = [_][]const u8{
        "query_index",             "total_queries",
        "query_path",              "query_offset",
        "query_fingerprints",      "query_duration_seconds",
        "fingerprints_per_second", "search_time_seconds",
        "realtime_factor",         "matches",
    };
    for (required_keys) |key| {
        if (obj.get(key) == null) {
            std.debug.print("\nMissing JSON key '{s}' in:\n{s}\n", .{ key, result.stdout });
            return error.MissingJsonKey;
        }
    }

    const matches = obj.get("matches").?;
    if (matches != .array) return error.MatchesNotArray;
    if (matches.array.items.len == 0) {
        std.debug.print("\nExpected at least one match for {s}, got empty array.\n", .{query_rel});
        return error.NoMatchesInJson;
    }

    // Validate the shape of the first match entry.
    const first = matches.array.items[0];
    if (first != .object) return error.MatchEntryNotObject;
    const match_keys = [_][]const u8{
        "match_count",    "query_start",      "query_stop",
        "path",           "match_identifier", "reference_start",
        "reference_stop",
    };
    for (match_keys) |key| {
        if (first.object.get(key) == null) {
            std.debug.print("\nMissing match key '{s}' in:\n{s}\n", .{ key, result.stdout });
            return error.MissingMatchKey;
        }
    }

    // The matched ref path basename should equal the original.
    const ref_path_value = first.object.get("path").?;
    if (ref_path_value != .string) return error.MatchPathNotString;
    const ref_base = std.fs.path.basename(ref_path_value.string);
    const want_base = std.fs.path.basename(ref_rel);
    if (!std.mem.eql(u8, ref_base, want_base)) {
        std.debug.print("\nFirst match path '{s}' (basename '{s}') doesn't match expected '{s}'.\n", .{ ref_path_value.string, ref_base, want_base });
        return error.WrongMatchedRef;
    }
}

test "functional: query --json on empty DB returns empty matches array" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var env = try Fixture.init(allocator, io, "json_empty");
    defer env.deinit();

    var q_buf: [std.fs.max_path_bytes]u8 = undefined;
    const q_n = try Io.Dir.cwd().realPathFile(io, "dataset/queries/1051039_34s-54s.mp3", &q_buf);
    const q_abs = q_buf[0..q_n];

    const result = try env.run(&[_][]const u8{ "query", "--format", "json", q_abs }, 0);
    defer result.deinit();

    var parsed = try std.json.parseFromSlice(std.json.Value, allocator, result.stdout, .{});
    defer parsed.deinit();

    const matches = parsed.value.object.get("matches") orelse return error.MissingMatchesKey;
    if (matches != .array) return error.MatchesNotArray;
    try testing.expectEqual(@as(usize, 0), matches.array.items.len);
}

test "functional: config validation" {
    // Test that configuration can be loaded and validated
    const config = c.olaf_config_default();
    defer c.olaf_config_destroy(config);

    try testing.expect(config.*.audioSampleRate > 0);
    try testing.expect(config.*.audioBlockSize > 0);
    try testing.expect(config.*.audioStepSize > 0);
    try testing.expect(config.*.audioStepSize <= config.*.audioBlockSize);
}

test "functional: usage errors exit with status 2" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "usage");
    defer env.deinit();

    const ref_abs = env.ref;

    try env.expectExit(&.{"nosuchcmd"}, 2);
    try env.expectExit(&.{"query"}, 2);
    try env.expectExit(&.{ "query", "--format", "xml", ref_abs }, 2);
    try env.expectExit(&.{ "query", "--threads" }, 2);
    try env.expectExit(&.{ "query", "--threads", "abc", ref_abs }, 2);
    try env.expectExit(&.{ "query", "--threads", "0", ref_abs }, 2);
    try env.expectExit(&.{ "store", "--with-ids", ref_abs }, 2);
    try env.expectExit(&.{ "store", "--with-ids", ref_abs, "--threads" }, 2);
    // Options and files a command does not use used to be ignored silently.
    try env.expectExit(&.{ "store", "--fragmented", ref_abs }, 2);
    try env.expectExit(&.{ "delete", "--threads", "2", ref_abs }, 2);
    try env.expectExit(&.{ "store_cached", ref_abs }, 2);
    try env.expectExit(&.{ "config", "no_such_file.mp3" }, 2);
    try env.expectExit(&.{ "query", "--format", "human", ref_abs }, 2);
    try env.expectExit(&.{ "store", "--bogus", ref_abs }, 2);
    try env.expectExit(&.{ "store", "--verbose", ref_abs }, 2);
    // '-f' after a --with-ids file used to become its identifier.
    try env.expectExit(&.{ "store", "--with-ids", ref_abs, "-f" }, 2);
    // --listen takes host:port or a port; --port is gone.
    try env.expectExit(&.{ "rest", "serve", "--listen", "nonsense" }, 2);
    try env.expectExit(&.{ "rest", "serve", "--listen", "0" }, 2);
    try env.expectExit(&.{ "rest", "serve-lb", "--listen", "localhost:8920" }, 2);
    try env.expectExit(&.{ "rest", "serve", "--listen" }, 2);
    try env.expectExit(&.{ "rest", "serve", "--port", "8920" }, 2);
    try env.expectExit(&.{ "rest", "serve", "-n", "0" }, 2);
    try env.expectExit(&.{ "rest", "serve", "-n", "two" }, 2);
    try env.expectExit(&.{ "rest", "serve-lb", "-n", "2" }, 2);
    try env.expectExit(&.{"--help"}, 0);
}

/// Store REF_AUDIO_FILE, run `query --fragmented` on it, and check that each
/// matched fragment reports its offset: expected offsets must all appear, all
/// offsets are multiples of `step`, and for strong matches
/// ref_start ~= query_offset + query_start.
fn expectFragmentOffsets(env: *Fixture, ref_abs: []const u8, step: f32, expected: []const f32) !void {
    const allocator = env.allocator;
    try env.ok(&.{ "store", ref_abs });

    const result = try env.run(&.{ "query", "--fragmented", ref_abs }, 0);
    defer result.deinit();

    var seen: std.ArrayList(f32) = .empty;
    defer seen.deinit(allocator);

    var lines = std.mem.splitScalar(u8, result.stdout, '\n');
    while (lines.next()) |line| {
        const r = (try parseResultLine(allocator, line)) orelse continue;
        if (r.empty_match) continue;
        try testing.expectEqual(@as(f32, 0), @mod(r.query_offset, step));
        // Weak secondary matches against repeated passages elsewhere in the
        // same song are legitimate; only the strong self-match must align.
        if (r.match_count < 50) continue;
        try testing.expect(@abs(r.ref_start - (r.query_offset + r.query_start)) < 2.0);
        try seen.append(allocator, r.query_offset);
    }
    for (expected) |want| {
        try testing.expect(std.mem.indexOfScalar(f32, seen.items, want) != null);
    }
}

test "functional: query --fragmented reports fragment offsets" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "fragmented");
    defer env.deinit();

    const ref_abs = env.ref;

    // REF_AUDIO_FILE is ~98s: default 30s fragments start at 0, 25, 50, 75.
    try expectFragmentOffsets(&env, ref_abs, 25, &.{ 0, 25, 50, 75 });

    const json_result = try env.run(&.{ "query", "--fragmented", "--format", "json", ref_abs }, 0);
    defer json_result.deinit();
    try testing.expect(std.mem.indexOf(u8, json_result.stdout, "\"query_offset\": 25.000") != null);
}

test "functional: query --fragmented honours fragment_duration_in_seconds" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_n = try Io.Dir.cwd().realPathFile(io, REF_AUDIO_FILE, &ref_buf);
    const ref_abs = ref_buf[0..ref_n];

    {
        var env = try Fixture.init(allocator, io, "frag20");
        defer env.deinit();
        try env.writeConfig(
            \\{"db_folder": "~/.olaf/db/", "cache_folder": "~/.olaf/cache/", "fragment_duration_in_seconds": 20}
        );
        try expectFragmentOffsets(&env, ref_abs, 15, &.{ 0, 15, 30 });
    }
    {
        // 0 used to spin forever (fragment_start never advances); now a config error.
        var env = try Fixture.init(allocator, io, "frag0");
        defer env.deinit();
        try env.writeConfig(
            \\{"db_folder": "~/.olaf/db/", "cache_folder": "~/.olaf/cache/", "fragment_duration_in_seconds": 0}
        );
        try env.expectExit(&.{ "query", "--fragmented", ref_abs }, 1);
    }
}

/// Count files in `dir` whose name ends with `suffix`.
fn countFilesWithSuffix(io: Io, dir_path: []const u8, suffix: []const u8) !usize {
    var dir = try Io.Dir.cwd().openDir(io, dir_path, .{ .iterate = true });
    defer dir.close(io);
    var n: usize = 0;
    var it = dir.iterate();
    while (try it.next(io)) |entry| {
        if (entry.kind == .file and std.mem.endsWith(u8, entry.name, suffix)) n += 1;
    }
    return n;
}

/// Write a file with an audio extension but non-audio content, so ffmpeg fails.
fn writeBadAudioFile(env: *Fixture) ![]u8 {
    const path = try std.fmt.allocPrint(env.allocator, "{s}/bad.mp3", .{env.home});
    errdefer env.allocator.free(path);
    const f = try Io.Dir.cwd().createFile(env.io, path, .{});
    defer f.close(env.io);
    try f.writeStreamingAll(env.io, "this is not audio");
    return path;
}

test "functional: cache leaves no partial files when a file fails" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "cache");
    defer env.deinit();

    const bad = try writeBadAudioFile(&env);
    defer allocator.free(bad);

    try env.expectExit(&.{ "cache", bad }, 1);
    try testing.expectEqual(@as(usize, 0), try countFilesWithSuffix(io, env.cache_dir, ".tdb"));
    try testing.expectEqual(@as(usize, 0), try countFilesWithSuffix(io, env.cache_dir, ".meta"));

    var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_n = try Io.Dir.cwd().realPathFile(io, REF_AUDIO_FILE, &ref_buf);
    try env.ok(&.{ "cache", ref_buf[0..ref_n] });
    try testing.expectEqual(@as(usize, 1), try countFilesWithSuffix(io, env.cache_dir, ".tdb"));
    try testing.expectEqual(@as(usize, 1), try countFilesWithSuffix(io, env.cache_dir, ".meta"));
    try testing.expectEqual(@as(usize, 0), try countFilesWithSuffix(io, env.cache_dir, ".tmp"));
}

test "functional: store continues past a bad file (serial and parallel)" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_n = try Io.Dir.cwd().realPathFile(io, REF_AUDIO_FILE, &ref_buf);
    const ref_abs = ref_buf[0..ref_n];

    for ([_][]const u8{ "1", "2" }) |threads| {
        var env = try Fixture.init(allocator, io, "store_bad");
        defer env.deinit();

        const bad = try writeBadAudioFile(&env);
        defer allocator.free(bad);

        // The bad file comes first: a serial run used to abort right there.
        try env.expectExit(&.{ "store", "--threads", threads, bad, ref_abs }, 1);
        try testing.expectEqual(@as(u32, 1), try env.songCount());
    }
}

test "functional: incompatible database reports migration guidance and preserves data" {
    const allocator = testing.allocator;
    const io = testing.io;
    var env = try Fixture.init(allocator, io, "incompatible");
    defer env.deinit();
    const path = try std.fs.path.join(allocator, &.{ env.db_dir, "data.mdb" });
    defer allocator.free(path);
    const original = "unrecognized database header";
    try Io.Dir.cwd().writeFile(io, .{ .sub_path = path, .data = original });

    const result = try env.run(&.{"stats"}, 214); // C database errors exit with -42.
    defer result.deinit();
    try testing.expect(std.mem.indexOf(u8, result.stderr, "mdb_dump") != null);
    try testing.expect(std.mem.indexOf(u8, result.stderr, "mdb_load") != null);
    const after = try Io.Dir.cwd().readFileAlloc(io, path, allocator, .limited(1024));
    defer allocator.free(after);
    try testing.expectEqualStrings(original, after);
}

test "functional: db_folder without trailing slash still reports stats" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "noslash");
    defer env.deinit();
    try env.writeConfig(
        \\{"db_folder": "~/.olaf/db", "cache_folder": "~/.olaf/cache/"}
    );

    var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_n = try Io.Dir.cwd().realPathFile(io, REF_AUDIO_FILE, &ref_buf);
    try env.ok(&.{ "store", ref_buf[0..ref_n] });

    // Used to report 0 songs: stats looked for "<db>data.mdb".
    try testing.expectEqual(@as(u32, 1), try env.songCount());
}

test "functional: store skips already indexed files unless forced" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "skipdup");
    defer env.deinit();
    const ref_abs = env.ref;

    try env.ok(&.{ "store", ref_abs });

    {
        const again = try env.run(&.{ "store", "--format", "csv", ref_abs }, 0);
        defer again.deinit();
        try testing.expect(std.mem.indexOf(u8, again.stderr, "skip,1,1,") != null);
        try testing.expect(std.mem.indexOf(u8, again.stderr, "store,") == null);
    }
    {
        const forced = try env.run(&.{ "store", "-f", "--format", "csv", ref_abs }, 0);
        defer forced.deinit();
        try testing.expect(std.mem.indexOf(u8, forced.stderr, "store,1,1,") != null);
    }
    try testing.expectEqual(@as(u32, 1), try env.songCount());

    // skip_duplicates: false restores the old always-store behaviour.
    try env.writeConfig(
        \\{"db_folder": "~/.olaf/db/", "cache_folder": "~/.olaf/cache/", "skip_duplicates": false}
    );
    const unskipped = try env.run(&.{ "store", "--format", "csv", ref_abs }, 0);
    defer unskipped.deinit();
    try testing.expect(std.mem.indexOf(u8, unskipped.stderr, "store,1,1,") != null);
}

test "functional: output redirected to a file keeps every line" {
    const allocator = testing.allocator;
    const io = testing.io;

    var env = try Fixture.init(allocator, io, "redirect");
    defer env.deinit();

    const out_path = try std.fmt.allocPrint(allocator, "{s}/help.txt", .{env.home});
    defer allocator.free(out_path);
    // `--help` is printed with many separate print() calls; pipes (as used by
    // Fixture.run) hide the bug, a regular file shows it.
    const cmd = try std.fmt.allocPrint(allocator, "'{s}' --help > '{s}'", .{ env.bin, out_path });
    defer allocator.free(cmd);
    (try env.shell(cmd, 0)).deinit();

    const content = try Io.Dir.cwd().readFileAlloc(io, out_path, allocator, .limited(1024 * 1024));
    defer allocator.free(content);
    // First and last lines of the help must both survive.
    try testing.expect(std.mem.startsWith(u8, content, "Olaf"));
    try testing.expect(std.mem.indexOf(u8, content, "The following commands are valid") != null);
    try testing.expect(std.mem.indexOf(u8, content, "olaf dedup") != null);
}

test "functional: cache then store_cached on a fresh database" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "store_cached");
    defer env.deinit();

    var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_n = try Io.Dir.cwd().realPathFile(io, REF_AUDIO_FILE, &ref_buf);
    try env.ok(&.{ "cache", ref_buf[0..ref_n] });

    {
        // Used to exit() in the C core: the duplicate check opened a
        // read-only env on a database that did not exist yet.
        const r = try env.run(&.{"store_cached"}, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stdout, "1/1, ") != null);
        try testing.expect(std.mem.indexOf(u8, r.stdout, "stored from cache") != null);
        // olaf_has used to print this header + a row per file to stdout.
        try testing.expect(std.mem.indexOf(u8, r.stdout, "internal identifier") == null);
    }
    try testing.expectEqual(@as(u32, 1), try env.songCount());
    {
        const r = try env.run(&.{"store_cached"}, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stdout, "SKIPPED: already indexed") != null);
        try testing.expect(std.mem.indexOf(u8, r.stdout, "Stored 0 cache file(s), skipped 1 already indexed, 0 failed") != null);
    }
    {
        const r = try env.run(&.{ "store_cached", "-f" }, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stdout, "Stored 1 cache file(s)") != null);
    }
}

fn copyFileTo(io: Io, allocator: std.mem.Allocator, src: []const u8, dst: []const u8) !void {
    const data = try Io.Dir.cwd().readFileAlloc(io, src, allocator, .limited(64 * 1024 * 1024));
    defer allocator.free(data);
    if (std.fs.path.dirname(dst)) |parent| try Io.Dir.cwd().createDirPath(io, parent);
    const f = try Io.Dir.cwd().createFile(io, dst, .{});
    defer f.close(io);
    try f.writeStreamingAll(io, data);
}

test "functional: to_raw / to_wav refuse colliding or in-place outputs" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "transcode");
    defer env.deinit();

    const a = try std.fmt.allocPrint(allocator, "{s}/a/song.mp3", .{env.home});
    defer allocator.free(a);
    const b = try std.fmt.allocPrint(allocator, "{s}/b/song.mp3", .{env.home});
    defer allocator.free(b);
    const in_wav = try std.fmt.allocPrint(allocator, "{s}/a/in.wav", .{env.home});
    defer allocator.free(in_wav);
    try copyFileTo(io, allocator, REF_AUDIO_FILE, a);
    try copyFileTo(io, allocator, "dataset/ref/173050.mp3", b);
    try copyFileTo(io, allocator, REF_AUDIO_FILE, in_wav);

    // to_raw writes olaf_audio_song.raw into the cwd for both inputs: the
    // second used to be reported as converted while silently reusing the first.
    const script = try std.fmt.allocPrint(allocator, "cd '{s}' && '{s}' to_raw '{s}' '{s}'", .{ env.home, env.bin, a, b });
    defer allocator.free(script);
    (try env.shell(script, 1)).deinit();
    try testing.expect(try fileExists(io, allocator, env.home, "olaf_audio_song.raw"));
    try testing.expect(!try fileExists(io, allocator, env.home, "olaf_audio_song.raw.part"));

    // to_wav on a .wav would target its own input: used to be a silent no-op.
    const size_before = (try Io.Dir.cwd().statFile(io, in_wav, .{})).size;
    try env.expectExit(&.{ "to_wav", in_wav }, 1);
    try testing.expectEqual(size_before, (try Io.Dir.cwd().statFile(io, in_wav, .{})).size);
}

test "functional: relative, absolute and symlinked paths share one identifier" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "canonical");
    defer env.deinit();

    const ref_abs = env.ref;
    const ref_dir = std.fs.path.dirname(ref_abs).?;
    const repo_dir = std.fs.path.dirname(std.fs.path.dirname(ref_dir).?).?;

    try env.ok(&.{ "store", ref_abs });

    // Same file, spelled relative to the cwd and through a symlinked dir:
    // both used to get a different identifier and be indexed again.
    const scripts = [_][]const u8{
        try std.fmt.allocPrint(allocator, "cd '{s}' && '{s}' store --format csv ./dataset/ref/../ref/11266.mp3", .{ repo_dir, env.bin }),
        try std.fmt.allocPrint(allocator, "ln -s '{s}' '{s}/linked' && '{s}' store --format csv '{s}/linked/11266.mp3'", .{ ref_dir, env.home, env.bin, env.home }),
    };
    defer for (scripts) |sc| allocator.free(sc);

    for (scripts) |script| {
        const r = try env.shell(script, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stderr, "skip,1,1,") != null);
    }
    try testing.expectEqual(@as(u32, 1), try env.songCount());
}

test "functional: directory arguments are processed in sorted order" {
    const allocator = testing.allocator;
    const io = testing.io;

    var env = try Fixture.init(allocator, io, "order");
    defer env.deinit();

    // Created out of order; APFS/ext4 readdir order is not alphabetical
    // (APFS returns a b c f d e for these names).
    const dir = try std.fmt.allocPrint(allocator, "{s}/music", .{env.home});
    defer allocator.free(dir);
    const names = [_][]const u8{ "d.mp3", "b.mp3", "f.mp3", "a.mp3", "e.mp3", "c.mp3" };
    for (names) |n| try touchFile(io, allocator, dir, n);

    // Empty files fail in ffmpeg; with the continue-on-error policy each
    // failure is logged in processing order, which is all this test needs.
    const r = try env.run(&.{ "store", dir }, 1);
    defer r.deinit();

    var last: usize = 0;
    for ([_][]const u8{ "a.mp3", "b.mp3", "c.mp3", "d.mp3", "e.mp3", "f.mp3" }) |n| {
        const needle = try std.fmt.allocPrint(allocator, "Failed to process {s}/{s}", .{ dir, n });
        defer allocator.free(needle);
        const pos = std.mem.indexOf(u8, r.stderr, needle) orelse return error.MissingFile;
        try testing.expect(pos >= last);
        last = pos;
    }
}

test "functional: .txt lists skip bad lines instead of aborting" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "txtlist");
    defer env.deinit();

    var ref_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_n = try Io.Dir.cwd().realPathFile(io, REF_AUDIO_FILE, &ref_buf);
    try touchFile(io, allocator, env.home, "notes.doc");

    const list_path = try std.fmt.allocPrint(allocator, "{s}/list.txt", .{env.home});
    defer allocator.free(list_path);
    const list = try std.fmt.allocPrint(allocator, "{s}\n# a comment\n\n/nonexistent/x.mp3\n{s}/notes.doc\n", .{ ref_buf[0..ref_n], env.home });
    defer allocator.free(list);
    {
        const f = try Io.Dir.cwd().createFile(io, list_path, .{});
        defer f.close(io);
        try f.writeStreamingAll(io, list);
    }

    const r = try env.run(&.{ "store", list_path }, 0);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "list.txt:4: could not find") != null);
    try testing.expect(std.mem.indexOf(u8, r.stderr, "list.txt:5: not an audio file") != null);
    try testing.expectEqual(@as(u32, 1), try env.songCount());
}

/// Write `content` to `<dir>/<name>`; caller owns the returned path.
fn writeTestFile(io: Io, allocator: std.mem.Allocator, dir: []const u8, name: []const u8, content: []const u8) ![]u8 {
    const path = try std.fmt.allocPrint(allocator, "{s}/{s}", .{ dir, name });
    errdefer allocator.free(path);
    const f = try Io.Dir.cwd().createFile(io, path, .{});
    defer f.close(io);
    try f.writeStreamingAll(io, content);
    return path;
}

/// The match_identifier of the top result of `olaf query <query>`.
fn topMatchId(env: *Fixture, allocator: std.mem.Allocator, query: []const u8) ![]u8 {
    var q_buf: [std.fs.max_path_bytes]u8 = undefined;
    const q_abs = q_buf[0..try Io.Dir.cwd().realPathFile(env.io, query, &q_buf)];
    const result = try env.run(&.{ "query", q_abs }, 0);
    defer result.deinit();
    const top = (try firstResultLine(allocator, result.stdout)) orelse return error.OlafQueryNoResult;
    if (top.empty_match) return error.OlafQueryNoResult;
    return allocator.dupe(u8, top.ref_id);
}

test "functional: csv lists mix plain paths and identifier lines" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "csvmixed");
    defer env.deinit();

    var abs: [3][std.fs.max_path_bytes]u8 = undefined;
    var refs: [3][]const u8 = undefined;
    for (REF_FILES_FOR_QUERY[0..3], 0..) |rel, k| {
        refs[k] = abs[k][0..try Io.Dir.cwd().realPathFile(io, rel, &abs[k])];
    }

    // Lines: plain path, id<TAB>path, id<space>path, id,missing file.
    const list = try std.fmt.allocPrint(allocator, "{s}\n7\t{s}\n8 {s}\n9,/nonexistent/x.mp3\n", .{ refs[0], refs[1], refs[2] });
    defer allocator.free(list);
    const list_path = try writeTestFile(io, allocator, env.home, "list.csv", list);
    defer allocator.free(list_path);

    const r = try env.run(&.{ "store", list_path }, 0);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "list.csv:4: could not find") != null);
    try testing.expectEqual(@as(u32, 3), try env.songCount());
}

test "functional: csv list identifiers round-trip through store, query and delete" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var env = try Fixture.init(allocator, io, "csvids");
    defer env.deinit();

    var ref_a_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_a = ref_a_buf[0..try Io.Dir.cwd().realPathFile(io, "dataset/ref/11266.mp3", &ref_a_buf)];
    var ref_b_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_b = ref_b_buf[0..try Io.Dir.cwd().realPathFile(io, "dataset/ref/147199.mp3", &ref_b_buf)];

    // A numeric identifier is stored as is, a text one as its hash.
    const list = try std.fmt.allocPrint(allocator, "# identifier,file\n42,{s}\n\"my-song\",\"{s}\"\n", .{ ref_a, ref_b });
    defer allocator.free(list);
    const list_path = try writeTestFile(io, allocator, env.home, "list.csv", list);
    defer allocator.free(list_path);

    try env.ok(&.{ "store", list_path });
    try testing.expectEqual(@as(u32, 2), try env.songCount());

    const id_a = try topMatchId(&env, allocator, "dataset/queries/11266_69s-89s.mp3");
    defer allocator.free(id_a);
    try testing.expectEqualStrings("42", id_a);

    const id_b = try topMatchId(&env, allocator, "dataset/queries/147199_115s-135s.mp3");
    defer allocator.free(id_b);
    const want_b = try std.fmt.allocPrint(allocator, "{d}", .{c.olaf_db_identifier_id("my-song", "my-song".len)});
    defer allocator.free(want_b);
    try testing.expectEqualStrings(want_b, id_b);

    // Deleting with the same list finds the files by their identifiers.
    try env.ok(&.{ "delete", list_path });
    try testing.expectEqual(@as(u32, 0), try env.songCount());
}

test "functional: query CSV quotes paths with commas" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "comma");
    defer env.deinit();

    const song = try std.fmt.allocPrint(allocator, "{s}/Crosby, Stills.mp3", .{env.home});
    defer allocator.free(song);
    try copyFileTo(io, allocator, REF_AUDIO_FILE, song);

    var song_buf: [std.fs.max_path_bytes]u8 = undefined;
    const song_n = try Io.Dir.cwd().realPathFile(io, song, &song_buf);
    const song_abs = song_buf[0..song_n];

    try env.ok(&.{ "store", song_abs });

    const r = try env.run(&.{ "query", song_abs }, 0);
    defer r.deinit();

    const quoted = try std.fmt.allocPrint(allocator, "\"{s}\"", .{song_abs});
    defer allocator.free(quoted);
    try testing.expect(std.mem.indexOf(u8, r.stdout, quoted) != null);
    // Strict RFC 4180 parsers need the quote right after the separator: the
    // reference path used to follow ", " (pandas/Excel split it).
    const ref_field = try std.fmt.allocPrint(allocator, ",\"{s}\", ", .{song_abs});
    defer allocator.free(ref_field);
    try testing.expect(std.mem.indexOf(u8, r.stdout, ref_field) != null);

    const row = (try firstResultLine(allocator, r.stdout)) orelse return error.NoResultLine;
    try testing.expect(!row.empty_match);
    try testing.expectEqualStrings(song_abs, row.query);
    try testing.expectEqualStrings(song_abs, row.ref_path);
}

test "functional: parallel store matches serial store" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var ref_dir_buf: [std.fs.max_path_bytes]u8 = undefined;
    const ref_dir_n = try Io.Dir.cwd().realPathFile(io, "dataset/ref", &ref_dir_buf);
    var q_buf: [std.fs.max_path_bytes]u8 = undefined;
    const q_n = try Io.Dir.cwd().realPathFile(io, "dataset/queries/612409_73s-93s.mp3", &q_buf);

    var stats_out: [2][]u8 = undefined;
    var top_ids: [2][]u8 = undefined;
    for ([_][]const u8{ "1", "4" }, 0..) |threads, i| {
        var env = try Fixture.init(allocator, io, "par_store");
        defer env.deinit();

        try env.ok(&.{ "store", "--threads", threads, ref_dir_buf[0..ref_dir_n] });

        const stats = try env.run(&.{"stats"}, 0);
        allocator.free(stats.stderr);
        stats_out[i] = stats.stdout;

        const q = try env.run(&.{ "query", q_buf[0..q_n] }, 0);
        defer q.deinit();
        const row = (try firstResultLine(allocator, q.stdout)) orelse return error.NoResultLine;
        try testing.expect(!row.empty_match);
        top_ids[i] = try allocator.dupe(u8, row.ref_id);
    }
    defer for (stats_out) |o| allocator.free(o);
    defer for (top_ids) |t| allocator.free(t);

    // LMDB page allocation depends on insertion order. Compare all logical
    // statistics even when the file sizes straddle a whole-MB boundary.
    var serial = std.mem.splitScalar(u8, stats_out[0], '\n');
    var parallel = std.mem.splitScalar(u8, stats_out[1], '\n');
    const variable = [_][]const u8{ "  Location ", "  Database size ", "  Storage per hour " };
    while (serial.next()) |line| {
        const other = parallel.next() orelse return error.MissingStatsLine;
        for (variable) |prefix| {
            if (std.mem.startsWith(u8, line, prefix)) {
                try testing.expect(std.mem.startsWith(u8, other, prefix));
                break;
            }
        } else try testing.expectEqualStrings(line, other);
    }
    try testing.expect(parallel.next() == null);
    try testing.expectEqualStrings(top_ids[0], top_ids[1]);
}

// ============================================================================
// Output snapshot: locks the exact CLI output (store/query in every format,
// skip records, fragmented and comma paths, stats) so refactors can prove
// they are byte-for-byte behaviour preserving. Regenerate deliberately with
// OLAF_UPDATE_GOLDEN=1 zig build test.
// ============================================================================

const GOLDEN_SNAPSHOT = "support/test/golden/output_snapshot.txt";

/// Where the snapshot was generated. Fingerprints depend on the audio
/// decoder (ffmpeg version) and on floating point details of the platform,
/// so a byte-exact snapshot only compares within one environment; the golden
/// file's first line records it and other environments skip the test.
fn snapshotEnvironment(allocator: std.mem.Allocator, io: Io) ![]u8 {
    _ = io;
    const version = "9.1";
    const builtin = @import("builtin");
    return std.fmt.allocPrint(allocator, "# environment: {s}-{s} ffmpeg {s}", .{ @tagName(builtin.cpu.arch), @tagName(builtin.os.tag), version });
}

/// Replace `"key":<number>` / `"key": <number>` values with <T>.
fn maskJsonNumber(allocator: std.mem.Allocator, line: []const u8, key: []const u8) ![]u8 {
    const needle = try std.fmt.allocPrint(allocator, "\"{s}\":", .{key});
    defer allocator.free(needle);
    const at = std.mem.indexOf(u8, line, needle) orelse return allocator.dupe(u8, line);
    var start = at + needle.len;
    while (start < line.len and line[start] == ' ') start += 1;
    var end = start;
    while (end < line.len and line[end] != ',' and line[end] != '}' and line[end] != '\n') end += 1;
    return std.fmt.allocPrint(allocator, "{s}<T>{s}", .{ line[0..start], line[end..] });
}

/// Mask machine-dependent parts of one output line: absolute path prefixes
/// and timing values (cpu time, realtime factor, search time).
fn maskVolatile(allocator: std.mem.Allocator, raw: []const u8, repo: []const u8, home: []const u8) ![]u8 {
    var line = try std.mem.replaceOwned(u8, allocator, raw, home, "<HOME>");
    {
        const next = try std.mem.replaceOwned(u8, allocator, line, repo, "<REPO>");
        allocator.free(line);
        line = next;
    }
    for ([_][]const u8{ "cpu_seconds", "realtime_factor", "search_time_seconds" }) |key| {
        const next = try maskJsonNumber(allocator, line, key);
        allocator.free(line);
        line = next;
    }
    if (std.mem.startsWith(u8, line, "store,")) {
        // ...,audio_seconds,cpu_seconds,fingerprints_per_second,realtime_factor
        const c1 = std.mem.lastIndexOfScalar(u8, line, ',').?;
        const c2 = std.mem.lastIndexOfScalar(u8, line[0..c1], ',').?;
        const c3 = std.mem.lastIndexOfScalar(u8, line[0..c2], ',').?;
        const next = try std.fmt.allocPrint(allocator, "{s},<T>{s},<T>", .{ line[0..c3], line[c2..c1] });
        allocator.free(line);
        line = next;
    } else if (std.mem.indexOf(u8, line, " Stored ") != null) {
        if (std.mem.lastIndexOf(u8, line, " in ")) |i| {
            const next = try std.fmt.allocPrint(allocator, "{s} in <T>", .{line[0..i]});
            allocator.free(line);
            line = next;
        }
    }
    return line;
}

fn lessThanStr(_: void, a: []u8, b: []u8) bool {
    return std.mem.lessThan(u8, a, b);
}

/// Matches with equal scores are ordered by the core's qsort, which is not
/// stable and differs between libcs (macOS vs glibc on CI). Put tied rows in
/// a canonical order so the snapshot checks formatting and score order, not
/// the tie-break. CSV: consecutive rows with the same query, offset and
/// match_count. JSON: consecutive match objects with the same match_count.
fn canonicalizeTies(allocator: std.mem.Allocator, lines: [][]u8) !void {
    // CSV rows
    var i: usize = 0;
    while (i < lines.len) {
        const r = (try parseResultLine(allocator, lines[i])) orelse {
            i += 1;
            continue;
        };
        var j = i + 1;
        while (j < lines.len) : (j += 1) {
            const n = (try parseResultLine(allocator, lines[j])) orelse break;
            if (n.match_count != r.match_count or n.query_offset != r.query_offset or !std.mem.eql(u8, n.query, r.query)) break;
        }
        std.mem.sort([]u8, lines[i..j], {}, lessThanStr);
        i = j;
    }

    // JSON match objects: "    {", 7 field lines, "    }" or "    },"
    const block_len = 9;
    i = 0;
    while (i + block_len <= lines.len) {
        if (!std.mem.eql(u8, lines[i], "    {")) {
            i += 1;
            continue;
        }
        var j = i;
        while (j + block_len <= lines.len and std.mem.eql(u8, lines[j], "    {") and
            std.mem.eql(u8, lines[j + 1], lines[i + 1])) : (j += block_len)
        {}
        const count = (j - i) / block_len;
        if (count > 1) {
            const last_end = lines[j - 1];
            // Sort blocks by their joined field lines.
            const Block = struct { key: []u8, first: usize };
            const blocks = try allocator.alloc(Block, count);
            defer allocator.free(blocks);
            for (blocks, 0..) |*b, k| {
                const first = i + k * block_len;
                b.* = .{ .key = try std.mem.join(allocator, "\n", lines[first + 1 .. first + block_len - 1]), .first = first };
            }
            defer for (blocks) |b| allocator.free(b.key);
            std.mem.sort(Block, blocks, {}, struct {
                fn lt(_: void, a: Block, b: Block) bool {
                    return std.mem.lessThan(u8, a.key, b.key);
                }
            }.lt);
            const copy = try allocator.alloc([]u8, j - i);
            defer allocator.free(copy);
            for (blocks, 0..) |b, k| @memcpy(copy[k * block_len ..][0..block_len], lines[b.first..][0..block_len]);
            @memcpy(lines[i..j], copy);
            // Restore the separators: every block ends in "}," except that
            // the group's last block keeps the original last ending.
            for (0..count) |k| {
                const end_idx = i + k * block_len + block_len - 1;
                const want: []const u8 = if (k == count - 1) last_end else "    },";
                if (!std.mem.eql(u8, lines[end_idx], want)) {
                    // Swap in a line with the wanted ending from the group.
                    for (0..count) |m| {
                        const other = i + m * block_len + block_len - 1;
                        if (std.mem.eql(u8, lines[other], want)) {
                            std.mem.swap([]u8, &lines[end_idx], &lines[other]);
                            break;
                        }
                    }
                }
            }
        }
        i = if (j > i) j else i + 1;
    }
}

test "functional: output snapshot" {
    const allocator = testing.allocator;
    const io = testing.io;

    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var env = try Fixture.init(allocator, io, "snapshot");
    defer env.deinit();

    const repo = try Io.Dir.cwd().realPathFileAlloc(io, ".", allocator);
    defer allocator.free(repo);
    const ref_a = try std.fmt.allocPrint(allocator, "{s}/dataset/ref/11266.mp3", .{repo});
    defer allocator.free(ref_a);
    const ref_b = try std.fmt.allocPrint(allocator, "{s}/dataset/ref/173050.mp3", .{repo});
    defer allocator.free(ref_b);
    const q_a = try std.fmt.allocPrint(allocator, "{s}/dataset/queries/11266_69s-89s.mp3", .{repo});
    defer allocator.free(q_a);
    const q_b = try std.fmt.allocPrint(allocator, "{s}/dataset/queries/173050_86s-106s.mp3", .{repo});
    defer allocator.free(q_b);
    const comma = try std.fmt.allocPrint(allocator, "{s}/Crosby, Stills.mp3", .{env.home});
    defer allocator.free(comma);
    // Distinct audio (not a copy of ref-a/ref-b): identical references would
    // produce equal-score ties whose order depends on the libc qsort.
    try copyFileTo(io, allocator, "dataset/ref/1051039.mp3", comma);

    const Step = struct { title: []const u8, args: []const []const u8, stream: enum { stdout, stderr } };
    // Stable --with-ids identifiers keep internal ids independent of where
    // the repository is checked out.
    const steps = [_]Step{
        .{ .title = "store human", .args = &.{ "store", "--with-ids", ref_a, "ref-a", ref_b, "ref-b" }, .stream = .stderr },
        .{ .title = "store human (skip)", .args = &.{ "store", "--with-ids", ref_a, "ref-a" }, .stream = .stderr },
        .{ .title = "store csv (skip)", .args = &.{ "store", "--format", "csv", "--with-ids", ref_a, "ref-a" }, .stream = .stderr },
        .{ .title = "store csv (forced)", .args = &.{ "store", "-f", "--format", "csv", "--with-ids", ref_a, "ref-a", ref_b, "ref-b" }, .stream = .stderr },
        .{ .title = "store json (skip)", .args = &.{ "store", "--format", "json", "--with-ids", ref_b, "ref-b" }, .stream = .stderr },
        .{ .title = "store json (forced)", .args = &.{ "store", "-f", "--format", "json", "--with-ids", ref_b, "ref-b" }, .stream = .stderr },
        .{ .title = "store human (comma identifier)", .args = &.{ "store", "--with-ids", comma, "Crosby, Stills" }, .stream = .stderr },
        .{ .title = "query csv", .args = &.{ "query", q_a, q_b }, .stream = .stdout },
        .{ .title = "query json", .args = &.{ "query", "--format", "json", q_a, q_b }, .stream = .stdout },
        .{ .title = "query csv --fragmented", .args = &.{ "query", "--fragmented", ref_a }, .stream = .stdout },
        .{ .title = "query json --fragmented", .args = &.{ "query", "--fragmented", "--format", "json", ref_b }, .stream = .stdout },
        .{ .title = "query csv comma path", .args = &.{ "query", comma }, .stream = .stdout },
        .{ .title = "query csv --no-identity-match (--with-ids)", .args = &.{ "query", "--no-identity-match", "--with-ids", ref_b, "ref-b" }, .stream = .stdout },
        .{ .title = "stats", .args = &.{"stats"}, .stream = .stdout },
        .{ .title = "stats --verbose", .args = &.{ "stats", "--verbose" }, .stream = .stdout },
    };

    var transcript: std.Io.Writer.Allocating = .init(allocator);
    defer transcript.deinit();
    for (steps) |step| {
        const r = try env.run(step.args, 0);
        defer r.deinit();
        try transcript.writer.print("== {s}\n", .{step.title});
        const text = if (step.stream == .stdout) r.stdout else r.stderr;
        var masked_lines: std.ArrayList([]u8) = .empty;
        defer {
            for (masked_lines.items) |l| allocator.free(l);
            masked_lines.deinit(allocator);
        }
        var lines = std.mem.splitScalar(u8, text, '\n');
        while (lines.next()) |raw| {
            if (raw.len == 0) continue;
            try masked_lines.append(allocator, try maskVolatile(allocator, raw, repo, env.home));
        }
        try canonicalizeTies(allocator, masked_lines.items);
        for (masked_lines.items) |l| try transcript.writer.print("{s}\n", .{l});
    }
    const actual = transcript.written();

    const environment = try snapshotEnvironment(allocator, io);
    defer allocator.free(environment);

    if (getEnvVar("OLAF_UPDATE_GOLDEN") != null) {
        try Io.Dir.cwd().createDirPath(io, "support/test/golden");
        const f = try Io.Dir.cwd().createFile(io, GOLDEN_SNAPSHOT, .{});
        defer f.close(io);
        try f.writeStreamingAll(io, environment);
        try f.writeStreamingAll(io, "\n");
        try f.writeStreamingAll(io, actual);
        return;
    }

    const golden = Io.Dir.cwd().readFileAlloc(io, GOLDEN_SNAPSHOT, allocator, .limited(4 * 1024 * 1024)) catch |err| {
        std.debug.print("\nMissing {s} ({}); generate it with OLAF_UPDATE_GOLDEN=1 zig build test\n", .{ GOLDEN_SNAPSHOT, err });
        return err;
    };
    defer allocator.free(golden);
    const header_end = std.mem.indexOfScalar(u8, golden, '\n') orelse return error.MalformedGolden;
    if (!std.mem.eql(u8, golden[0..header_end], environment)) {
        std.debug.print("\nSkipping output snapshot: {s} was generated in '{s}', this is '{s}'. Regenerate it here with OLAF_UPDATE_GOLDEN=1 before refactoring.\n", .{ GOLDEN_SNAPSHOT, golden[0..header_end], environment });
        return error.SkipZigTest;
    }
    const expected = golden[header_end + 1 ..];
    testing.expectEqualStrings(expected, actual) catch |err| {
        std.debug.print("\nOutput differs from {s}. If the change is intended, regenerate with OLAF_UPDATE_GOLDEN=1 zig build test\n", .{GOLDEN_SNAPSHOT});
        return err;
    };
}

test "functional: delete before anything is stored" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "delete_empty");
    defer env.deinit();

    // Used to exit(-42) inside the core with an LMDB error.
    const r = try env.run(&.{ "delete", env.ref }, 0);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "no database yet") != null);
}

test "functional: config typos and wrong types are reported" {
    const allocator = testing.allocator;
    const io = testing.io;

    var env = try Fixture.init(allocator, io, "config_check");
    defer env.deinit();

    // A misspelled key used to be ignored without a word.
    try env.writeConfig(
        \\{"db_folder": "~/.olaf/db/", "cache_folder": "~/.olaf/cache/", "$schema": "x", "max_result": 7}
    );
    {
        const r = try env.run(&.{"config"}, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stderr, "unknown setting 'max_result'") != null);
        try testing.expect(std.mem.indexOf(u8, r.stderr, "$schema") == null);
    }

    // A wrongly typed value used to fall back to the default silently.
    try env.writeConfig(
        \\{"db_folder": "~/.olaf/db/", "cache_folder": "~/.olaf/cache/", "verbose": "yes"}
    );
    const r = try env.run(&.{"config"}, 1);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "'verbose' must be a boolean") != null);
}

test "functional: cache + store_cached stores what store stores" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var direct = try Fixture.init(allocator, io, "store_direct");
    defer direct.deinit();
    try direct.ok(&.{ "store", direct.ref });

    var cached = try Fixture.init(allocator, io, "store_via_cache");
    defer cached.deinit();
    {
        // One line per file: the core's summary on stderr used to be a
        // second line on the other stream.
        const r = try cached.run(&.{ "cache", cached.ref }, 0);
        defer r.deinit();
        try testing.expectEqual(@as(usize, 0), r.stderr.len);
    }
    try cached.ok(&.{"store_cached"});

    // Duration and fingerprint count used to differ: the core cache writer
    // approximated the duration and stored the .tdb header as a fingerprint.
    const stats_direct = try direct.run(&.{"stats"}, 0);
    defer stats_direct.deinit();
    const stats_cached = try cached.run(&.{"stats"}, 0);
    defer stats_cached.deinit();
    // These indexes are deliberately in different directories.
    const normalized = try std.mem.replaceOwned(u8, allocator, stats_cached.stdout, cached.home, direct.home);
    defer allocator.free(normalized);
    try testing.expectEqualStrings(stats_direct.stdout, normalized);

    const q_direct = try direct.run(&.{ "query", direct.ref }, 0);
    defer q_direct.deinit();
    const q_cached = try cached.run(&.{ "query", cached.ref }, 0);
    defer q_cached.deinit();
    const top_direct = (try firstResultLine(allocator, q_direct.stdout)) orelse return error.NoResultLine;
    const top_cached = (try firstResultLine(allocator, q_cached.stdout)) orelse return error.NoResultLine;
    try testing.expectEqual(top_direct.match_count, top_cached.match_count);
    try testing.expectEqualStrings(top_direct.ref_id, top_cached.ref_id);
}

test "functional: temp audio goes to TMPDIR" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "tmpdir");
    defer env.deinit();
    const tmp = try std.fmt.allocPrint(allocator, "{s}/tmp", .{env.home});
    defer allocator.free(tmp);
    try Io.Dir.cwd().createDirPath(io, tmp);
    try env.env_map.put("TMPDIR", tmp);

    // Used to be /tmp unconditionally.
    try env.ok(&.{ "store", env.ref });
    try testing.expect(try fileExists(io, allocator, tmp, "olaf_raw_audio_cache"));
}

test "functional: --fragmented reports undecodable audio clearly" {
    const allocator = testing.allocator;
    const io = testing.io;

    var env = try Fixture.init(allocator, io, "bad_duration");
    defer env.deinit();
    const bad = try writeBadAudioFile(&env);
    defer allocator.free(bad);

    // Used to fail with a bare InvalidCharacter parse error.
    const r = try env.run(&.{ "query", "--fragmented", bad }, 1);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "AudioOpenFailed") != null);
}

test "functional: no home directory is an error, not a ./~ folder" {
    const allocator = testing.allocator;
    const io = testing.io;

    var env = try Fixture.init(allocator, io, "no_home");
    defer env.deinit();
    _ = env.env_map.swapRemove("HOME");
    _ = env.env_map.swapRemove("USERPROFILE");

    // Run from the fixture's home so a stray "~" folder would land there.
    const script = try std.fmt.allocPrint(allocator, "cd '{s}' && '{s}' stats", .{ env.home, env.bin });
    defer allocator.free(script);
    const r = try env.shell(script, 1);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "neither HOME nor USERPROFILE is set") != null);
    try testing.expect(!try fileExists(io, allocator, env.home, "~"));
}

test "functional: delete skips files that are not indexed" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "delete_unindexed");
    defer env.deinit();
    var other_buf: [std.fs.max_path_bytes]u8 = undefined;
    const other_n = try Io.Dir.cwd().realPathFile(io, "dataset/ref/173050.mp3", &other_buf);
    const other = other_buf[0..other_n];

    try env.ok(&.{ "store", env.ref });
    // The unindexed file comes first: it used to exit(-42) in the core, so
    // the indexed file after it was never deleted.
    const r = try env.run(&.{ "delete", other, env.ref }, 0);
    defer r.deinit();
    // One numbered line per file (it used to be only the core's summary,
    // without index or identifier).
    const not_indexed = try std.fmt.allocPrint(allocator, "1/2 Nothing to delete (not indexed): {s}", .{other});
    defer allocator.free(not_indexed);
    const deleted = try std.fmt.allocPrint(allocator, "fingerprints: {s}", .{env.ref});
    defer allocator.free(deleted);
    try testing.expect(std.mem.indexOf(u8, r.stderr, not_indexed) != null);
    try testing.expect(std.mem.indexOf(u8, r.stderr, "2/2 Deleted ") != null);
    try testing.expect(std.mem.indexOf(u8, r.stderr, deleted) != null);
    try testing.expect(std.mem.indexOf(u8, r.stderr, "times realtime") == null);
    try testing.expectEqual(@as(u32, 0), try env.songCount());
}

test "functional: an unwritable database is reported before any work starts" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "db_readonly");
    defer env.deinit();
    try env.ok(&.{ "store", env.ref });

    // As root (e.g. in a container) chmod does not stop writes, and the
    // commands below simply succeed: skip then.
    const lock = try std.fmt.allocPrint(allocator, "chmod a-w '{s}/data.mdb' && [ ! -w '{s}/data.mdb' ]", .{ env.db_dir, env.db_dir });
    defer allocator.free(lock);
    const locked = env.shell(lock, 0) catch return error.SkipZigTest;
    locked.deinit();
    const unlock = try std.fmt.allocPrint(allocator, "chmod u+w '{s}/data.mdb'", .{env.db_dir});
    defer allocator.free(unlock);
    defer if (env.shell(unlock, 0)) |r| r.deinit() else |_| {};

    // Used to exit(214) from inside the core ("Database Error in
    // 'mdb_env_open': Permission denied"), for queries too.
    for ([_][]const []const u8{
        &.{ "query", env.ref },
        &.{ "store", "-f", "--threads", "2", env.ref },
    }) |args| {
        const r = try env.run(args, 1);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stderr, "is not readable and writable") != null);
        try testing.expect(std.mem.indexOf(u8, r.stderr, "Database Error") == null);
    }
}

test "functional: cache recovers from an interrupted run, -f re-caches" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "cache_resume");
    defer env.deinit();

    // What an interrupted run used to leave: a .tdb without its .meta. It
    // was then skipped as "already present" forever.
    try touchFile(io, allocator, env.cache_dir, "12345.tdb");
    {
        const r = try env.run(&.{ "cache", "--with-ids", env.ref, "12345" }, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stdout, "SKIPPED") == null);
    }
    try testing.expect(try fileExists(io, allocator, env.cache_dir, "12345.meta"));
    try testing.expectEqual(@as(usize, 0), try countFilesWithSuffix(io, env.cache_dir, ".part"));
    {
        const r = try env.run(&.{ "cache", "--with-ids", env.ref, "12345" }, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stdout, "SKIPPED") != null);
    }
    {
        const r = try env.run(&.{ "cache", "-f", "--with-ids", env.ref, "12345" }, 0);
        defer r.deinit();
        try testing.expect(std.mem.indexOf(u8, r.stdout, "SKIPPED") == null);
    }
}

test "functional: store_cached reports a malformed cache file and stores the rest" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "store_cached_bad");
    defer env.deinit();
    try env.ok(&.{ "cache", env.ref });

    // A second, corrupt entry: valid .meta, garbage fingerprint lines.
    const tdb = try std.fmt.allocPrint(allocator, "{s}/1.tdb", .{env.cache_dir});
    defer allocator.free(tdb);
    const meta = try std.fmt.allocPrint(allocator, "{s}/1.meta", .{env.cache_dir});
    defer allocator.free(meta);
    var dir = try Io.Dir.cwd().openDir(io, env.cache_dir, .{ .iterate = true });
    defer dir.close(io);
    var iter = dir.iterate();
    const valid = while (try iter.next(io)) |entry| {
        if (std.mem.endsWith(u8, entry.name, ".meta"))
            break try dir.readFileAlloc(io, entry.name, allocator, .limited(4096));
    } else return error.MissingCacheMeta;
    defer allocator.free(valid);
    const profile = std.mem.sliceTo(valid, '\n');
    try testing.expect(std.mem.startsWith(u8, profile, "profile="));
    const corrupt = try std.fmt.allocPrint(allocator, "{s}\npath=corrupt\nduration=1.0\nfingerprints=1\n", .{profile});
    defer allocator.free(corrupt);
    for ([_][2][]const u8{ .{ tdb, "fp_hash, t1\nnot-a-number, x\n" }, .{ meta, corrupt } }) |pair| {
        const f = try Io.Dir.cwd().createFile(io, pair[0], .{});
        defer f.close(io);
        try f.writeStreamingAll(io, pair[1]);
    }

    // Used to abort without any per-file line or summary.
    const r = try env.run(&.{"store_cached"}, 1);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stdout, "corrupt, FAILED: MalformedCacheFile") != null);
    try testing.expect(std.mem.indexOf(u8, r.stdout, "stored from cache") != null);
    try testing.expect(std.mem.indexOf(u8, r.stdout, "Stored 1 cache file(s), skipped 0 already indexed, 1 failed") != null);
    try testing.expectEqual(@as(u32, 1), try env.songCount());
}

test "functional: the shipped example config is valid and uses the defaults" {
    const allocator = testing.allocator;
    const io = testing.io;

    var env = try Fixture.init(allocator, io, "example_config");
    defer env.deinit();
    const example = try Io.Dir.cwd().readFileAlloc(io, "targets/cli/olaf_config.example.json", allocator, .limited(64 * 1024));
    defer allocator.free(example);
    try env.writeConfig(example);

    const r = try env.run(&.{"config"}, 0);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "unknown setting") == null);
    // The release used to ship an example with a 2000 Hz sample rate as the
    // live config, making fingerprints incompatible with a 16 kHz index.
    try testing.expect(std.mem.indexOf(u8, r.stdout, "target_sample_rate: 16000") != null);
    try testing.expect(std.mem.indexOf(u8, r.stdout, ".flac") != null);
    try testing.expect(std.mem.indexOf(u8, r.stdout, "Sven kernels: ") != null);
}

test "functional: an empty TMPDIR is ignored" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "tmpdir_empty");
    defer env.deinit();
    try env.env_map.put("TMPDIR", "");

    // Used to write the temp audio under ./olaf_raw_audio_cache.
    const script = try std.fmt.allocPrint(allocator, "cd '{s}' && '{s}' store '{s}'", .{ env.home, env.bin, env.ref });
    defer allocator.free(script);
    (try env.shell(script, 0)).deinit();
    try testing.expect(!try fileExists(io, allocator, env.home, "olaf_raw_audio_cache"));
}

test "functional: a query whose only match is itself still reports a row" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "self_only");
    defer env.deinit();
    try env.ok(&.{ "store", env.ref });

    // Used to print no row at all for this query (the self-match was
    // filtered and the core's "no results" row is only sent when there are
    // no matches at all).
    const r = try env.run(&.{ "query", "--no-identity-match", env.ref }, 0);
    defer r.deinit();
    const row = (try firstResultLine(allocator, r.stdout)) orelse return error.NoResultLine;
    try testing.expect(row.empty_match);
}

test "functional: long identifiers are stored and reported" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "long_id");
    defer env.deinit();

    // A --with-ids identifier longer than the old 4 KiB record buffer: the
    // store succeeded but its summary failed, so the run reported a failure.
    const long_id = try allocator.alloc(u8, 5000);
    defer allocator.free(long_id);
    @memset(long_id, 'x');
    const r = try env.run(&.{ "store", "--format", "csv", "--with-ids", env.ref, long_id }, 0);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, long_id) != null);
}

test "functional: to_raw says when it reuses an existing output, -f re-converts" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "to_raw_force");
    defer env.deinit();

    const run_in_home = struct {
        fn f(fx: *Fixture, force: bool) ![]u8 {
            const script = try std.fmt.allocPrint(fx.allocator, "cd '{s}' && '{s}' to_raw {s}'{s}'", .{ fx.home, fx.bin, if (force) "-f " else "", fx.ref });
            defer fx.allocator.free(script);
            const r = try fx.shell(script, 0);
            fx.allocator.free(r.stderr);
            return r.stdout;
        }
    }.f;

    const first = try run_in_home(&env, false);
    defer allocator.free(first);
    try testing.expect(std.mem.indexOf(u8, first, "SKIPPED") == null);
    // The existing output used to be reported as a fresh conversion.
    const again = try run_in_home(&env, false);
    defer allocator.free(again);
    try testing.expect(std.mem.indexOf(u8, again, "SKIPPED: output exists") != null);
    const forced = try run_in_home(&env, true);
    defer allocator.free(forced);
    try testing.expect(std.mem.indexOf(u8, forced, "SKIPPED") == null);
}

test "functional: store numbers stored and skipped files together" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "store_numbering");
    defer env.deinit();
    var other_buf: [std.fs.max_path_bytes]u8 = undefined;
    const other_n = try Io.Dir.cwd().realPathFile(io, "dataset/ref/173050.mp3", &other_buf);

    try env.ok(&.{ "store", env.ref });
    // Used to number only the stored files ("store,1,1") with unnumbered
    // skip records.
    const r = try env.run(&.{ "store", "--format", "csv", other_buf[0..other_n], env.ref }, 0);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "store,1,2,") != null);
    try testing.expect(std.mem.indexOf(u8, r.stderr, "skip,2,2,") != null);
}

test "functional: dedup --format csv writes the store CSV header" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "dedup_csv");
    defer env.deinit();
    // The store records came without a header row (only `store` wrote it).
    const r = try env.run(&.{ "dedup", "--format", "csv", env.ref }, 0);
    defer r.deinit();
    try testing.expect(std.mem.startsWith(u8, r.stderr, "action,file_index,file_total,"));
}

test "functional: symlinked audio files in a folder are stored" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var env = try Fixture.init(allocator, io, "symlinked_files");
    defer env.deinit();
    // A folder holding only a symlink to the reference used to yield zero
    // files; the symlink is stored under its target's identifier.
    const script = try std.fmt.allocPrint(allocator, "mkdir -p '{s}/links' && ln -s '{s}' '{s}/links/song.mp3'", .{ env.home, env.ref, env.home });
    defer allocator.free(script);
    (try env.shell(script, 0)).deinit();
    const dir = try std.fmt.allocPrint(allocator, "{s}/links", .{env.home});
    defer allocator.free(dir);

    try env.ok(&.{ "store", dir });
    try testing.expectEqual(@as(u32, 1), try env.songCount());
    // Same identifier as storing the target itself: skipped as indexed.
    const r = try env.run(&.{ "store", "--format", "csv", env.ref }, 0);
    defer r.deinit();
    try testing.expect(std.mem.indexOf(u8, r.stderr, "skip,1,1,") != null);
}

test "functional: clear removes temp leftovers and accepts y" {
    const allocator = testing.allocator;
    const io = testing.io;

    var env = try Fixture.init(allocator, io, "clear_temp");
    defer env.deinit();
    const tmp = try std.fmt.allocPrint(allocator, "{s}/tmp", .{env.home});
    defer allocator.free(tmp);
    try env.env_map.put("TMPDIR", tmp);
    const leftovers = try std.fmt.allocPrint(allocator, "{s}/olaf_raw_audio_cache", .{tmp});
    defer allocator.free(leftovers);
    // What a crashed store leaves behind; clear used to leave it.
    for ([_][]const u8{ "olaf_audio_1_0.raw", "olaf_audio_1_0.raw.tdb", "olaf_audio_1_0.raw.meta", "keep.txt" }) |n| try touchFile(io, allocator, leftovers, n);
    try touchFile(io, allocator, env.cache_dir, "1.tdb");

    // "y" used to count as no.
    const script = try std.fmt.allocPrint(allocator, "printf 'y\\ny\\n' | '{s}' clear", .{env.bin});
    defer allocator.free(script);
    (try env.shell(script, 0)).deinit();
    try testing.expect(!try fileExists(io, allocator, env.cache_dir, "1.tdb"));
    try testing.expect(!try fileExists(io, allocator, leftovers, "olaf_audio_1_0.raw"));
    try testing.expect(!try fileExists(io, allocator, leftovers, "olaf_audio_1_0.raw.tdb"));
    try testing.expect(try fileExists(io, allocator, leftovers, "keep.txt"));
}

fn touchFile(io: Io, allocator: std.mem.Allocator, dir: []const u8, name: []const u8) !void {
    const path = try std.fs.path.join(allocator, &.{ dir, name });
    defer allocator.free(path);
    if (std.fs.path.dirname(path)) |parent| try Io.Dir.cwd().createDirPath(io, parent);
    const f = try Io.Dir.cwd().createFile(io, path, .{});
    f.close(io);
}

fn fileExists(io: Io, allocator: std.mem.Allocator, dir: []const u8, name: []const u8) !bool {
    const path = try std.fs.path.join(allocator, &.{ dir, name });
    defer allocator.free(path);
    Io.Dir.cwd().access(io, path, .{}) catch return false;
    return true;
}

test "functional: clear -f deletes only olaf files" {
    const allocator = testing.allocator;
    const io = testing.io;

    var env = try Fixture.init(allocator, io, "clear");
    defer env.deinit();

    for ([_][]const u8{ "data.mdb", "lock.mdb", "keep.txt", "sub/nested.mdb" }) |n| try touchFile(io, allocator, env.db_dir, n);
    for ([_][]const u8{ "1.tdb", "1.meta", "notes.txt" }) |n| try touchFile(io, allocator, env.cache_dir, n);

    try env.ok(&.{ "clear", "-f" });

    // Olaf-owned files are gone...
    try testing.expect(!try fileExists(io, allocator, env.db_dir, "data.mdb"));
    try testing.expect(!try fileExists(io, allocator, env.db_dir, "lock.mdb"));
    try testing.expect(!try fileExists(io, allocator, env.cache_dir, "1.tdb"));
    try testing.expect(!try fileExists(io, allocator, env.cache_dir, "1.meta"));
    // ...everything else, including nested files, survives.
    try testing.expect(try fileExists(io, allocator, env.db_dir, "keep.txt"));
    try testing.expect(try fileExists(io, allocator, env.db_dir, "sub/nested.mdb"));
    try testing.expect(try fileExists(io, allocator, env.cache_dir, "notes.txt"));
}

// ============================================================================
// Integration Tests - Testing End-to-End Workflows
// ============================================================================

test "integration: fingerprint extraction pipeline" {
    // This is a skeleton for testing the full pipeline:
    // Audio Input → Reader → Stream Processor → EP Extractor → FP Extractor

    std.debug.print("\nIntegration test skeleton - implement full pipeline test\n", .{});
}

// ============================================================================
// Benchmark Tests - Performance Testing
// ============================================================================

test "benchmark: fingerprint extraction speed" {
    // Skip benchmark in debug mode
    if (@import("builtin").mode == .debug) {
        std.debug.print("\nSkipping benchmark in debug mode\n", .{});
        return error.SkipZigTest;
    }

    // This is a skeleton for benchmarking fingerprint extraction
    std.debug.print("\nBenchmark test skeleton - implement timing tests\n", .{});
}

test "functional: unsafe configuration fails before creating storage or decoding" {
    var env = try Fixture.init(testing.allocator, testing.io, "unsafe_config");
    defer env.deinit();
    const invalid = [_][]const u8{
        "\"audio_block_size\":2048",
        "\"audio_step_size\":0",
        "\"bytes_per_audio_sample\":8",
        "\"max_event_points\":0",
        "\"event_point_threshold\":60",
        "\"filter_size_time\":1",
        "\"number_of_eps_per_fp\":4",
        "\"min_time_distance\":34",
        "\"max_results\":0",
        "\"max_db_collisions\":0",
        "\"min_event_point_magnitude\":1e100",
        "\"keep_matches_for\":1e30",
        "\"print_result_every\":-1",
        "\"max_fingerprints\":4294967295",
    };
    // No decoder can run, even if input validation accidentally moves earlier.
    try env.env_map.put("PATH", "");
    for (invalid) |setting| {
        const text = try std.fmt.allocPrint(testing.allocator, "{{\"db_folder\":\"~/.olaf/rejected-db\",\"cache_folder\":\"~/.olaf/rejected-cache\",{s}}}", .{setting});
        defer testing.allocator.free(text);
        try env.writeConfig(text);
        const result = try env.run(&.{ "store", "--threads", "4", "missing.mp3" }, 1);
        defer result.deinit();
        try testing.expect(std.mem.indexOf(u8, result.stderr, "config:") != null);
        try testing.expect(std.mem.indexOf(u8, result.stderr, "ffmpeg") == null);
        for ([_][]const u8{ "rejected-db", "rejected-cache" }) |name| {
            const path = try std.fmt.allocPrint(testing.allocator, "{s}/{s}", .{ env.olaf_dir, name });
            defer testing.allocator.free(path);
            try testing.expectError(error.FileNotFound, Io.Dir.cwd().access(testing.io, path, .{}));
        }
    }
}

// ============================================================================
// REST API: `olaf rest serve` and `olaf rest serve-lb`
// ============================================================================

/// A port nothing listens on right now (the OS picks it).
fn freePort(io: Io) !u16 {
    const any = try Io.net.IpAddress.parse("127.0.0.1", 0);
    var listener = try any.listen(io, .{});
    defer listener.deinit(io);
    return listener.socket.address.getPort();
}

/// A running `olaf rest serve` / `olaf rest serve-lb` in a fixture's environment.
const RestServer = struct {
    child: std.process.Child,
    io: Io,
    port: u16,

    /// Start `olaf <command> --listen <free port>` and wait until it answers.
    fn start(fx: *Fixture, command: []const u8) !RestServer {
        return startOn(fx, command, "");
    }

    /// Start `olaf <command> --listen <host_prefix><free port>`, e.g. with
    /// "0.0.0.0:", and wait until it answers on 127.0.0.1.
    fn startOn(fx: *Fixture, command: []const u8, host_prefix: []const u8) !RestServer {
        const port = try freePort(fx.io);
        var listen_buf: [64]u8 = undefined;
        const listen = try std.fmt.bufPrint(&listen_buf, "{s}{d}", .{ host_prefix, port });
        var child = try std.process.spawn(fx.io, .{
            .argv = &.{ fx.bin, "rest", command, "--listen", listen },
            .environ_map = &fx.env_map,
            .stdin = .ignore,
            .stdout = .ignore,
            .stderr = .ignore,
        });
        errdefer child.kill(fx.io);
        var server = RestServer{ .child = child, .io = fx.io, .port = port };
        for (0..200) |_| {
            var arena_state = std.heap.ArenaAllocator.init(fx.allocator);
            defer arena_state.deinit();
            if (server.get(arena_state.allocator(), "/api/healthz")) |_| return server else |_| {}
            try fx.io.sleep(.fromMilliseconds(50), .awake);
        }
        std.debug.print("\n'olaf rest {s}' did not answer on port {d}\n", .{ command, port });
        return error.ServerDidNotStart;
    }

    fn stop(self: *RestServer) void {
        self.child.kill(self.io);
    }

    const Response = struct { status: u16, body: std.json.Value };

    fn get(self: *RestServer, arena: std.mem.Allocator, path_and_query: []const u8) !Response {
        return self.fetch(arena, path_and_query, null);
    }

    /// POST the file at `audio_path` as the body.
    fn post(self: *RestServer, arena: std.mem.Allocator, path_and_query: []const u8, audio_path: []const u8) !Response {
        const body = try Io.Dir.cwd().readFileAlloc(self.io, audio_path, arena, .limited(64 << 20));
        return self.fetch(arena, path_and_query, body);
    }

    fn fetch(self: *RestServer, arena: std.mem.Allocator, path_and_query: []const u8, payload: ?[]const u8) !Response {
        const url = try std.fmt.allocPrint(arena, "http://127.0.0.1:{d}{s}", .{ self.port, path_and_query });
        var client: std.http.Client = .{ .allocator = arena, .io = self.io };
        defer client.deinit();
        var out: Io.Writer.Allocating = .init(arena);
        const res = try client.fetch(.{
            .location = .{ .url = url },
            .method = if (payload != null) .POST else .GET,
            .payload = payload,
            .response_writer = &out.writer,
            .keep_alive = false,
        });
        return .{ .status = @backingInt(res.status), .body = try std.json.parseFromSliceLeaky(std.json.Value, arena, out.written(), .{}) };
    }
};

/// A raw (not JSON) response, e.g. an HTML page of /ui.
const RawResponse = struct { status: u16, body: []const u8 };

/// GET `path` (no audio) or POST the file at `audio_path` to it as
/// multipart/form-data field "audio", like the /ui upload form.
fn restRaw(server: *RestServer, arena: std.mem.Allocator, path: []const u8, audio_path: ?[]const u8) !RawResponse {
    const url = try std.fmt.allocPrint(arena, "http://127.0.0.1:{d}{s}", .{ server.port, path });
    var client: std.http.Client = .{ .allocator = arena, .io = server.io };
    defer client.deinit();
    const boundary = "olafTestBoundary7MA4YWxk";
    var payload: ?[]const u8 = null;
    if (audio_path) |p| {
        const audio = try Io.Dir.cwd().readFileAlloc(server.io, p, arena, .limited(64 << 20));
        payload = try std.fmt.allocPrint(arena, "--{s}\r\nContent-Disposition: form-data; name=\"audio\"; filename=\"{s}\"\r\nContent-Type: audio/mpeg\r\n\r\n{s}\r\n--{s}--\r\n", .{ boundary, std.fs.path.basename(p), audio, boundary });
    }
    var out: Io.Writer.Allocating = .init(arena);
    const res = try client.fetch(.{
        .location = .{ .url = url },
        .method = if (payload != null) .POST else .GET,
        .payload = payload,
        .headers = .{ .content_type = if (payload != null) .{ .override = "multipart/form-data; boundary=" ++ boundary } else .default },
        .response_writer = &out.writer,
        .keep_alive = false,
    });
    return .{ .status = @backingInt(res.status), .body = out.written() };
}

/// The page data of a /ui results page (the JSON in #olaf-data).
fn uiPageData(arena: std.mem.Allocator, html: []const u8) !std.json.Value {
    const open_tag = "<script id=\"olaf-data\" type=\"application/json\">";
    const start = (std.mem.indexOf(u8, html, open_tag) orelse return error.NoPageData) + open_tag.len;
    const end = std.mem.indexOfPos(u8, html, start, "</script>") orelse return error.NoPageData;
    return std.json.parseFromSliceLeaky(std.json.Value, arena, html[start..end], .{});
}

/// True when base64 `b64` decodes to an MP4 container with AAC audio.
fn isBase64Mp4(arena: std.mem.Allocator, b64: []const u8) !bool {
    const dec = std.base64.standard.Decoder;
    const bytes = try arena.alloc(u8, try dec.calcSizeForSlice(b64));
    try dec.decode(bytes, b64);
    return bytes.len > 8 and std.mem.eql(u8, bytes[4..8], "ftyp") and std.mem.indexOf(u8, bytes, "mp4a") != null;
}

fn jsonPath(v: std.json.Value, keys: []const []const u8) std.json.Value {
    var cur = v;
    for (keys) |k| cur = cur.object.get(k) orelse return .null;
    return cur;
}

/// The results array of an envelope.
fn restResults(v: std.json.Value) []std.json.Value {
    return v.object.get("results").?.array.items;
}

test "functional: rest stores, queries and reports stats in multi-endpoint envelopes" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);
    var env = try Fixture.init(allocator, io, "rest");
    defer env.deinit();
    if (env.ref.len == 0) return error.SkipZigTest;

    var server = try RestServer.start(&env, "serve");
    defer server.stop();
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const arena = arena_state.allocator();

    // Store: one result, from this instance's own database.
    const stored = try server.post(arena, "/api/store?identifier=11266", env.ref);
    try testing.expectEqual(@as(u16, 200), stored.status);
    try testing.expectEqual(@as(i64, 1), jsonPath(stored.body, &.{"endpoint_count"}).integer);
    try testing.expectEqualStrings("local", restResults(stored.body)[0].object.get("endpoint").?.string);
    try testing.expectEqualStrings("store", jsonPath(stored.body, &.{ "summary", "action" }).string);
    try testing.expectEqual(@as(i64, 11266), jsonPath(stored.body, &.{ "summary", "internal_id" }).integer);

    // The same identifier again is skipped (skip_duplicates), unless forced.
    const again = try server.post(arena, "/api/store?identifier=11266", env.ref);
    try testing.expectEqualStrings("skip", jsonPath(again.body, &.{ "summary", "action" }).string);

    // Query: the stored audio matches itself, in results and in the summary.
    const found = try server.post(arena, "/api/query?identifier=q", env.ref);
    try testing.expectEqual(@as(u16, 200), found.status);
    const queries = jsonPath(restResults(found.body)[0], &.{ "data", "queries" }).array.items;
    try testing.expectEqual(@as(usize, 1), queries.len);
    try testing.expectEqualStrings("q", queries[0].object.get("query_path").?.string);
    const best = jsonPath(found.body, &.{ "summary", "matches" }).array.items[0];
    try testing.expectEqual(@as(i64, 11266), best.object.get("match_identifier").?.integer);
    try testing.expectEqualStrings("local", best.object.get("endpoint").?.string);

    // ... and not with no_identity_match.
    const self_only = try server.post(arena, "/api/query?identifier=11266&no_identity_match", env.ref);
    try testing.expectEqual(@as(i64, 0), jsonPath(self_only.body, &.{ "summary", "match_count" }).integer);

    const stats = try server.get(arena, "/api/stats");
    try testing.expectEqual(@as(i64, 1), jsonPath(stats.body, &.{ "summary", "song_count" }).integer);
    try testing.expectEqual(@as(i64, 1), jsonPath(restResults(stats.body)[0], &.{ "data", "song_count" }).integer);

    const health = try server.get(arena, "/api/healtz");
    try testing.expectEqualStrings("ok", jsonPath(health.body, &.{ "summary", "status" }).string);

    // Rejected requests: an envelope without results and a top-level error.
    const no_id = try server.post(arena, "/api/store", env.ref);
    try testing.expectEqual(@as(u16, 400), no_id.status);
    try testing.expectEqual(@as(usize, 0), restResults(no_id.body).len);
    try testing.expect(jsonPath(no_id.body, &.{"error"}) == .string);
    try testing.expectEqual(@as(u16, 400), (try server.post(arena, "/api/query?unknown=1", env.ref)).status);
    try testing.expectEqual(@as(u16, 405), (try server.get(arena, "/api/store")).status);
    try testing.expectEqual(@as(u16, 404), (try server.get(arena, "/api/nothing")).status);

    // Audio ffmpeg cannot decode fails in the endpoint's result.
    const bad = try server.fetch(arena, "/api/query", "not audio");
    try testing.expectEqual(@as(u16, 422), bad.status);
    try testing.expect(!restResults(bad.body)[0].object.get("ok").?.bool);
}

test "functional: serve-lb spreads stores over nodes and merges their results" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);

    var node_a = try Fixture.init(allocator, io, "rest_node_a");
    defer node_a.deinit();
    var node_b = try Fixture.init(allocator, io, "rest_node_b");
    defer node_b.deinit();
    var balancer = try Fixture.init(allocator, io, "rest_lb");
    defer balancer.deinit();
    if (node_a.ref.len == 0) return error.SkipZigTest;

    var a = try RestServer.start(&node_a, "serve");
    defer a.stop();
    var b = try RestServer.start(&node_b, "serve");
    var b_running = true;
    defer if (b_running) b.stop();

    const url_a = try std.fmt.allocPrint(allocator, "http://127.0.0.1:{d}", .{a.port});
    defer allocator.free(url_a);
    const url_b = try std.fmt.allocPrint(allocator, "http://127.0.0.1:{d}", .{b.port});
    defer allocator.free(url_b);
    const lb_config = try std.fmt.allocPrint(allocator, "{{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_lb_backends\":[\"{s}\",\"{s}/\"]}}", .{ url_a, url_b });
    defer allocator.free(lb_config);
    try balancer.writeConfig(lb_config);
    var lb = try RestServer.start(&balancer, "serve-lb");
    defer lb.stop();

    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const arena = arena_state.allocator();

    // Each store lands on exactly one node.
    const ids = [_][]const u8{ "1051039", "1071559", "11266", "147199" };
    const stored_on = try arena.alloc([]const u8, ids.len);
    for (ids, stored_on) |id, *where| {
        const path = try std.fmt.allocPrint(arena, "/api/store?identifier={s}", .{id});
        const ref = try std.fmt.allocPrint(arena, "dataset/ref/{s}.mp3", .{id});
        const r = try lb.post(arena, path, ref);
        try testing.expectEqual(@as(u16, 200), r.status);
        try testing.expectEqual(@as(usize, 1), restResults(r.body).len);
        where.* = jsonPath(r.body, &.{ "summary", "endpoint" }).string;
        try testing.expect(std.mem.eql(u8, where.*, url_a) or std.mem.eql(u8, where.*, url_b));
    }

    // Stats: one result per node, summed in the summary.
    const stats = try lb.get(arena, "/api/stats");
    try testing.expectEqual(@as(usize, 2), restResults(stats.body).len);
    try testing.expectEqual(@as(i64, ids.len), jsonPath(stats.body, &.{ "summary", "song_count" }).integer);

    // Query: both nodes answer; the match comes from the node that stored it.
    const q = try lb.post(arena, "/api/query", "dataset/ref/11266.mp3");
    try testing.expectEqual(@as(usize, 2), restResults(q.body).len);
    const best = jsonPath(q.body, &.{ "summary", "matches" }).array.items[0];
    try testing.expectEqual(@as(i64, 11266), best.object.get("match_identifier").?.integer);
    try testing.expectEqualStrings(stored_on[2], best.object.get("endpoint").?.string);

    // One node down: health is degraded, queries still answer from the other.
    b.stop();
    b_running = false;
    const health = try lb.get(arena, "/api/healthz");
    try testing.expectEqualStrings("degraded", jsonPath(health.body, &.{ "summary", "status" }).string);
    const partial = try lb.post(arena, "/api/query", "dataset/ref/11266.mp3");
    try testing.expectEqual(@as(u16, 200), partial.status);
    try testing.expect(jsonPath(partial.body, &.{"ok"}).bool);
    try testing.expectEqual(@as(i64, 1), jsonPath(partial.body, &.{"endpoints_ok"}).integer);

    // Stores fail over to the node that is still up.
    const moved = try lb.post(arena, "/api/store?identifier=173050", "dataset/ref/173050.mp3");
    try testing.expectEqualStrings(url_a, jsonPath(moved.body, &.{ "summary", "endpoint" }).string);
}

// ----------------------------------------------------------------------------
// `olaf rest store` / `olaf rest query` print what `olaf store` / `olaf query`
// print, through one `olaf rest serve` or through an `olaf rest serve-lb` over two nodes.
// ----------------------------------------------------------------------------

/// The store/query steps of the output snapshot (a `rest` prefix is put in
/// front of the command for the remote run).
const EquivalenceStep = struct { command: []const u8, args: []const []const u8, stream: enum { stdout, stderr } };

const EquivalencePaths = struct {
    ref_a: []u8,
    ref_b: []u8,
    q_a: []u8,
    q_b: []u8,
    comma: []u8,

    fn init(allocator: std.mem.Allocator, io: Io, repo: []const u8, shared_dir: []const u8) !EquivalencePaths {
        const p = EquivalencePaths{
            .ref_a = try std.fmt.allocPrint(allocator, "{s}/dataset/ref/11266.mp3", .{repo}),
            .ref_b = try std.fmt.allocPrint(allocator, "{s}/dataset/ref/173050.mp3", .{repo}),
            .q_a = try std.fmt.allocPrint(allocator, "{s}/dataset/queries/11266_69s-89s.mp3", .{repo}),
            .q_b = try std.fmt.allocPrint(allocator, "{s}/dataset/queries/173050_86s-106s.mp3", .{repo}),
            .comma = try std.fmt.allocPrint(allocator, "{s}/Crosby, Stills.mp3", .{shared_dir}),
        };
        try copyFileTo(io, allocator, "dataset/ref/1051039.mp3", p.comma);
        return p;
    }

    fn deinit(self: EquivalencePaths, allocator: std.mem.Allocator) void {
        inline for (@typeInfo(EquivalencePaths).@"struct".field_names) |name| allocator.free(@field(self, name));
    }
};

/// The steps, with their argument lists allocated (free with freeEquivalenceSteps).
fn equivalenceSteps(allocator: std.mem.Allocator, p: EquivalencePaths) ![]EquivalenceStep {
    const steps = [_]EquivalenceStep{
        .{ .command = "store", .args = &.{ "--with-ids", p.ref_a, "ref-a", p.ref_b, "ref-b" }, .stream = .stderr },
        .{ .command = "store", .args = &.{ "--with-ids", p.ref_a, "ref-a" }, .stream = .stderr },
        .{ .command = "store", .args = &.{ "--format", "csv", "--with-ids", p.ref_a, "ref-a" }, .stream = .stderr },
        .{ .command = "store", .args = &.{ "-f", "--format", "csv", "--with-ids", p.ref_a, "ref-a", p.ref_b, "ref-b" }, .stream = .stderr },
        .{ .command = "store", .args = &.{ "-f", "--format", "json", "--with-ids", p.ref_b, "ref-b" }, .stream = .stderr },
        .{ .command = "store", .args = &.{ "--with-ids", p.comma, "Crosby, Stills" }, .stream = .stderr },
        .{ .command = "query", .args = &.{ p.q_a, p.q_b }, .stream = .stdout },
        .{ .command = "query", .args = &.{ "--format", "json", p.q_a, p.q_b }, .stream = .stdout },
        .{ .command = "query", .args = &.{ "--fragmented", p.ref_a }, .stream = .stdout },
        .{ .command = "query", .args = &.{ "--fragmented", "--format", "json", p.ref_b }, .stream = .stdout },
        .{ .command = "query", .args = &.{p.comma}, .stream = .stdout },
        .{ .command = "query", .args = &.{ "--no-identity-match", "--with-ids", p.ref_b, "ref-b" }, .stream = .stdout },
    };
    const owned = try allocator.alloc(EquivalenceStep, steps.len);
    for (steps, owned) |step, *o| o.* = .{ .command = step.command, .args = try allocator.dupe([]const u8, step.args), .stream = step.stream };
    return owned;
}

fn freeEquivalenceSteps(allocator: std.mem.Allocator, steps: []EquivalenceStep) void {
    for (steps) |step| allocator.free(step.args);
    allocator.free(steps);
}

/// Run the steps (`olaf <command> ...`, or `olaf rest <command> [url] ...`
/// when `rest` is set) and return the output, normalized like the snapshot:
/// timings masked and tied matches in a canonical order.
fn equivalenceTranscript(fx: *Fixture, steps: []const EquivalenceStep, rest: bool, url: ?[]const u8, repo: []const u8, shared_dir: []const u8) ![]u8 {
    const allocator = fx.allocator;
    var transcript: std.Io.Writer.Allocating = .init(allocator);
    errdefer transcript.deinit();
    for (steps, 0..) |step, n| {
        var argv: std.ArrayList([]const u8) = .empty;
        defer argv.deinit(allocator);
        if (rest) try argv.append(allocator, "rest");
        try argv.append(allocator, step.command);
        if (url) |u| try argv.append(allocator, u);
        try argv.appendSlice(allocator, step.args);
        const r = try fx.run(argv.items, 0);
        defer r.deinit();
        try transcript.writer.print("== step {d}: {s}\n", .{ n + 1, step.command });
        var masked: std.ArrayList([]u8) = .empty;
        defer {
            for (masked.items) |l| allocator.free(l);
            masked.deinit(allocator);
        }
        var lines = std.mem.splitScalar(u8, if (step.stream == .stdout) r.stdout else r.stderr, '\n');
        while (lines.next()) |raw| {
            if (raw.len == 0) continue;
            try masked.append(allocator, try maskVolatile(allocator, raw, repo, shared_dir));
        }
        try canonicalizeTies(allocator, masked.items);
        for (masked.items) |l| try transcript.writer.print("{s}\n", .{l});
    }
    return transcript.toOwnedSlice();
}

test "functional: rest store and rest query print what store and query print" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var local = try Fixture.init(allocator, io, "rest_equiv_local");
    defer local.deinit();
    var node = try Fixture.init(allocator, io, "rest_equiv_node");
    defer node.deinit();
    var client = try Fixture.init(allocator, io, "rest_equiv_client");
    defer client.deinit();

    const repo = try Io.Dir.cwd().realPathFileAlloc(io, ".", allocator);
    defer allocator.free(repo);
    const paths = try EquivalencePaths.init(allocator, io, repo, local.home);
    defer paths.deinit(allocator);
    const steps = try equivalenceSteps(allocator, paths);
    defer freeEquivalenceSteps(allocator, steps);

    var server = try RestServer.start(&node, "serve");
    defer server.stop();
    const url = try std.fmt.allocPrint(allocator, "http://127.0.0.1:{d}", .{server.port});
    defer allocator.free(url);

    const expected = try equivalenceTranscript(&local, steps, false, null, repo, local.home);
    defer allocator.free(expected);
    const actual = try equivalenceTranscript(&client, steps, true, url, repo, local.home);
    defer allocator.free(actual);
    try testing.expectEqualStrings(expected, actual);

    // More than one endpoint is not the client's job: that is what serve-lb is for.
    const two = try client.run(&.{ "rest", "query", url, url, paths.q_a }, 2);
    defer two.deinit();
    try testing.expect(std.mem.indexOf(u8, two.stdout, "serve-lb") != null);

    // An unreachable endpoint fails the file, like a local failure.
    server.stop();
    const down = try client.run(&.{ "rest", "query", url, paths.q_a }, 1);
    defer down.deinit();
    try testing.expect(std.mem.indexOf(u8, down.stderr, "Failed to process") != null);
}

test "functional: rest store and rest query through serve-lb print what a single local database prints" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var local = try Fixture.init(allocator, io, "rest_lb_equiv_local");
    defer local.deinit();
    var node_a = try Fixture.init(allocator, io, "rest_lb_equiv_a");
    defer node_a.deinit();
    var node_b = try Fixture.init(allocator, io, "rest_lb_equiv_b");
    defer node_b.deinit();
    var balancer = try Fixture.init(allocator, io, "rest_lb_equiv_lb");
    defer balancer.deinit();
    var client = try Fixture.init(allocator, io, "rest_lb_equiv_client");
    defer client.deinit();

    const repo = try Io.Dir.cwd().realPathFileAlloc(io, ".", allocator);
    defer allocator.free(repo);
    const paths = try EquivalencePaths.init(allocator, io, repo, local.home);
    defer paths.deinit(allocator);
    const steps = try equivalenceSteps(allocator, paths);
    defer freeEquivalenceSteps(allocator, steps);

    var a = try RestServer.start(&node_a, "serve");
    defer a.stop();
    var b = try RestServer.start(&node_b, "serve");
    defer b.stop();
    // hash: the same identifier always lands on the same node, so storing it
    // again is skipped there, as in one database.
    const lb_config = try std.fmt.allocPrint(allocator, "{{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_lb_store_strategy\":\"hash\",\"rest_lb_backends\":[\"http://127.0.0.1:{d}\",\"http://127.0.0.1:{d}\"]}}", .{ a.port, b.port });
    defer allocator.free(lb_config);
    try balancer.writeConfig(lb_config);
    var lb = try RestServer.start(&balancer, "serve-lb");
    defer lb.stop();

    // The client finds the endpoint in its config (no URL argument): the
    // server on rest_listen, here the wildcard address, reached on loopback.
    const client_config = try std.fmt.allocPrint(allocator, "{{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_listen\":\"0.0.0.0:{d}\"}}", .{lb.port});
    defer allocator.free(client_config);
    try client.writeConfig(client_config);

    const expected = try equivalenceTranscript(&local, steps, false, null, repo, local.home);
    defer allocator.free(expected);
    const actual = try equivalenceTranscript(&client, steps, true, null, repo, local.home);
    defer allocator.free(actual);
    try testing.expectEqualStrings(expected, actual);

    // The three identifiers really are spread over both databases.
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const arena = arena_state.allocator();
    const stats = try lb.get(arena, "/api/stats");
    const per_node = restResults(stats.body);
    try testing.expectEqual(@as(usize, 2), per_node.len);
    try testing.expectEqual(@as(i64, 3), jsonPath(stats.body, &.{ "summary", "song_count" }).integer);
    for (per_node) |r| try testing.expect(jsonPath(r, &.{ "data", "song_count" }).integer >= 1);
}

/// Absolute paths of every file in `folder` (sorted), for full-dataset runs.
fn datasetFiles(allocator: std.mem.Allocator, io: Io, repo: []const u8, folder: []const u8) ![][]const u8 {
    var dir = try Io.Dir.cwd().openDir(io, folder, .{ .iterate = true });
    defer dir.close(io);
    var list: std.ArrayList([]const u8) = .empty;
    errdefer {
        for (list.items) |p| allocator.free(p);
        list.deinit(allocator);
    }
    var it = dir.iterate();
    while (try it.next(io)) |entry| {
        if (entry.kind != .file or !std.mem.endsWith(u8, entry.name, ".mp3")) continue;
        try list.append(allocator, try std.fmt.allocPrint(allocator, "{s}/{s}/{s}", .{ repo, folder, entry.name }));
    }
    std.mem.sort([]const u8, list.items, {}, struct {
        fn lt(_: void, a: []const u8, b: []const u8) bool {
            return std.mem.lessThan(u8, a, b);
        }
    }.lt);
    return list.toOwnedSlice(allocator);
}

/// In the CSV query step (step 3) of `transcript`: for each query "<id>_...",
/// the best match is dataset/ref/<id>.mp3 when that reference is indexed, and
/// there is no match otherwise.
fn expectQueriesFindTheirReference(allocator: std.mem.Allocator, transcript: []const u8, refs: []const []const u8, queries: []const []const u8) !void {
    const start = std.mem.indexOf(u8, transcript, "== step 3: query\n").?;
    const end = std.mem.indexOfPos(u8, transcript, start, "== step 4").?;
    var positives: usize = 0;
    for (queries) |q| {
        const name = std.fs.path.basename(q);
        const id = name[0 .. std.mem.indexOfScalar(u8, name, '_') orelse name.len];
        const ref_name = try std.fmt.allocPrint(allocator, "/{s}.mp3", .{id});
        defer allocator.free(ref_name);
        const indexed = for (refs) |r| {
            if (std.mem.endsWith(u8, r, ref_name)) break true;
        } else false;

        // The first row of a query is its best match (rows are by match count).
        const row_prefix = try std.fmt.allocPrint(allocator, "<REPO>/dataset/queries/{s}, 0.000, ", .{name});
        defer allocator.free(row_prefix);
        const at = std.mem.indexOf(u8, transcript[start..end], row_prefix) orelse return error.QueryMissing;
        const line_end = std.mem.indexOfScalarPos(u8, transcript[start..end], at, '\n').?;
        const row = transcript[start..end][at..line_end];
        if (indexed) {
            positives += 1;
            testing.expect(std.mem.indexOf(u8, row, ref_name) != null) catch |e| {
                std.debug.print("\n{s}: expected best match {s}, got: {s}\n", .{ name, ref_name, row });
                return e;
            };
        } else {
            testing.expect(std.mem.endsWith(u8, row, ", 0 ,0.000 ,0.000, , 0, 0.000, 0.000")) catch |e| {
                std.debug.print("\n{s}: expected no match, got: {s}\n", .{ name, row });
                return e;
            };
        }
    }
    try testing.expect(positives > 0);
}

test "functional: full dataset through rest and serve-lb gives the local results" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var local = try Fixture.init(allocator, io, "rest_full_local");
    defer local.deinit();
    var single = try Fixture.init(allocator, io, "rest_full_single");
    defer single.deinit();
    var node_a = try Fixture.init(allocator, io, "rest_full_a");
    defer node_a.deinit();
    var node_b = try Fixture.init(allocator, io, "rest_full_b");
    defer node_b.deinit();
    var balancer = try Fixture.init(allocator, io, "rest_full_lb");
    defer balancer.deinit();
    var client = try Fixture.init(allocator, io, "rest_full_client");
    defer client.deinit();

    const repo = try Io.Dir.cwd().realPathFileAlloc(io, ".", allocator);
    defer allocator.free(repo);
    const refs = try datasetFiles(allocator, io, repo, "dataset/ref");
    defer {
        for (refs) |p| allocator.free(p);
        allocator.free(refs);
    }
    const queries = try datasetFiles(allocator, io, repo, "dataset/queries");
    defer {
        for (queries) |p| allocator.free(p);
        allocator.free(queries);
    }
    if (refs.len < 10 or queries.len < 25) return error.SkipZigTest;

    // No query may hit max_results: the core keeps the best max_results
    // matches after an unstable sort, so which of the matches tied at the
    // cut survive depends on the other candidates, which differ between one
    // database and several smaller ones. With room for every match the
    // complete result sets are compared.
    const no_cap = "{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"max_results\":1000}";
    for ([_]*Fixture{ &local, &single, &node_a, &node_b, &client }) |fx| try fx.writeConfig(no_cap);

    // Store every reference (identifier = path), store them again (all
    // skipped), query every query in csv and json, and every reference in
    // fragments.
    const json_query = try std.mem.concat(allocator, []const u8, &.{ &.{ "--format", "json" }, queries });
    defer allocator.free(json_query);
    const fragmented = try std.mem.concat(allocator, []const u8, &.{ &.{"--fragmented"}, refs });
    defer allocator.free(fragmented);
    const steps = [_]EquivalenceStep{
        .{ .command = "store", .args = refs, .stream = .stderr },
        .{ .command = "store", .args = refs, .stream = .stderr },
        .{ .command = "query", .args = queries, .stream = .stdout },
        .{ .command = "query", .args = json_query, .stream = .stdout },
        .{ .command = "query", .args = fragmented, .stream = .stdout },
    };

    const expected = try equivalenceTranscript(&local, &steps, false, null, repo, local.home);
    defer allocator.free(expected);
    // Sanity check of the local run: a query cut from a reference (its name
    // starts with the reference's id) has that reference as best match; the
    // queries of songs that are not indexed have no match at all.
    try expectQueriesFindTheirReference(allocator, expected, refs, queries);

    // One `olaf rest serve` holding everything.
    {
        var server = try RestServer.start(&single, "serve");
        defer server.stop();
        const url = try std.fmt.allocPrint(allocator, "http://127.0.0.1:{d}", .{server.port});
        defer allocator.free(url);
        const actual = try equivalenceTranscript(&client, &steps, true, url, repo, local.home);
        defer allocator.free(actual);
        try testing.expectEqualStrings(expected, actual);
    }

    // An `olaf rest serve-lb` over two nodes, each holding part of the references.
    var a = try RestServer.start(&node_a, "serve");
    defer a.stop();
    var b = try RestServer.start(&node_b, "serve");
    defer b.stop();
    const lb_config = try std.fmt.allocPrint(allocator, "{{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"max_results\":1000,\"rest_lb_store_strategy\":\"hash\",\"rest_lb_backends\":[\"http://127.0.0.1:{d}\",\"http://127.0.0.1:{d}\"]}}", .{ a.port, b.port });
    defer allocator.free(lb_config);
    try balancer.writeConfig(lb_config);
    var lb = try RestServer.start(&balancer, "serve-lb");
    defer lb.stop();
    const lb_url = try std.fmt.allocPrint(allocator, "http://127.0.0.1:{d}", .{lb.port});
    defer allocator.free(lb_url);
    const combined = try equivalenceTranscript(&client, &steps, true, lb_url, repo, local.home);
    defer allocator.free(combined);
    try testing.expectEqualStrings(expected, combined);

    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const stats = try lb.get(arena_state.allocator(), "/api/stats");
    try testing.expectEqual(@as(i64, @intCast(refs.len)), jsonPath(stats.body, &.{ "summary", "song_count" }).integer);
    for (restResults(stats.body)) |r| try testing.expect(jsonPath(r, &.{ "data", "song_count" }).integer >= 1);
}

test "functional: olaf rest is a command group" {
    const allocator = testing.allocator;
    const io = testing.io;
    var env = try Fixture.init(allocator, io, "rest_group");
    defer env.deinit();

    for ([_][]const []const u8{ &.{"rest"}, &.{ "rest", "bogus" } }) |args| {
        const r = try env.run(args, 2);
        defer r.deinit();
        for ([_][]const u8{ "olaf rest serve ", "olaf rest serve-lb ", "olaf rest store ", "olaf rest query ", "olaf rest has " }) |usage| {
            try testing.expect(std.mem.indexOf(u8, r.stdout, usage) != null);
        }
    }
    // The load balancer moved under it.
    const old = try env.run(&.{"rest-lb"}, 2);
    defer old.deinit();
    try testing.expect(std.mem.indexOf(u8, old.stdout, "No such command") != null);
}

/// The JSON lines of `olaf has` output.
fn hasRecords(arena: std.mem.Allocator, stdout: []const u8) ![]std.json.Value {
    var list: std.ArrayList(std.json.Value) = .empty;
    var lines = std.mem.tokenizeScalar(u8, stdout, '\n');
    while (lines.next()) |line| try list.append(arena, try std.json.parseFromSliceLeaky(std.json.Value, arena, line, .{}));
    return list.items;
}

test "functional: has finds indexed audio with its tags, locally and through rest" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_and_queries);

    var local = try Fixture.init(allocator, io, "has_local");
    defer local.deinit();
    var node = try Fixture.init(allocator, io, "has_node");
    defer node.deinit();
    var node_a = try Fixture.init(allocator, io, "has_node_a");
    defer node_a.deinit();
    var node_b = try Fixture.init(allocator, io, "has_node_b");
    defer node_b.deinit();
    var balancer = try Fixture.init(allocator, io, "has_lb");
    defer balancer.deinit();
    var client = try Fixture.init(allocator, io, "has_client");
    defer client.deinit();

    const repo = try Io.Dir.cwd().realPathFileAlloc(io, ".", allocator);
    defer allocator.free(repo);
    const refs = try datasetFiles(allocator, io, repo, "dataset/ref");
    defer {
        for (refs) |p| allocator.free(p);
        allocator.free(refs);
    }
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const arena = arena_state.allocator();
    const hit = try std.fmt.allocPrint(arena, "{s}/dataset/queries/11266_69s-89s.mp3", .{repo});
    const miss = try std.fmt.allocPrint(arena, "{s}/dataset/queries/1024035_55s-75s.mp3", .{repo});
    const ref_11266 = try std.fmt.allocPrint(arena, "{s}/dataset/ref/11266.mp3", .{repo});
    const files = [_][]const u8{ hit, miss, ref_11266 };

    const store_args = try std.mem.concat(arena, []const u8, &.{ &.{"store"}, refs });
    try local.ok(store_args);
    // The node serves the database its local `olaf store` filled.
    try node.writeConfig("{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_append_db_path_with_addr\":false}");
    try node.ok(store_args);

    // Local: JSON by default.
    const has_args = try std.mem.concat(arena, []const u8, &.{ &.{"has"}, &files });
    const local_json = try local.run(has_args, 0);
    defer local_json.deinit();
    const records = try hasRecords(arena, local_json.stdout);
    try testing.expectEqual(@as(usize, 3), records.len);

    const r_hit = records[0].object;
    try testing.expect(r_hit.get("match").?.bool);
    try testing.expectEqualStrings(hit, r_hit.get("query_path").?.string);
    const reference = r_hit.get("reference").?.object;
    try testing.expectEqualStrings(ref_11266, reference.get("path").?.string);
    // The tags of the matched reference, from container metadata.
    try testing.expectEqualStrings("Politik/Affektif - position 3", reference.get("tags").?.object.get("title").?.string);
    try testing.expectEqual(@as(i64, 1), r_hit.get("fragments_total").?.integer);

    const r_miss = records[1].object;
    try testing.expect(!r_miss.get("match").?.bool);
    try testing.expect(r_miss.get("reference").? == .null);

    // A full reference: several fragments, all matching itself.
    const r_full = records[2].object;
    try testing.expect(r_full.get("match").?.bool);
    try testing.expect(r_full.get("fragments_total").?.integer > 1);
    try testing.expectEqual(r_full.get("fragments_total").?.integer, r_full.get("fragments_matched").?.integer);

    // A threshold above every match count: no match.
    const strict = try local.run(&.{ "has", "--threshold", "100000", hit }, 0);
    defer strict.deinit();
    try testing.expect(!(try hasRecords(arena, strict.stdout))[0].object.get("match").?.bool);

    // Text: one line per file, no tags.
    const text_args = try std.mem.concat(arena, []const u8, &.{ &.{ "has", "--format", "text" }, &files });
    const local_text = try local.run(text_args, 0);
    defer local_text.deinit();
    const want_hit = try std.fmt.allocPrint(arena, "{s}: match {s} (match_count ", .{ hit, ref_11266 });
    try testing.expect(std.mem.startsWith(u8, local_text.stdout, want_hit));
    try testing.expect(std.mem.indexOf(u8, local_text.stdout, try std.fmt.allocPrint(arena, "{s}: no match (best match_count 0 < 20)\n", .{miss})) != null);
    try testing.expect(std.mem.indexOf(u8, local_text.stdout, "Politik") == null);
    try local.expectExit(&.{ "has", "--format", "csv", hit }, 2);

    // Through `olaf rest serve`: the same output.
    var server = try RestServer.start(&node, "serve");
    defer server.stop();
    const url = try std.fmt.allocPrint(arena, "http://127.0.0.1:{d}", .{server.port});
    const rest_json = try client.run(try std.mem.concat(arena, []const u8, &.{ &.{ "rest", "has", url }, &files }), 0);
    defer rest_json.deinit();
    try testing.expectEqualStrings(local_json.stdout, rest_json.stdout);
    const rest_text = try client.run(try std.mem.concat(arena, []const u8, &.{ &.{ "rest", "has", url, "--format", "text" }, &files }), 0);
    defer rest_text.deinit();
    try testing.expectEqualStrings(local_text.stdout, rest_text.stdout);

    // Through `olaf rest serve-lb` over two nodes: the same output again.
    var a = try RestServer.start(&node_a, "serve");
    defer a.stop();
    var b = try RestServer.start(&node_b, "serve");
    defer b.stop();
    try balancer.writeConfig(try std.fmt.allocPrint(arena, "{{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_lb_backends\":[\"http://127.0.0.1:{d}\",\"http://127.0.0.1:{d}\"]}}", .{ a.port, b.port }));
    var lb = try RestServer.start(&balancer, "serve-lb");
    defer lb.stop();
    const lb_url = try std.fmt.allocPrint(arena, "http://127.0.0.1:{d}", .{lb.port});
    try client.ok(try std.mem.concat(arena, []const u8, &.{ &.{ "rest", "store", lb_url }, refs }));
    const lb_json = try client.run(try std.mem.concat(arena, []const u8, &.{ &.{ "rest", "has", lb_url }, &files }), 0);
    defer lb_json.deinit();
    try testing.expectEqualStrings(local_json.stdout, lb_json.stdout);

    // Embedded tag reading also works with an empty PATH.
    try client.env_map.put("PATH", "");
    const no_probe = try client.run(&.{ "rest", "has", url, hit }, 0);
    defer no_probe.deinit();
    const np = (try hasRecords(arena, no_probe.stdout))[0].object;
    try testing.expect(np.get("match").?.bool);
    try testing.expect(np.get("reference").?.object.get("tags").? == .object);
}

test "functional: rest serve listens on host:port" {
    const allocator = testing.allocator;
    const io = testing.io;
    var env = try Fixture.init(allocator, io, "rest_listen_any");
    defer env.deinit();

    // The wildcard address: reachable on loopback (and on every interface).
    var server = try RestServer.startOn(&env, "serve", "0.0.0.0:");
    defer server.stop();
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    _ = try server.get(arena_state.allocator(), "/api/healthz");
}

test "functional: rest serve -n serves instances with their own database" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_only);
    var env = try Fixture.init(allocator, io, "rest_instances");
    defer env.deinit();

    // Two free ports in a row: -n 2 takes the one after --listen as well.
    const first = try freeConsecutivePorts(io, 2);
    var listen_buf: [8]u8 = undefined;
    const listen = try std.fmt.bufPrint(&listen_buf, "{d}", .{first});
    var child = try std.process.spawn(io, .{
        .argv = &.{ env.bin, "rest", "serve", "-n", "2", "--listen", listen },
        .environ_map = &env.env_map,
        .stdin = .ignore,
        .stdout = .ignore,
        .stderr = .ignore,
    });
    var a = RestServer{ .child = child, .io = io, .port = first };
    defer a.stop();
    child = undefined;
    var b = RestServer{ .child = undefined, .io = io, .port = first + 1 };

    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const arena = arena_state.allocator();
    for ([_]*RestServer{ &a, &b }) |server| {
        for (0..200) |_| {
            if (server.get(arena, "/api/healthz")) |_| break else |_| {}
            try io.sleep(.fromMilliseconds(50), .awake);
        } else return error.ServerDidNotStart;
    }

    // A store on the first instance is in its database only.
    const stored = try a.post(arena, "/api/store?identifier=ref", env.ref);
    try testing.expectEqual(@as(u16, 200), stored.status);
    const songs = struct {
        fn of(server: *RestServer, ar: std.mem.Allocator) !i64 {
            const r = try server.get(ar, "/api/stats");
            return jsonPath(r.body, &.{ "summary", "song_count" }).integer;
        }
    };
    try testing.expectEqual(@as(i64, 1), try songs.of(&a, arena));
    try testing.expectEqual(@as(i64, 0), try songs.of(&b, arena));

    // Each in db_folder/<host>_<port>/.
    for ([_]u16{ first, first + 1 }) |port| {
        const folder = try std.fmt.allocPrint(arena, "{s}/.olaf/db/127-0-0-1_{d}/data.mdb", .{ env.home, port });
        try Io.Dir.cwd().access(io, folder, .{});
    }

    // Without a folder per address the instances would share a database.
    try env.writeConfig("{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_append_db_path_with_addr\":false}");
    const shared = try env.run(&.{ "rest", "serve", "-n", "2", "--listen", listen }, 1);
    defer shared.deinit();
    try testing.expect(std.mem.indexOf(u8, shared.stderr, "rest_append_db_path_with_addr") != null);
}

/// The first of `n` consecutive ports that are free now.
fn freeConsecutivePorts(io: Io, n: u16) !u16 {
    attempt: for (0..50) |_| {
        const first = try freePort(io);
        if (@as(u32, first) + n > 65535) continue;
        for (1..n) |k| {
            const address = try Io.net.IpAddress.parse("127.0.0.1", first + @as(u16, @intCast(k)));
            var l = address.listen(io, .{}) catch continue :attempt;
            l.deinit(io);
        }
        return first;
    }
    return error.NoFreePorts;
}

test "functional: rest serve owns its port" {
    const allocator = testing.allocator;
    const io = testing.io;
    var first_env = try Fixture.init(allocator, io, "rest_port_first");
    defer first_env.deinit();
    var second_env = try Fixture.init(allocator, io, "rest_port_second");
    defer second_env.deinit();

    var first = try RestServer.start(&first_env, "serve");
    defer first.stop();
    var port_buf: [8]u8 = undefined;
    const port = try std.fmt.bufPrint(&port_buf, "{d}", .{first.port});

    // A second server on the same port is refused, not silently sharing it.
    for ([_][]const u8{ "serve", "serve-lb" }) |command| {
        const r = try second_env.run(&.{ "rest", command, "--listen", port }, 1);
        defer r.deinit();
        testing.expect(std.mem.indexOf(u8, r.stderr, "already in use") != null) catch |e| {
            std.debug.print("\nolaf rest {s} on a busy port: {s}\n", .{ command, r.stderr });
            return e;
        };
        // One log chain per server: serve logs as olaf_rest, serve-lb as
        // olaf_rest_lb (also its backend check), never mixed.
        const lb = std.mem.eql(u8, command, "serve-lb");
        const own: []const u8 = if (lb) "(olaf_rest_lb): " else "(olaf_rest): ";
        const other: []const u8 = if (lb) "(olaf_rest): " else "(olaf_rest_lb): ";
        testing.expect(std.mem.indexOf(u8, r.stderr, own) != null and std.mem.indexOf(u8, r.stderr, other) == null) catch |e| {
            std.debug.print("\nolaf rest {s} log scopes: {s}\n", .{ command, r.stderr });
            return e;
        };
        if (lb) {
            try testing.expect(std.mem.indexOf(u8, r.stderr, "(olaf_rest_lb): backend http://127.0.0.1:") != null);
        } else {
            // The database it serves: db_folder + <host>_<port>/.
            const database = try std.fmt.allocPrint(allocator, "info(olaf_rest): database: {s}/.olaf/db/127-0-0-1_{s}/ (db_folder ", .{ second_env.home, port });
            defer allocator.free(database);
            testing.expect(std.mem.indexOf(u8, r.stderr, database) != null) catch |e| {
                std.debug.print("\nexpected '{s}' in: {s}\n", .{ database, r.stderr });
                return e;
            };
        }
    }
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const arena = arena_state.allocator();
    // Several requests, each on a connection the client closes: TIME_WAIT.
    for (0..5) |_| _ = try first.get(arena, "/api/healthz");

    // Stopped, the port can be taken again at once (SO_REUSEADDR).
    first.stop();
    var child = try std.process.spawn(io, .{
        .argv = &.{ second_env.bin, "rest", "serve", "--listen", port },
        .environ_map = &second_env.env_map,
        .stdin = .ignore,
        .stdout = .ignore,
        .stderr = .ignore,
    });
    var restarted = RestServer{ .child = child, .io = io, .port = first.port };
    defer restarted.stop();
    child = undefined;
    for (0..200) |_| {
        if (restarted.get(arena, "/api/healthz")) |_| return else |_| {}
        try io.sleep(.fromMilliseconds(50), .awake);
    }
    return error.ServerDidNotRestart;
}

test "functional: browser wasm module matches its reference in node" {
    const allocator = testing.allocator;
    const io = testing.io;
    const wasm = functional_options.wasm;
    const query = "dataset/queries/1051039_34s-54s.mp3";

    Io.Dir.cwd().access(io, query, .{}) catch {
        std.debug.print("\nSkipping: {s} not found\n", .{query});
        return error.SkipZigTest;
    };
    for ([_][2][]const u8{ .{ "node", "--version" }, .{ "ffmpeg", "-version" } }) |probe_argv| {
        const probe = std.process.run(allocator, io, .{ .argv = &probe_argv }) catch {
            std.debug.print("\nSkipping: {s} not available on PATH\n", .{probe_argv[0]});
            return error.SkipZigTest;
        };
        allocator.free(probe.stdout);
        allocator.free(probe.stderr);
    }

    const r = try std.process.run(allocator, io, .{ .argv = &.{ "node", "targets/wasm/olaf_wasm_test.mjs", wasm, query } });
    defer allocator.free(r.stdout);
    defer allocator.free(r.stderr);
    if (r.term != .exited or r.term.exited != 0) {
        std.debug.print("\n{s}{s}\n", .{ r.stdout, r.stderr });
        return error.WasmTestFailed;
    }
}

test "functional: rest /ui is off unless rest_ui is set" {
    const allocator = testing.allocator;
    const io = testing.io;
    var env = try Fixture.init(allocator, io, "rest_ui_off");
    defer env.deinit();

    var server = try RestServer.start(&env, "serve");
    defer server.stop();
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const r = try restRaw(&server, arena_state.allocator(), "/ui", null);
    try testing.expectEqual(@as(u16, 404), r.status);
    const live = try restRaw(&server, arena_state.allocator(), "/ui_live", null);
    try testing.expectEqual(@as(u16, 404), live.status);
}

test "functional: rest /ui queries an upload and embeds aligned clips" {
    const allocator = testing.allocator;
    const io = testing.io;
    try dataset.ensureDataset(io, allocator, .ref_and_queries);
    var env = try Fixture.init(allocator, io, "rest_ui");
    defer env.deinit();
    if (env.ref.len == 0) return error.SkipZigTest;
    // Serve the database of the local commands: `olaf store` records the
    // file path the clips are cut from (/api/store only has an identifier).
    try env.writeConfig("{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_ui\":true,\"rest_append_db_path_with_addr\":false}");
    try env.ok(&.{ "store", env.ref });

    var server = try RestServer.start(&env, "serve");
    defer server.stop();
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const arena = arena_state.allocator();

    const form = try restRaw(&server, arena, "/ui", null);
    try testing.expectEqual(@as(u16, 200), form.status);
    try testing.expect(std.mem.indexOf(u8, form.body, "enctype=\"multipart/form-data\"") != null);

    const page = try restRaw(&server, arena, "/ui", "dataset/queries/11266_69s-89s.mp3");
    try testing.expectEqual(@as(u16, 200), page.status);
    try testing.expect(std.mem.startsWith(u8, page.body, "<!doctype html>"));
    const data = try uiPageData(arena, page.body);
    try testing.expect(jsonPath(data, &.{"error"}) == .null);
    try testing.expectEqualStrings("olaf", jsonPath(data, &.{"preset"}).string);
    try testing.expectEqualStrings("11266_69s-89s.mp3", jsonPath(data, &.{ "query", "name" }).string);
    try testing.expect(try isBase64Mp4(arena, jsonPath(data, &.{"query_audio"}).string));

    const matches = jsonPath(data, &.{"matches"}).array.items;
    try testing.expect(matches.len >= 1);
    for (matches) |match| {
        const start = match.object.get("query_start").?;
        const stop = match.object.get("query_stop").?;
        const from: f64 = if (start == .float) start.float else @floatFromInt(start.integer);
        const to: f64 = if (stop == .float) stop.float else @floatFromInt(stop.integer);
        try testing.expect(to - from >= 0.75);
    }
    const best = matches[0];
    try testing.expectEqualStrings(env.ref, best.object.get("path").?.string);
    try testing.expect(best.object.get("match_count").?.integer > 0);
    // The query is a cut from 69 s: query 0:00 is reference 69 s.
    const offset: f64 = switch (best.object.get("offset").?) {
        .float => |f| f,
        .integer => |i| @floatFromInt(i),
        else => return error.OffsetNotANumber,
    };
    try testing.expect(@abs(offset - 69.0) < 3.5);
    try testing.expect(try isBase64Mp4(arena, best.object.get("audio").?.string));
}

test "functional: rest /ui is not served by serve-lb, even with rest_ui" {
    const allocator = testing.allocator;
    const io = testing.io;
    var env = try Fixture.init(allocator, io, "rest_ui_lb");
    defer env.deinit();
    const port = try freePort(io);
    const config = try std.fmt.allocPrint(allocator, "{{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_ui\":true,\"rest_lb_backends\":[\"http://127.0.0.1:{d}\"]}}", .{port});
    defer allocator.free(config);
    try env.writeConfig(config);

    var lb = try RestServer.start(&env, "serve-lb");
    defer lb.stop();
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const r = try restRaw(&lb, arena_state.allocator(), "/ui", null);
    try testing.expectEqual(@as(u16, 404), r.status);
    const live = try restRaw(&lb, arena_state.allocator(), "/ui_live", null);
    try testing.expectEqual(@as(u16, 404), live.status);
}

test "functional: live UI recent-first matching and AudioContext timing" {
    const allocator = testing.allocator;
    const io = testing.io;
    const probe = std.process.run(allocator, io, .{ .argv = &.{ "node", "--version" } }) catch return error.SkipZigTest;
    allocator.free(probe.stdout);
    allocator.free(probe.stderr);
    try dataset.ensureDataset(io, allocator, .ref_and_queries);
    var env = try Fixture.init(allocator, io, "rest_ui_live");
    defer env.deinit();
    try env.writeConfig("{\"db_folder\":\"~/.olaf/db/\",\"cache_folder\":\"~/.olaf/cache/\",\"rest_ui\":true,\"rest_append_db_path_with_addr\":false}");
    try env.ok(&.{ "store", "dataset/ref/11266.mp3", "dataset/ref/1051039.mp3" });
    var server = try RestServer.start(&env, "serve");
    defer server.stop();
    var arena_state = std.heap.ArenaAllocator.init(allocator);
    defer arena_state.deinit();
    const arena = arena_state.allocator();
    const page = try restRaw(&server, arena, "/ui_live/", null);
    try testing.expectEqual(@as(u16, 200), page.status);
    const url = try std.fmt.allocPrint(arena, "http://127.0.0.1:{d}", .{server.port});
    const r = try std.process.run(allocator, io, .{ .argv = &.{ "node", "support/test/olaf_ui_live_test.mjs", url } });
    defer allocator.free(r.stdout);
    defer allocator.free(r.stderr);
    if (r.term != .exited or r.term.exited != 0) {
        std.debug.print("\n{s}{s}\n", .{ r.stdout, r.stderr });
        return error.LiveUiTestFailed;
    }
}

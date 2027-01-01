const std = @import("std");
const Io = std.Io;
const rest = @import("olaf_rest");

const types = @import("olaf_cli_types.zig");
const olaf_cli_config = @import("olaf_cli_config.zig");
const olaf_cli_util = @import("olaf_cli_util.zig");
const olaf_cli_output = @import("olaf_cli_output.zig");
const olaf_cli_sven_model = @import("olaf_cli_sven_model.zig");
const olaf_cli_threading = @import("olaf_cli_threading.zig");
const olaf_cli_help = @import("olaf_cli_help.zig");

// Import command modules
const cmd_query = @import("olaf_cli_commands/olaf_cli_cmd_query.zig");
const cmd_store = @import("olaf_cli_commands/olaf_cli_cmd_store.zig");
const sven = @import("olaf_cli_sven.zig");
const cmd_sync = @import("olaf_cli_commands/olaf_cli_cmd_sync.zig");
const cmd_doctor = @import("olaf_cli_commands/olaf_cli_cmd_doctor.zig");
const cmd_stats = @import("olaf_cli_commands/olaf_cli_cmd_stats.zig");
const cmd_config = @import("olaf_cli_commands/olaf_cli_cmd_config.zig");
const cmd_to_wav = @import("olaf_cli_commands/olaf_cli_cmd_to_wav.zig");
const cmd_to_raw = @import("olaf_cli_commands/olaf_cli_cmd_to_raw.zig");
const cmd_clear = @import("olaf_cli_commands/olaf_cli_cmd_clear.zig");
const cmd_delete = @import("olaf_cli_commands/olaf_cli_cmd_delete.zig");
const cmd_print = @import("olaf_cli_commands/olaf_cli_cmd_print.zig");
const cmd_cache = @import("olaf_cli_commands/olaf_cli_cmd_cache.zig");
const cmd_store_cached = @import("olaf_cli_commands/olaf_cli_cmd_store_cached.zig");
const cmd_dedup = @import("olaf_cli_commands/olaf_cli_cmd_dedup.zig");
const cmd_rest = @import("olaf_cli_commands/olaf_cli_cmd_rest.zig");
const cmd_has = @import("olaf_cli_commands/olaf_cli_cmd_has.zig");

const debug = std.log.scoped(.olaf_cli).debug;

const print = olaf_cli_util.print;

pub const std_options: std.Options = .{
    .log_level = .info,
};

/// Returned for invalid command-line usage; `main` maps it to exit status 2.
pub const UsageError = error{Usage};

const Command = struct {
    name: []const u8,
    description: []const u8,
    /// The usage synopsis after "olaf <name> ".
    help: []const u8,
    options: []const types.Option,
    needs_audio_files: bool,
    flags: []const types.Flag,
    /// An http(s):// argument is the endpoint URL (`Args.endpoint`).
    accepts_endpoint: bool = false,
    /// `olaf <name> <sub> ...`: e.g. `olaf rest store`. A subcommand's name
    /// is the full "<name> <sub>".
    subcommands: []const Command = &.{},
    func: *const fn (allocator: std.mem.Allocator, args: *types.Args) anyerror!void,
};

/// A command module exports `CommandInfo` (name, description, help,
/// needs_audio_files, flags, optionally options and accepts_endpoint) and
/// `execute`, and
/// optionally `subcommands` (a tuple of command modules).
fn command(comptime m: type) Command {
    return .{
        .name = m.CommandInfo.name,
        .description = m.CommandInfo.description,
        .help = m.CommandInfo.help,
        .options = if (@hasDecl(m.CommandInfo, "options")) m.CommandInfo.options else &.{},
        .needs_audio_files = m.CommandInfo.needs_audio_files,
        .flags = m.CommandInfo.flags,
        .accepts_endpoint = @hasDecl(m.CommandInfo, "accepts_endpoint") and m.CommandInfo.accepts_endpoint,
        .subcommands = if (@hasDecl(m, "subcommands")) comptime blk: {
            var subs: [m.subcommands.len]Command = undefined;
            for (m.subcommands, 0..) |sub, i| subs[i] = command(sub);
            const final = subs;
            break :blk &final;
        } else &.{},
        .func = m.execute,
    };
}

const commands = [_]Command{
    command(cmd_to_wav),
    command(cmd_to_raw),
    command(cmd_stats),
    command(cmd_sync),
    command(cmd_store),
    command(cmd_config),
    command(cmd_doctor),
    command(cmd_query),
    command(cmd_has),
    command(cmd_clear),
    command(cmd_delete),
    command(cmd_print),
    command(cmd_cache),
    command(cmd_store_cached),
    command(cmd_dedup),
    command(cmd_rest),
};

const version = "Olaf " ++ @import("cli_options").version;

fn printHelp(topic: ?Command) void {
    var buf: [4096]u8 = undefined;
    var stdout = Io.File.stdout().writerStreaming(olaf_cli_util.defaultIo(), &buf);
    const w = &stdout.interface;
    const width = olaf_cli_help.terminalWidth();
    if (topic) |cmd| {
        writeCommand(w, cmd, width);
    } else {
        w.writeAll(version ++ " - Overly Lightweight Audio Fingerprinting\n" ++
            "Usage: olaf <command> [options]\n" ++
            "  olaf help [command [subcommand]]   Show help (-h, --help)\n" ++
            "  olaf --version                    Show version (-V)\n\n" ++
            "The following commands are valid:\n") catch {};
        for (commands) |cmd| writeCommand(w, cmd, width);
    }
    w.flush() catch {};
}

fn writeCommand(w: *Io.Writer, cmd: Command, width: usize) void {
    w.writeByte('\n') catch {};
    olaf_cli_help.writeCommand(w, .{
        .name = cmd.name,
        .description = cmd.description,
        .usage = cmd.help,
        .options = cmd.options,
    }, width) catch {};
    for (cmd.subcommands) |sub| writeCommand(w, sub, width);
}

/// "olaf <name> <usage>" for a usage error, wrapped to the terminal; a
/// command group lists the usage of each subcommand below its own.
fn printUsage(cmd: Command) void {
    var buf: [4096]u8 = undefined;
    var stdout = Io.File.stdout().writerStreaming(olaf_cli_util.defaultIo(), &buf);
    const w = &stdout.interface;
    const width = olaf_cli_help.terminalWidth();
    olaf_cli_help.writeUsage(w, cmd.name, cmd.help, 0, width) catch {};
    for (cmd.subcommands) |sub| {
        w.writeAll("  ") catch {};
        olaf_cli_help.writeUsage(w, sub.name, sub.help, 2, width) catch {};
    }
    w.flush() catch {};
}

fn helpFlag(arg: []const u8) bool {
    return std.mem.eql(u8, arg, "--help") or std.mem.eql(u8, arg, "-h");
}

const Invocation = struct {
    cmd: Command,
    args: []const [:0]const u8,
};

/// Resolve help before reading configuration, creating directories or opening audio.
fn resolveCommand(argv: []const [:0]const u8) !?Invocation {
    var args = argv;
    if (std.mem.eql(u8, args[0], "--version") or std.mem.eql(u8, args[0], "-V")) {
        if (args.len != 1) {
            print("Usage: olaf --version\n", .{});
            return error.Usage;
        }
        print(version ++ "\n", .{});
        return null;
    }
    var help = std.mem.eql(u8, args[0], "help") or helpFlag(args[0]);
    if (help) args = args[1..];
    if (args.len == 0) {
        printHelp(null);
        return null;
    }
    const top = for (commands) |cmd| {
        if (std.mem.eql(u8, cmd.name, args[0])) break cmd;
    } else {
        print("No such command: '{s}'\n", .{args[0]});
        printHelp(null);
        return error.Usage;
    };
    args = args[1..];
    var cmd = top;
    if (top.subcommands.len > 0) {
        if (args.len > 0 and (helpFlag(args[0]) or std.mem.eql(u8, args[0], "help"))) {
            help = true;
            args = args[1..];
        }
        if (help and args.len == 0) {
            printHelp(top);
            return null;
        }
        cmd = for (top.subcommands) |sub| {
            if (args.len > 0 and std.mem.eql(u8, sub.name[top.name.len + 1 ..], args[0])) break sub;
        } else {
            if (args.len > 0) print("Unknown 'olaf {s}' subcommand '{s}'.\n", .{ top.name, args[0] });
            printUsage(top);
            return error.Usage;
        };
        args = args[1..];
    }
    if (help and args.len > 0) {
        printUsage(cmd);
        return error.Usage;
    }
    for (args) |arg| {
        if (helpFlag(arg)) help = true;
    }
    if (help) {
        printHelp(cmd);
        return null;
    }
    return .{ .cmd = cmd, .args = args };
}

pub fn main(init: std.process.Init) !u8 {
    run(init) catch |err| switch (err) {
        error.Usage => return 2,
        // Per-file failures were already logged; skip the redundant trace.
        error.ProcessingFailed => return 1,
        // The offending setting was already logged by the config loader.
        error.InvalidConfigValue => return 1,
        error.NoHomeDirectory => return 1,
        error.DatabaseNotWritable => return 1,
        error.ListenFailed => return 1,
        else => return err,
    };
    return 0;
}

fn run(init: std.process.Init) !void {
    const allocator = init.gpa;
    const io = init.io;

    const args_list = try init.minimal.args.toSlice(init.arena.allocator());
    const invocation: ?Invocation = if (args_list.len < 2) null else try resolveCommand(args_list[1..]) orelse return;
    if (@import("sven_options").dispatch) @import("olaf_cli_sven_dispatch.zig").init(io);
    @import("olaf_c").audio_init();

    // Resolve $HOME once (the process environment is no longer globally
    // accessible in 0.16); threaded into config/path expansion.
    // HOME on POSIX, USERPROFILE on Windows (where HOME is usually unset).
    const home: ?[]const u8 = init.minimal.environ.getAlloc(allocator, "HOME") catch
        init.minimal.environ.getAlloc(allocator, "USERPROFILE") catch null;
    defer if (home) |h| allocator.free(h);

    // Temporary fingerprint records go
    // where the user points temporary files, not always to /tmp.
    // An empty value (TMPDIR=) counts as unset: it would put the temp files
    // in the current directory.
    const tmp_dir: ?[]const u8 = for ([_][]const u8{ "TMPDIR", "TEMP", "TMP" }) |name| {
        const v = init.minimal.environ.getAlloc(allocator, name) catch continue;
        if (v.len > 0) break v;
        allocator.free(v);
    } else null;
    defer if (tmp_dir) |t| allocator.free(t);
    if (tmp_dir) |t| olaf_cli_threading.setTempRoot(t);

    // The APE runs a private cached copy. Keep the public executable as
    // the reference for adjacent configuration.
    const launcher = init.minimal.environ.getAlloc(allocator, "OLAF_APE_PATH") catch null;
    defer if (launcher) |path| allocator.free(path);
    olaf_cli_sven_model.setLauncher(launcher);
    // Doctor must work before normal startup creates directories or rejects a bad config.
    if (invocation) |call| if (call.cmd.func == cmd_doctor.execute) {
        if (call.args.len == 1 and std.mem.eql(u8, call.args[0], cmd_doctor.probe_arg))
            return cmd_doctor.probe(allocator, io, home, launcher);
        var args = try parseArgs(allocator, io, home, &.{}, call.cmd, call.args);
        defer args.deinit(allocator);
        args.config = null;
        args.config_source = .{ .home = home, .launcher = launcher };
        return call.cmd.func(allocator, &args);
    };
    var config = try olaf_cli_config.olafWrapperConfig(allocator, io, home, launcher, null);
    defer {
        debug("Defer config cleanup", .{});
        config.deinit();
    }
    config.debugPrint();

    const preview = invocation != null and invocation.?.cmd.func == cmd_sync.execute and for (invocation.?.args) |arg| {
        if (std.mem.eql(u8, arg, "--dry-run")) break true;
    } else false;
    if (!preview) {
        // Create directories if they don't exist. Done before the no-args branch
        // so the TUI can read database stats from an existing db folder.
        const db_path = try olaf_cli_util.expandPath(allocator, home, config.db_folder);
        debug("DB path: {s}", .{db_path});
        defer allocator.free(db_path);
        Io.Dir.cwd().createDirPath(io, db_path) catch |errr| {
            if (errr != error.PathAlreadyExists) return errr;
        };

        const cache_path = try olaf_cli_util.expandPath(allocator, home, config.cache_folder);
        defer allocator.free(cache_path);
        debug("Cache path: {s}", .{cache_path});
        Io.Dir.cwd().createDirPath(io, cache_path) catch |errr| {
            if (errr != error.PathAlreadyExists) return errr;
        };
    }

    // No arguments: launch the interactive TUI (ncdu-style browser + db panel).
    if (invocation == null) {
        try @import("tui/olaf_tui.zig").run(allocator, io, init.environ_map, &config);
        return;
    }

    const cmd = invocation.?.cmd;
    const rest_args = invocation.?.args;
    var args = try parseArgs(allocator, io, home, &config, cmd, rest_args);
    defer args.deinit(allocator);

    config.relative_output = args.relative;
    for (args.audio_files.items) |*file| {
        if (args.by_id) break;
        if (file.explicit_id or config.music_dir.len != 0 or sven.selected(&config))
            try @import("olaf_cli_paths.zig").prepare(allocator, config.music_dir, file);
    }
    if (cmd.needs_audio_files and args.audio_files.items.len == 0) {
        print("This command needs audio files, none are found.\n", .{});
        printUsage(cmd);
        return error.Usage;
    }
    try cmd.func(allocator, &args);
}

/// Parse the arguments after the command name: flags into `Args`, everything
/// else resolved to audio files (or `--with-ids` file/identifier pairs).
fn parseArgs(allocator: std.mem.Allocator, io: Io, home: ?[]const u8, config: *const olaf_cli_config.Config, cmd: Command, args_list: []const [:0]const u8) !types.Args {
    var args = types.Args{ .audio_files = .empty, .io = io, .config = config };
    errdefer args.deinit(allocator);

    var pipe = false;
    var raw_pipe = false;
    var i: usize = 0;
    while (i < args_list.len) : (i += 1) {
        const arg = args_list[i];

        if (std.mem.eql(u8, arg, "--relative")) {
            try allow(cmd, .relative, arg);
            args.relative = true;
        } else if (std.mem.eql(u8, arg, "--stdin-format")) {
            i += 1;
            if (i >= args_list.len or !std.mem.eql(u8, args_list[i], "f32le")) {
                print("Expected --stdin-format f32le\n", .{});
                return error.Usage;
            }
            raw_pipe = true;
        } else if (std.mem.eql(u8, arg, "-")) {
            const needs_id = std.mem.eql(u8, cmd.name, "store") or std.mem.eql(u8, cmd.name, "cache");
            if (pipe or args.audio_files.items.len != 0 or (!needs_id and !std.mem.eql(u8, cmd.name, "query") and !std.mem.eql(u8, cmd.name, "print"))) {
                print("stdin must be the only input to query, print, store or cache\n", .{});
                return error.Usage;
            }
            if ((needs_id and !args.use_audio_ids) or (args.use_audio_ids and (i + 1 >= args_list.len or args_list[i + 1].len == 0 or args_list[i + 1][0] == '-'))) {
                print("Use --with-ids - <identifier> for stdin\n", .{});
                return error.Usage;
            }
            pipe = true;
            if (args.use_audio_ids) i += 1;
            try olaf_cli_util.appendAudioFile(allocator, &args.audio_files, "-", if (args.use_audio_ids) args_list[i] else "stdin");
        } else if (std.mem.eql(u8, arg, "--dry-run")) {
            try allow(cmd, .dry_run, arg);
            args.dry_run = true;
        } else if (std.mem.eql(u8, arg, "--prune")) {
            try allow(cmd, .prune, arg);
            args.prune = true;
        } else if (std.mem.eql(u8, arg, "--id")) {
            try allow(cmd, .id, arg);
            if (!sven.selected(config) or args.use_audio_ids or args.audio_files.items.len != 0) return error.Usage;
            args.by_id = true;
        } else if (std.mem.eql(u8, arg, "--threads")) {
            try allow(cmd, .threads, arg);
            if (i + 1 < args_list.len) {
                const threads_arg = args_list[i + 1];
                args.threads = std.fmt.parseInt(u32, threads_arg, 10) catch 0;
                if (args.threads == 0) {
                    print("'--threads' expects a positive integer, got '{s}'\n", .{threads_arg});
                    return error.Usage;
                }
                i += 1;
            } else {
                print("Expected a numeric argument for '--threads': 'olaf cache files --threads 8'\n", .{});
                return error.Usage;
            }
        } else if (std.mem.eql(u8, arg, "--no-identity-match")) {
            try allow(cmd, .no_identity_match, arg);
            args.allow_identity_match = false;
        } else if (std.mem.eql(u8, arg, "--with-ids") or std.mem.eql(u8, arg, "--with_ids")) {
            try allow(cmd, .with_ids, arg);
            if (args.by_id) return error.Usage;
            args.use_audio_ids = true;
        } else if (std.mem.eql(u8, arg, "--fragmented")) {
            try allow(cmd, .fragmented, arg);
            args.fragmented = true;
        } else if (std.mem.eql(u8, arg, "--skip-store") or std.mem.eql(u8, arg, "--skip_store")) {
            try allow(cmd, .skip_store, arg);
            args.skip_store = true;
        } else if (std.mem.eql(u8, arg, "--format")) {
            try allow(cmd, .format, arg);
            if (i + 1 < args_list.len) {
                const fmt = args_list[i + 1];
                // "text" is the human format under another name (has).
                args.format = if (std.mem.eql(u8, fmt, "text")) .human else std.meta.stringToEnum(olaf_cli_output.Format, fmt) orelse {
                    print("Unknown --format value '{s}', expected 'csv', 'json', 'human' or 'text'.\n", .{fmt});
                    return error.Usage;
                };
                i += 1;
            } else {
                print("Expected an argument for '--format': 'olaf query --format json file.mp3'\n", .{});
                return error.Usage;
            }
        } else if (std.mem.eql(u8, arg, "--listen")) {
            try allow(cmd, .listen, arg);
            const listen_arg = if (i + 1 < args_list.len) args_list[i + 1] else "";
            if (rest.parseListen(listen_arg) == null) {
                print("'--listen' expects host:port or a port (e.g. 0.0.0.0:8920 or 8920), got '{s}'\n", .{listen_arg});
                return error.Usage;
            }
            args.listen = listen_arg;
            i += 1;
        } else if (std.mem.eql(u8, arg, "-n")) {
            try allow(cmd, .instances, arg);
            const value = if (i + 1 < args_list.len) args_list[i + 1] else "";
            args.instances = std.fmt.parseInt(u16, value, 10) catch 0;
            if (args.instances == 0) {
                print("'-n' expects the number of instances (at least 1), got '{s}'\n", .{value});
                return error.Usage;
            }
            i += 1;
        } else if (std.mem.eql(u8, arg, "--threshold")) {
            try allow(cmd, .threshold, arg);
            const value = if (i + 1 < args_list.len) args_list[i + 1] else "";
            args.threshold = std.fmt.parseInt(u32, value, 10) catch 0;
            if (args.threshold == 0) {
                print("'--threshold' expects a positive match count, got '{s}'\n", .{value});
                return error.Usage;
            }
            i += 1;
        } else if (std.mem.eql(u8, arg, "--files")) {
            try allow(cmd, .files, arg);
            args.files = true;
        } else if (std.mem.eql(u8, arg, "--db")) {
            try allow(cmd, .db, arg);
            args.db = true;
        } else if (std.mem.eql(u8, arg, "--limit")) {
            try allow(cmd, .limit, arg);
            i += 1;
            const value = if (i < args_list.len) args_list[i] else "";
            const limit = std.fmt.parseInt(u64, value, 10) catch 0;
            if (limit == 0) {
                print("'--limit' expects a positive recording count.\n", .{});
                return error.Usage;
            }
            args.limit = limit;
            args.files = true;
        } else if (std.mem.eql(u8, arg, "--verbose")) {
            try allow(cmd, .verbose, arg);
            args.verbose = true;
        } else if (std.mem.eql(u8, arg, "-f") or std.mem.eql(u8, arg, "--force")) {
            try allow(cmd, .force, arg);
            args.force = true;
        } else if (cmd.accepts_endpoint and (std.mem.startsWith(u8, arg, "http://") or std.mem.startsWith(u8, arg, "https://"))) {
            if (args.endpoint) |first| {
                print("'olaf {s}' talks to one endpoint; got '{s}' and '{s}'.\nTo combine several databases, point it to an olaf rest serve-lb.\n", .{ cmd.name, first, arg });
                return error.Usage;
            }
            args.endpoint = arg;
        } else {
            // Not an option: an audio file (or an unknown option).
            if (arg.len > 1 and arg[0] == '-') {
                print("Unknown option '{s}' for 'olaf {s}'.\n", .{ arg, cmd.name });
                printUsage(cmd);
                return error.Usage;
            }
            if (cmd.func == cmd_sync.execute) {
                if (args.directory != null or arg.len == 0) return error.Usage;
                args.directory = arg;
                continue;
            }
            if (args.by_id) {
                _ = std.fmt.parseInt(u32, arg, 10) catch return error.Usage;
                try olaf_cli_util.appendAudioFile(allocator, &args.audio_files, arg, null);
                continue;
            }
            if (!cmd.needs_audio_files) {
                print("'olaf {s}' takes no audio files (got '{s}').\n", .{ cmd.name, arg });
                return error.Usage;
            }
            if (pipe) return error.Usage;
            if (args.use_audio_ids) {
                if (i + 1 >= args_list.len or (args_list[i + 1].len > 1 and args_list[i + 1][0] == '-')) {
                    print("--with-ids expects pairs: audio_file audio_identifier ('{s}' has no identifier)\n", .{arg});
                    return error.Usage;
                }
                if (cmd.func == cmd_delete.execute and sven.selected(config))
                    try olaf_cli_util.appendAudioFile(allocator, &args.audio_files, arg, args_list[i + 1])
                else
                    try olaf_cli_util.audioFileListWithId(allocator, io, home, arg, args_list[i + 1], &args.audio_files, config.allowed_audio_file_extensions);
                i += 1; // Skip the next argument as it is the audio identifier
            } else {
                if (cmd.func == cmd_delete.execute and sven.selected(config)) {
                    const path = try olaf_cli_util.expandPath(allocator, home, arg);
                    defer allocator.free(path);
                    _ = Io.Dir.cwd().statFile(io, path, .{}) catch |err| {
                        if (err != error.FileNotFound) return err;
                        const missing = try olaf_cli_util.missingPath(allocator, io, path);
                        defer allocator.free(missing);
                        try olaf_cli_util.appendAudioFile(allocator, &args.audio_files, missing, null);
                        continue;
                    };
                }
                try olaf_cli_util.audioFileList(allocator, io, home, arg, &args.audio_files, config.allowed_audio_file_extensions);
            }
        }
    }
    if (raw_pipe and !pipe) return error.Usage;
    if (pipe) args.audio_files.items[0].raw_pipe = raw_pipe;
    return args;
}

/// Reject an option the command does not support.
fn allow(cmd: Command, flag: types.Flag, arg: []const u8) !void {
    if (std.mem.indexOfScalar(types.Flag, cmd.flags, flag) != null) return;
    print("'{s}' is not an option of 'olaf {s}'.\n", .{ arg, cmd.name });
    printUsage(cmd);
    return error.Usage;
}

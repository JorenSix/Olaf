const std = @import("std");
const types = @import("../olaf_cli_types.zig");
const util = @import("../olaf_cli_util.zig");
const session = @import("../olaf_cli_session.zig");
const paths = @import("../olaf_cli_paths.zig");
const sven = @import("../olaf_cli_sven.zig");
const Str = []const u8;

pub const CommandInfo = struct {
    pub const name = "sync";
    pub const description = "Synchronize Sven recordings below a directory (default music_dir).";
    pub const help = "[directory] [--dry-run] [--prune] [--force] [--threads n] [--format human|json]";
    pub const needs_audio_files = false;
    pub const flags = &[_]types.Flag{ .dry_run, .prune, .force, .threads, .format };
    pub const options = &[_]types.Option{
        .{ .name = "--dry-run", .text = "Show changes without writing." },
        .{ .name = "--prune", .text = "Only remove missing recordings." },
        .{ .name = "--force", .text = "Allow removing every recording in scope." },
    };
};

fn missing(io: std.Io, path: Str) !bool {
    _ = std.Io.Dir.cwd().statFile(io, path, .{ .follow_symlinks = false }) catch |err| {
        if (err == error.FileNotFound) return true;
        return err;
    };
    return false;
}

const Removal = struct { id: u32, path: Str, identity: Str };
const Plan = struct {
    a: std.mem.Allocator,
    io: std.Io,
    root: Str,
    scope: Str,
    found: std.StringHashMapUnmanaged(bool) = .empty,
    indexed: usize = 0,
    unchanged: usize = 0,
    remove: std.ArrayList(Removal) = .empty,

    pub fn record(self: *Plan, id: u32, meta: session.ResourceMeta) !void {
        if (!paths.managed(meta.path)) {
            // Unmarked legacy paths can also be custom IDs. Never take ownership.
            if (self.found.getPtr(meta.path)) |seen| seen.* = true;
            return;
        }
        const relative = paths.relative(meta.path) != null;
        if (relative and self.root.len == 0) return;
        const path = try paths.display(self.a, self.root, meta.path, false);
        if (!paths.under(self.scope, path) or relative != paths.under(self.root, path)) return;
        self.indexed += 1;
        if (self.found.getPtr(path)) |seen| {
            seen.* = true;
        } else if (try missing(self.io, path)) {
            try self.remove.append(self.a, .{ .id = id, .path = path, .identity = try self.a.dupe(u8, meta.path) });
            return;
        }
        self.unchanged += 1;
    }
};

fn directory(io: std.Io, path: Str) !void {
    var d = try std.Io.Dir.cwd().openDir(io, path, .{ .iterate = true, .follow_symlinks = false });
    defer d.close(io);
}

pub fn execute(allocator: std.mem.Allocator, args: *types.Args) !void {
    const config = args.config.?;
    if (!sven.selected(config) or args.storeFormat() == .csv) {
        util.print("sync requires Sven and --format human or json.\n", .{});
        return error.Usage;
    }
    var arena = std.heap.ArenaAllocator.init(allocator);
    defer arena.deinit();
    const a = arena.allocator();
    const root = config.music_dir;
    const requested = args.directory orelse root;
    if (requested.len == 0) {
        util.print("Set music_dir or supply a directory to sync.\n", .{});
        return error.Usage;
    }
    const expanded = try util.expandPath(a, config.home, requested);
    const scope = try std.Io.Dir.cwd().realPathFileAlloc(args.io, expanded, a);
    try directory(args.io, scope);
    var plan: Plan = .{ .a = a, .io = args.io, .root = root, .scope = scope };
    var files: std.ArrayList(util.AudioFileWithId) = .empty;
    try util.audioFileList(a, args.io, config.home, scope, &files, config.allowed_audio_file_extensions);
    var unique: usize = 0;
    for (files.items) |file| {
        if (!paths.under(scope, file.path) or plan.found.contains(file.path)) continue;
        try plan.found.put(a, file.path, false);
        files.items[unique] = file;
        unique += 1;
    }
    // Release the metadata snapshot before any writer opens.
    if (try session.ReadDb.open(allocator, config)) |db| {
        var reader = db;
        defer reader.close();
        _ = try reader.report(&plan);
    }
    var add: std.ArrayList(Str) = .empty;
    if (!args.prune) {
        for (files.items[0..unique]) |file| {
            if (plan.found.get(file.path).?) continue;
            var f = file;
            f.identifier = try paths.identity(a, root, file.path);
            files.items[add.items.len] = f;
            try add.append(a, file.path);
        }
    }
    const removals = plan.remove.items;
    const guard = removals.len != 0 and removals.len == plan.indexed;
    if (args.storeFormat() == .json) {
        var buf: [4096]u8 = undefined;
        var out = std.Io.File.stdout().writerStreaming(args.io, &buf);
        const remove = try a.alloc(Str, removals.len);
        for (removals, remove) |r, *p| p.* = r.path;
        try std.json.Stringify.value(.{ .directory = scope, .dry_run = args.dry_run, .prune = args.prune, .indexed = plan.indexed, .found = unique, .unchanged = plan.unchanged, .add = add.items, .remove = remove, .requires_force = guard }, .{}, &out.interface);
        try out.interface.writeByte('\n');
        try out.interface.flush();
    } else {
        if (args.dry_run) {
            for (add.items) |p| util.print("+ {s}\n", .{p});
            for (removals) |r| util.print("- {s}\n", .{r.path});
        }
        util.print("Sync plan for {s}  indexed {d}  found {d}  unchanged {d}  add {d}  remove {d}\n", .{ scope, plan.indexed, unique, plan.unchanged, add.items.len, removals.len });
    }
    if (guard and !args.force) {
        try std.Io.File.stderr().writeStreamingAll(args.io, "Removing every indexed recording in scope requires --force.\n");
        if (!args.dry_run) return error.Usage;
    }
    if (args.dry_run) return;
    if (add.items.len != 0) try @import("../olaf_cli_threading.zig").executeParallel(args.io, allocator, files.items[0..add.items.len], config, .Store, args.threads, true, .csv, args.storeFormat(), null);
    if (removals.len != 0) try directory(args.io, scope);
    for (removals) |r| {
        if (!try missing(args.io, r.path)) return error.LibraryChanged;
        _ = try sven.delete(allocator, r.id, r.identity, config) orelse return error.LibraryChanged;
    }
}

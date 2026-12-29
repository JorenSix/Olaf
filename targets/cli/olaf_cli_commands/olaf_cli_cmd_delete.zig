const std = @import("std");
const olaf_cli_threading = @import("../olaf_cli_threading.zig");
const types = @import("../olaf_cli_types.zig");
const util = @import("../olaf_cli_util.zig");

const print = util.print;

pub const CommandInfo = struct {
    pub const name = "delete";
    pub const description = "Delete fingerprints from the database by audio identifier.";
    pub const help = "--id <Sven numeric IDs...> | [audio_file...] | --with-ids [[audio_file audio_identifier] ...]";
    pub const needs_audio_files = true;
    pub const flags = &[_]types.Flag{ .with_ids, .id };
};

pub fn execute(allocator: std.mem.Allocator, args: *types.Args) !void {
    if (args.audio_files.items.len == 0) {
        print("No audio files provided to delete.\n", .{});
        return;
    }

    const config = args.config.?;
    const sven = @import("../olaf_cli_sven.zig");
    if (sven.selected(config)) {
        const session = @import("../olaf_cli_session.zig");
        const output = @import("../olaf_cli_output.zig");
        const files = args.audio_files.items;
        for (files, 0..) |file, i| {
            const result = try session.deleteSven(allocator, config, file.identifier, args.by_id);
            const name = if (file.explicit_id) @import("../olaf_cli_paths.zig").text(file.identifier) else file.path;
            switch (result) {
                .deleted => |n| try output.writeDeleteRecord(i, files.len, name, n, ""),
                .not_indexed => try output.writeDeleteRecord(i, files.len, name, null, "not indexed"),
                .no_database => try output.writeDeleteRecord(i, files.len, name, null, "no database yet"),
            }
        }
        return;
    }

    // Deletes are LMDB writes and serialize on the writer lock anyway, so run
    // them one by one; executeParallel still applies the shared failure
    // policy (log, continue, error.ProcessingFailed at the end).
    try olaf_cli_threading.executeParallel(
        args.io,
        allocator,
        args.audio_files.items,
        args.config.?,
        .Delete,
        1,
        true,
        .csv,
        .human,
        null,
    );
}

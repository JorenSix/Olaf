const std = @import("std");
const types = @import("../olaf_cli_types.zig");
const olaf_cli_util = @import("../olaf_cli_util.zig");

const print = olaf_cli_util.print;

pub const CommandInfo = struct {
    pub const name = "config";
    pub const description = "Prints the current configuration in use.";
    pub const help = "";
    pub const needs_audio_files = false;
    pub const flags = &[_]types.Flag{};
};

pub fn execute(_: std.mem.Allocator, args: *types.Args) !void {
    if (args.config) |config| {
        print("Current Olaf Configuration:\n", .{});
        try config.infoPrint();
        const options = @import("sven_options");
        const kernels = if (options.dispatch) @import("../olaf_cli_sven_dispatch.zig").name() else options.kernels;
        print("Sven kernels: {s}\n", .{kernels});
    } else {
        print("No configuration loaded.\n", .{});
    }
}

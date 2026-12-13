const std = @import("std");
const session = @import("../olaf_cli_session.zig");
const core = @import("../olaf_cli_core.zig");
const threading = @import("../olaf_cli_threading.zig");
const types = @import("../olaf_cli_types.zig");

pub const CommandInfo = struct {
    pub const name = "print";
    pub const description = "Print JSON Lines for one audio file using the configured preset. The axis record precedes peaks and fingerprint hashes. Frame indices are in hops and frequencies are in Hz.";
    pub const options = &[_]types.Option{
        .{ .name = "--verbose", .text = "Include a spectrum record for every frame." },
    };
    pub const help = "[--verbose] audio_file";
    pub const needs_audio_files = true;
    pub const flags = &[_]types.Flag{.verbose};
};

pub fn execute(allocator: std.mem.Allocator, args: *types.Args) !void {
    if (args.audio_files.items.len != 1) {
        std.log.err("olaf print expects exactly one audio file", .{});
        return error.Usage;
    }
    const config = args.config.?;
    var settings = try core.CoreConfig.init(allocator, config);
    defer settings.deinit();
    const raw = try threading.TempRaw.create(args.io, allocator, args.audio_files.items[0].path, config, null);
    defer raw.deinit();
    const path = try allocator.dupeSentinel(u8, raw.path, 0);
    defer allocator.free(path);
    const preset = try allocator.dupeSentinel(u8, config.preset, 0);
    defer allocator.free(preset);
    const profile = session.extractionProfile(config);
    if (!core.c.olaf_diagnostics_print_index(
        settings.ptr,
        path.ptr,
        preset.ptr,
        &profile,
        @intCast(config.bands_per_octave),
        @intCast(config.minimum_frequency),
        @intCast(config.maximum_frequency),
        @intCast(config.reference_frequency),
        @intCast(config.robust_index_triplets),
        args.verbose,
    )) {
        std.log.err("Failed to extract diagnostics for preset '{s}'", .{config.preset});
        return error.ProcessingFailed;
    }
}

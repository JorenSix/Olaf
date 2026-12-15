// SPDX-License-Identifier: AGPL-3.0-or-later
const std = @import("std");
const c = @import("olaf_c");
const Stream = @import("audio.zig").Stream;

fn convert(a: std.mem.Allocator, path: []const u8, output: []const u8, rate: u32, wav: bool) !void {
    const d = try Stream.file(a, path, &.{ .target_sample_rate = rate });
    defer d.deinit();
    const dest = try a.dupeSentinel(u8, output, 0);
    defer a.free(dest);
    if (c.audio_export(d.decoder, dest.ptr, @intFromBool(wav)) < 0) return error.AudioExportFailed;
}

pub fn convertToRaw(a: std.mem.Allocator, _: std.Io, path: []const u8, output: []const u8, rate: u32) !void {
    return convert(a, path, output, rate, false);
}
pub fn convertToWav(a: std.mem.Allocator, _: std.Io, path: []const u8, output: []const u8, rate: u32) !void {
    return convert(a, path, output, rate, true);
}

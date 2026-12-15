// SPDX-License-Identifier: AGPL-3.0-or-later
const std = @import("std");
const c = @import("olaf_c");

pub fn preview(a: std.mem.Allocator, path: ?[]const u8, data: []const u8, start: f64, duration: f64, wav: bool) ![]u8 {
    const name = if (path) |p| try a.dupeSentinel(u8, p, 0) else null;
    defer if (name) |n| a.free(n);
    if (name == null and data.len == 0) return error.NoAudio;
    const decoder = c.audio_open(if (name) |n| n.ptr else null, if (name == null) data.ptr else null, data.len, 44100, 0) orelse return error.AudioOpenFailed;
    defer c.audio_destroy(decoder);
    var bytes: [*c]u8 = null;
    const n = c.audio_preview(decoder, start, duration, @intFromBool(wav), &bytes);
    defer c.audio_free(bytes);
    if (n <= 0) return error.NoAudio;
    return a.dupe(u8, bytes[0..@intCast(n)]);
}

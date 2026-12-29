// SPDX-License-Identifier: AGPL-3.0-or-later
const std = @import("std");
const c = @import("olaf_c");
const Config = @import("olaf_cli_config.zig").Config;

pub const Input = union(enum) {
    raw: []const u8,
    decoded: *c.Decoder,

    /// Why processing stopped: damaged audio, or the given error. Decoders remember a failure.
    pub fn reason(self: Input, other: anyerror) anyerror {
        var none: [1]f32 = undefined;
        const corrupt = self == .decoded and c.audio_read(self.decoded, &none, 0) < 0;
        return if (corrupt) error.CorruptAudio else other;
    }
};

pub const Stream = struct {
    decoder: *c.Decoder,
    offset: u64 = 0,

    pub fn open(a: std.mem.Allocator, item: @import("olaf_cli_util.zig").AudioFileWithId, cfg: *const Config) !Stream {
        if (item.raw_pipe) return .{ .decoder = c.audio_open(null, null, 0, @intCast(cfg.target_sample_rate), 1) orelse return error.AudioOpenFailed };
        return file(a, item.path, cfg);
    }
    pub fn file(a: std.mem.Allocator, path: []const u8, cfg: *const Config) !Stream {
        const name = try a.dupeSentinel(u8, path, 0);
        defer a.free(name);
        const pipe = std.mem.eql(u8, path, "-");
        const raw = std.ascii.endsWithIgnoreCase(path, ".raw");
        return .{ .decoder = c.audio_open(if (pipe) null else name.ptr, null, 0, @intCast(cfg.target_sample_rate), @intFromBool(raw)) orelse return error.AudioOpenFailed };
    }

    pub fn memory(data: []const u8, cfg: *const Config) !Stream {
        if (data.len == 0) return error.AudioOpenFailed;
        return .{ .decoder = c.audio_open(null, data.ptr, data.len, @intCast(cfg.target_sample_rate), 0) orelse return error.AudioOpenFailed };
    }

    pub fn input(self: Stream) Input {
        return .{ .decoded = self.decoder };
    }
    pub fn deinit(self: Stream) void {
        c.audio_destroy(self.decoder);
    }

    pub fn next(self: *Stream, cfg: *const Config) !?f32 {
        const rate: i64 = cfg.target_sample_rate;
        const overlap = std.math.cast(c_int, rate * cfg.fragment_overlap_in_seconds) orelse return error.InvalidConfigValue;
        const rc = c.audio_next(self.decoder, rate * cfg.fragment_duration_in_seconds, overlap);
        if (rc < 0) return error.AudioOpenFailed;
        if (rc == 0) return null;
        const start = self.offset;
        self.offset += cfg.fragment_duration_in_seconds - cfg.fragment_overlap_in_seconds;
        return @floatFromInt(start);
    }
};

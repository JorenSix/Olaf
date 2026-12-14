// Freestanding C ABI boundary. Cosmopolitan owns startup, OS calls and TLS.
const std = @import("std");

export fn olaf_sha256(data: [*]const u8, len: usize, digest: *[32]u8) void {
    std.crypto.hash.sha2.Sha256.hash(data[0..len], digest, .{});
}

//! The trained network of the `sven` preset and the centers of its cells, see
//! support/eval/embedding/README.md. Normal programs contain the network. The programs inside
//! olaf.com read the single copy that is stored next to them in that file.
const std = @import("std");
const Io = std.Io;

const c = @import("olaf_c");
const olaf_cli_util = @import("olaf_cli_util.zig");
const shared = @import("sven_options").shared;

const file = @embedFile("sven_model");
const header_size = c.OLAF_SVEN_MODEL_MAGIC_SIZE + c.OLAF_SVEN_MODEL_DIGEST_SIZE;

/// Every program knows the first bytes, which identify the network. Only the used parts of
/// an embedded file end up in a program.
const header: [header_size]u8 = file[0..header_size].*;
const contained: [if (shared) 0 else file.len]u8 align(16) = if (shared) .{} else file.*;

/// Name in olaf.com, see targets/ape/package.py.
const member = "payload/olaf_sven.model";

/// Path of olaf.com when it started this program.
var launcher: ?[]const u8 = null;

/// The network from olaf.com, for all threads until the program stops.
var loaded: ?[]align(16) const u8 = null;
var mutex: Io.Mutex = .init;

/// Borrows the path.
pub fn setLauncher(path: ?[]const u8) void {
    launcher = path;
}

/// The SHA-256 of the network in hexadecimal digits.
pub fn digest() *const [c.OLAF_SVEN_MODEL_DIGEST_SIZE]u8 {
    return header[c.OLAF_SVEN_MODEL_MAGIC_SIZE..];
}

/// The complete model file.
pub fn data() ![]align(16) const u8 {
    if (!shared) return &contained;

    const io = olaf_cli_util.defaultIo();
    mutex.lockUncancelable(io);
    defer mutex.unlock(io);
    if (loaded == null) {
        const path = launcher orelse {
            std.log.err("the sven preset needs olaf.com, start that instead of the program it installed", .{});
            return error.InvalidSvenModel;
        };
        loaded = read(io, path) catch |err| {
            std.log.err("could not read the sven network from {s}: {s}", .{ path, @errorName(err) });
            return error.InvalidSvenModel;
        };
    }
    return loaded.?;
}

fn read(io: Io, path: []const u8) ![]align(16) const u8 {
    const archive = try Io.Dir.cwd().openFile(io, path, .{});
    defer archive.close(io);
    var buffer: [16 * 1024]u8 = undefined;
    var reader = archive.reader(io, &buffer);
    var entries = try std.zip.Iterator.init(&reader);
    while (try entries.next()) |entry| {
        if (entry.filename_len != member.len or entry.uncompressed_size != file.len) continue;
        var name: [member.len]u8 = undefined;
        if (!std.mem.eql(u8, try entry.getFilename(&reader, &name, .{}), member)) continue;

        const allocator = std.heap.page_allocator;
        const bytes = try allocator.alignedAlloc(u8, .@"16", file.len);
        errdefer allocator.free(bytes);
        var writer: Io.Writer = .fixed(bytes);
        try entry.extractTo(&reader, &writer);
        if (!intact(bytes)) return error.ChecksumMismatch;
        return bytes;
    }
    return error.FileNotFound;
}

fn intact(bytes: []const u8) bool {
    var hash: [std.crypto.hash.sha2.Sha256.digest_length]u8 = undefined;
    std.crypto.hash.sha2.Sha256.hash(bytes[header_size..], &hash, .{});
    return std.mem.eql(u8, bytes[0..header_size], &header) and std.mem.eql(u8, &std.fmt.bytesToHex(hash, .lower), digest());
}

test "the digest in a model file belongs to its contents" {
    try std.testing.expect(intact(file));
}

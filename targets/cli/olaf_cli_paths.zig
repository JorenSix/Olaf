//! File identities for the desktop CLI. The metadata string travels with
//! data.mdb. Never use a display path as the identity of a recording.
const std = @import("std");
const util = @import("olaf_cli_util.zig");
const c = @import("olaf_c");
const A = std.mem.Allocator;
const Str = []const u8;
const prefix = "@olaf1:";
pub const rel = prefix ++ "r:";
pub const abs = prefix ++ "a:";
const label = prefix ++ "i:";

pub fn under(root: Str, path: Str) bool {
    if (root.len == 0 or path.len <= root.len or !std.mem.startsWith(u8, path, root)) return false;
    return std.fs.path.isSep(root[root.len - 1]) or std.fs.path.isSep(path[root.len]);
}

pub fn validate(path: Str) !void {
    if (path.len == 0 or std.mem.indexOfAny(u8, path, "\\\x00\r\n") != null) return error.InvalidLibraryPath;
    if (path.len >= 2 and path[1] == ':') return error.InvalidLibraryPath;
    var parts = std.mem.splitScalar(u8, path, '/');
    while (parts.next()) |part| {
        if (part.len == 0 or std.mem.eql(u8, part, ".") or std.mem.eql(u8, part, "..")) return error.InvalidLibraryPath;
    }
}

pub fn tagged(a: A, tag: Str, path: Str) ![]u8 {
    if (tag.len + path.len >= 512 or std.mem.indexOfAny(u8, path, "\x00\r\n") != null) return error.InvalidRecordingIdentifier;
    return std.mem.concat(a, u8, &.{ tag, path });
}

pub fn explicit(a: A, root: Str, name: Str) ![]u8 {
    if (root.len == 0 and !std.mem.startsWith(u8, name, prefix)) return a.dupe(u8, name);
    return tagged(a, label, name);
}

pub fn identity(a: A, root: Str, path: Str) ![]u8 {
    if (!under(root, path)) return tagged(a, abs, path);
    const sub = std.mem.trimStart(u8, path[root.len..], std.fs.path.sep_str);
    const out = try tagged(a, rel, sub);
    errdefer a.free(out);
    if (std.fs.path.sep != '/') std.mem.replaceScalar(u8, out[rel.len..], std.fs.path.sep, '/');
    try validate(out[rel.len..]);
    return out;
}

pub fn prepare(a: A, root: Str, f: *util.AudioFileWithId) !void {
    const id = if (f.explicit_id) try explicit(a, root, f.identifier) else try identity(a, root, f.path);
    a.free(f.identifier);
    f.identifier = id;
}

pub fn relative(id: Str) ?Str {
    return if (std.mem.startsWith(u8, id, rel)) id[rel.len..] else null;
}
pub fn managed(id: Str) bool {
    return relative(id) != null or std.mem.startsWith(u8, id, abs);
}
pub fn isLabel(id: Str) bool {
    return std.mem.startsWith(u8, id, label);
}
pub fn text(id: Str) Str {
    return if (managed(id) or isLabel(id)) id[rel.len..] else id;
}
pub fn display(a: A, root: Str, id: Str, short: bool) ![]u8 {
    if (relative(id)) |sub| {
        try validate(sub);
        if (!short and root.len != 0) return std.fs.path.join(a, &.{ root, sub });
    }
    return a.dupe(u8, text(id));
}

// Resolve symlinks before opening a portable reference for playback or tags.
pub fn readable(io: std.Io, root: Str, path: Str) bool {
    var buf: [std.fs.max_path_bytes]u8 = undefined;
    const n = std.Io.Dir.cwd().realPathFile(io, path, &buf) catch return false;
    return under(root, buf[0..n]);
}

pub fn numeric(id: Str) u32 {
    if (managed(id)) return candidate(id, 0);
    const name = text(id);
    return c.olaf_db_identifier_id(name.ptr, name.len);
}
fn candidate(id: Str, seed: u64) u32 {
    if (seed == 0 and std.mem.startsWith(u8, id, abs)) return numeric(text(id));
    return @max(1, @as(u32, @truncate(std.hash.Wyhash.hash(seed, id))));
}

// Probe the same bounded set even after a deletion creates a hole. Check
// ownership again inside the writer transaction to handle parallel stores.
pub const Lookup = struct {
    db: ?*c.Olaf_DB = null,
    sven: ?*c.Olaf_Sven_Index = null,
    pub fn get(self: Lookup, key: u32, m: *c.Olaf_Resource_Metadata) bool {
        if (self.sven) |s| return c.olaf_sven_index_find_meta_data(s, key, m);
        var k = key;
        if (!c.olaf_db_has_meta_data(self.db.?, &k)) return false;
        c.olaf_db_find_meta_data(self.db.?, &k, m);
        return true;
    }
    pub fn resolve(self: Lookup, id: Str, writing: bool) !?u32 {
        var free: ?u32 = null;
        const auto = managed(id);
        const count: usize = if (auto) 6 else 1;
        for (0..count) |i| {
            const key = if (auto) candidate(id, i) else numeric(id);
            var m: c.Olaf_Resource_Metadata = undefined;
            if (!self.get(key, &m)) {
                if (free == null) free = key;
                continue;
            }
            const stored = std.mem.sliceTo(&m.path, 0);
            if (std.mem.startsWith(u8, id, abs) and std.mem.eql(u8, stored, text(id))) return key;
            if (std.mem.eql(u8, stored, id) or (!auto and !managed(stored) and std.mem.eql(u8, text(stored), text(id)))) return key;
        }
        if (!writing) return null;
        return free orelse error.RecordingIdCollision;
    }
};

test "portable identities respect component boundaries" {
    const a = std.testing.allocator;
    const id = try identity(a, "/music", "/music/A B/é.mp3");
    defer a.free(id);
    try std.testing.expectEqualStrings("A B/é.mp3", relative(id).?);
    try std.testing.expect(!under("/music", "/music-other/x"));
    try std.testing.expectError(error.InvalidLibraryPath, validate("../other"));
    try std.testing.expectError(error.InvalidLibraryPath, validate("/absolute"));
}

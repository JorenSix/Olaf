const std = @import("std");
const sources = @import("sources.zig");
const base = "targets/cli/vendored/ffmpeg/";

pub fn link(b: *std.Build, exe: *std.Build.Step.Compile, target: std.Build.ResolvedTarget) void {
    const os = target.result.os.tag;
    const neon = target.result.cpu.arch == .aarch64 and os == .macos;
    const files = b.addWriteFiles();
    const prefix = b.fmt(
        \\#define OLAF_WINDOWS {d}
        \\#define OLAF_DARWIN {d}
        \\#define OLAF_NEON {d}
        \\#define OS_NAME {s}
        \\#define EXTERN_PREFIX "{s}"
        \\#define EXTERN_ASM {s}
        \\
    , .{ @intFromBool(os == .windows), @intFromBool(os == .macos), @intFromBool(neon), @tagName(os), if (os == .macos) "_" else "", if (os == .macos) "_" else "" });
    _ = files.add("config.h", b.fmt("{s}{s}", .{ prefix, @embedFile("profile/config.h") }));
    inline for (.{ "config_components.h", "libavutil/avconfig.h", "libavutil/ffversion.h", "libavcodec/bsf_list.c", "libavcodec/codec_list.c", "libavcodec/parser_list.c", "libavformat/demuxer_list.c", "libavformat/muxer_list.c", "libavformat/protocol_list.c" }) |name|
        _ = files.add(name, @embedFile("profile/" ++ name));
    const inc = files.getDirectory();
    exe.root_module.addIncludePath(inc);
    exe.root_module.addIncludePath(b.path(base ++ "upstream"));
    const flags = &.{ "-std=c17", "-DHAVE_AV_CONFIG_H", "-D_ISOC11_SOURCE", "-w", "-O3", "-fPIC", "-DPIC", "-D_GNU_SOURCE", "-D_FILE_OFFSET_BITS=64", "-fno-math-errno", "-fno-signed-zeros", "-Wno-deprecated-declarations" };
    inline for (.{ "avformat", "avcodec", "swresample", "avutil" }) |name| {
        const mod = b.createModule(.{ .target = target, .optimize = .fast, .link_libc = true });
        mod.addIncludePath(inc);
        mod.addIncludePath(b.path(base ++ "upstream/compat/stdbit"));
        mod.addIncludePath(b.path(base ++ "upstream"));
        mod.addCSourceFiles(.{ .root = b.path(base ++ "upstream"), .files = &@field(sources, name), .flags = flags });
        if (neon) mod.addCSourceFiles(.{ .root = b.path(base ++ "upstream"), .files = &@field(sources, name ++ "_arm"), .flags = flags });
        const lib = b.addLibrary(.{ .name = name, .root_module = mod, .linkage = .static });
        exe.root_module.linkLibrary(lib);
    }
}

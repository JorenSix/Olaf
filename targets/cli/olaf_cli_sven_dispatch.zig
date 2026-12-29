//! Baseline x86-64 CLI only. The build privately renames both sets of C
//! kernels. These four entry points keep the ABI used by the rest of Sven.
const std = @import("std");
const builtin = @import("builtin");
const c = @import("olaf_c");

var avx2 = false;

/// Called once by main before starting any workers. Zig checks CPUID and
/// OS support for saving the YMM registers (OSXSAVE and XGETBV).
pub fn init(io: std.Io) void {
    const host = std.zig.system.resolveTargetQuery(io, .{
        .os_tag = builtin.os.tag,
        .abi = builtin.abi,
        .cpu_model = .native,
    }) catch return;
    avx2 = std.Target.x86.featureSetHas(host.cpu.features, .avx2);
}

pub fn name() []const u8 {
    return if (avx2) "AVX2" else "portable";
}

inline fn kernel(comptime symbol: []const u8) *const @TypeOf(@field(c, symbol)) {
    const F = *const @TypeOf(@field(c, symbol));
    return if (avx2) @extern(F, .{ .name = symbol ++ "_avx2" }) else @extern(F, .{ .name = symbol ++ "_portable" });
}

export fn olaf_sven_mix(weights: [*c]const f32, bias: [*c]const f32, input: [*c]const f32, out: [*c]f32, inputs: c_int, outputs: c_int, size: c_int) void {
    kernel("olaf_sven_mix")(weights, bias, input, out, inputs, outputs, size);
}

export fn olaf_sven_compare_code(query: [*c]const c.Olaf_Sven_Query, code: [*c]const c.Olaf_Sven_Code) f32 {
    return kernel("olaf_sven_compare_code")(query, code);
}

export fn olaf_sven_compare_centers(query: [*c]const c.Olaf_Sven_Query, centers: [*c]const i8, count: usize, sums: [*c]i32) void {
    kernel("olaf_sven_compare_centers")(query, centers, count, sums);
}

export fn olaf_sven_compare_sketches(query: [*c]const c.Olaf_Sven_Query, sketches: [*c]const u8, stride: usize, count: usize, sums: [*c]i32) void {
    kernel("olaf_sven_compare_sketches")(query, sketches, stride, count, sums);
}

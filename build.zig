const std = @import("std");
const version: []const u8 = @import("build.zig.zon").version;

pub fn build(b: *std.Build) void {
    const gabor = b.option(bool, "gabor", "Include desktop Gabor support") orelse true;
    const cflags = [_][]const u8{ "-Wall", "-Wextra", "-Werror=return-type", "-std=gnu11", "-O2", "-fPIC", if (gabor) "-DOLAF_GABOR" else "-UOLAF_GABOR" };

    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const check = b.addExecutable(.{ .name = "pcm", .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }) });
    check.root_module.addCSourceFiles(.{ .files = &.{ "targets/cli/vendored/ffmpeg/pcm.c", "targets/cli/audio/decoder.c" } });
    @import("targets/cli/vendored/ffmpeg/build.zig").link(b, check, target);
    b.step("check-ffmpeg", "Build the native decoder probe").dependOn(&b.addInstallArtifact(check, .{}).step);

    const build_core = b.option(bool, "core", "Build the Olaf core and not the CLI interface  (default: false)") orelse false;

    // The browser module (targets/wasm/js/olaf.wasm), used by the demos in targets/wasm/.
    const web = webModule(b);
    const update_web = b.addUpdateSourceFiles();
    update_web.addCopyFileToSource(web.getEmittedBin(), "targets/wasm/js/olaf.wasm");
    b.step("web", "Build the browser WebAssembly module into targets/wasm/js/olaf.wasm").dependOn(&update_web.step);

    const inspector = inspectorModule(b);
    const install_inspector = b.addInstallFileWithDir(inspector.getEmittedBin(), .prefix, "inspector/olaf-inspector.wasm");
    const install_inspector_assets = b.addInstallDirectory(.{
        .source_dir = b.path("targets/wasm/inspector"),
        .install_dir = .prefix,
        .install_subdir = "inspector",
    });
    const web_inspector = b.step("web-inspector", "Build the offline fingerprint inspector into zig-out/inspector");
    web_inspector.dependOn(&install_inspector.step);
    web_inspector.dependOn(&install_inspector_assets.step);

    const run_inspector_test = b.addSystemCommand(&.{"node"});
    run_inspector_test.addFileArg(b.path("support/test/olaf_inspector_wasm_test.mjs"));
    run_inspector_test.addFileArg(inspector.getEmittedBin());
    b.step("test-web-inspector", "Test the inspector WASM with generated audio").dependOn(&run_inspector_test.step);

    if (target.result.cpu.arch == .wasm32) {
        b.installArtifact(web);
    } else {

        // if only build core c library olaf_core for linking from other languages
        if (build_core) {
            const exe = b.addExecutable(.{
                .name = "olaf_core",
                .root_module = b.createModule(.{
                    .target = target,
                    .optimize = optimize,
                }),
            });

            addCoreSources(exe, b, &cflags, true, true);
            exe.root_module.link_libc = true;
            b.installArtifact(exe);

            // run step
            const run_step = b.addRunArtifact(exe);
            run_step.setCwd(b.path(".")); // Set working directory to project root
            b.step("run", "Run Olaf core").dependOn(&run_step.step);

            run_step.addPassthruArgs();
        } else {
            const exe = cliExecutable(b, target, optimize, &cflags, .in_program);
            b.installArtifact(exe);

            // run step
            const run_step = b.addRunArtifact(exe);
            run_step.setCwd(b.path(".")); // Set working directory to project root
            b.step("run", "Run Olaf CLI").dependOn(&run_step.step);

            run_step.addPassthruArgs();
        }
    }

    const ape = addApeSteps(b, &cflags);

    // Focused C regressions also run without audio tools or a dataset.
    const safety_step = b.step("test-db-safety", "Test fingerprint buffering and LMDB ownership");
    const writer_test = b.addExecutable(.{
        .name = "olaf_writer_safety",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    addSrcIncludes(writer_test.root_module, b);
    writer_test.root_module.addCSourceFiles(.{
        .files = &.{ "support/test/olaf_fp_db_writer_tests.c", "src/olaf_fp_db_writer.c" },
        .flags = &.{ "-std=gnu11", "-UNDEBUG" },
    });
    const run_writer = b.addRunArtifact(writer_test);
    safety_step.dependOn(&run_writer.step);

    const db_helper = b.addExecutable(.{
        .name = "olaf_db_concurrency",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    addSrcIncludes(db_helper.root_module, b);
    db_helper.root_module.addCSourceFiles(.{
        .files = &.{ "support/test/olaf_db_concurrency_tests.c", "src/olaf_db.c", "src/vendored/lmdb/mdb.c", "src/vendored/lmdb/midl.c" },
        .flags = &.{ "-std=gnu11", "-DOLAF_DB_TESTING", "-UNDEBUG" },
    });
    if (target.result.os.tag != .windows) db_helper.root_module.linkSystemLibrary("pthread", .{});
    const db_tests = b.addTest(.{
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .root_source_file = b.path("support/test/olaf_db_safety_tests.zig"),
        }),
    });
    const db_options = b.addOptions();
    db_options.addOptionPath("helper", db_helper.getEmittedBin());
    db_tests.root_module.addOptions("db_test_options", db_options);
    const run_db = b.addRunArtifact(db_tests);
    safety_step.dependOn(&run_db.step);

    const config_step = b.step("test-config-safety", "Test configuration bounds and constructor allocation failures");
    const config_test = b.addExecutable(.{
        .name = "olaf_config_safety",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    addSrcIncludes(config_test.root_module, b);
    config_test.root_module.addCSourceFile(.{ .file = b.path("support/test/olaf_config_tests.c"), .flags = &.{ "-std=gnu11", "-DNDEBUG" } });
    const config_flags = &.{ "-std=gnu11", "-DNDEBUG", "-include", "support/test/olaf_config_alloc.h" };
    addCoreSources(config_test, b, config_flags, false, false);
    config_test.root_module.addCSourceFile(.{ .file = b.path("src/olaf_fft.c"), .flags = config_flags });
    b.step("check-config-safety", "Compile configuration regressions for the selected target").dependOn(&config_test.step);
    const run_config = b.addRunArtifact(config_test);
    run_config.addFileArg(b.path("support/test/golden/output_snapshot.txt"));
    config_step.dependOn(&run_config.step);

    // Test step
    const test_step = b.step("test", "Run Olaf tests");
    const matcher = b.addExecutable(.{
        .name = "olaf_matcher_tests",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    addSrcIncludes(matcher.root_module, b);
    matcher.root_module.addCSourceFiles(.{
        .files = &.{ "support/test/olaf_matcher_tests.c", "src/olaf_fp_matcher.c", "src/vendored/c-algorithms/hash-table.c" },
        .flags = &.{ "-std=gnu11", "-UNDEBUG" },
    });
    const run_matcher = b.addRunArtifact(matcher);
    b.step("test-matcher", "Test FFT temporal coverage and crowded ranges").dependOn(&run_matcher.step);
    test_step.dependOn(&run_matcher.step);

    if (gabor) {
        const spectral = b.addExecutable(.{ .name = "spectral_tests", .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }) });
        addGabor(spectral, b, &cflags);
        spectral.root_module.addCSourceFiles(.{ .files = &.{ "support/test/olaf_spectral_tests.c", "src/olaf_spectral_frontend.c", "src/vendored/pffft/pffft.c" }, .flags = &(cflags ++ .{"-UNDEBUG"}) });
        const run_spectral = b.addRunArtifact(spectral);
        b.step("test-spectral", "Test FFT and gbr streaming").dependOn(&run_spectral.step);
        test_step.dependOn(&run_spectral.step);
    }
    test_step.dependOn(safety_step);
    test_step.dependOn(config_step);

    if (!build_core) {
        const test_files = [_][]const u8{
            "support/test/olaf_unit_tests.zig",
            "support/test/olaf_functional_tests.zig",
            // Core binding + session tests (config drift cross-check, store
            // equivalence) live in the cli module because support/test/ files cannot
            // import across the module root.
            "targets/cli/olaf_cli_session.zig",
            "targets/cli/olaf_cli_threading.zig",
            "targets/cli/olaf_cli_rest_client.zig",
            "targets/cli/olaf_cli_rest_backend.zig",
            "targets/cli/olaf_cli_has.zig",
            "targets/cli/olaf_cli_sven_model.zig",
            "targets/cli/olaf_cli_help.zig",
            "targets/cli/ui/olaf_ui.zig",
        };

        // The functional tests run the browser module in node.
        const test_options = b.addOptions();
        test_options.addOption(bool, "gabor", gabor);
        test_options.addOption([]const u8, "version", version);
        test_options.addOptionPathUntracked("cli", .{ .relative = .{ .base = .install_bin, .sub_path = "olaf" } });
        test_options.addOptionPathUntracked("ape", .{ .relative = .{ .base = .install_bin, .sub_path = "olaf.com" } });
        test_options.addOptionPath("launcher", b.path("targets/ape/run.sh"));
        test_options.addOptionPath("wasm", web.getEmittedBin());

        // REST server, envelope and load balancer (std only, no C core).
        const rest_tests = b.addTest(.{ .root_module = restModule(b, target, optimize) });
        test_step.dependOn(&b.addRunArtifact(rest_tests).step);

        const test_c = bindings(b, target, optimize, true);
        for (test_files) |test_file| {
            const tests = b.addTest(.{
                .root_module = b.createModule(.{
                    .target = target,
                    .optimize = optimize,
                    .root_source_file = b.path(test_file),
                }),
            });

            tests.root_module.addImport("olaf_c", test_c);
            tests.root_module.addIncludePath(b.path("targets/cli"));
            addSrcIncludes(tests.root_module, b);
            tests.root_module.addIncludePath(b.path("support/test"));
            tests.root_module.addImport("olaf_rest", restModule(b, target, optimize));
            tests.root_module.addOptions("functional_options", test_options);
            tests.root_module.addCSourceFile(.{ .file = b.path("support/test/olaf_config_parity.c"), .flags = &cflags });
            @import("targets/cli/vendored/ffmpeg/build.zig").link(b, tests, target);
            tests.root_module.addCSourceFile(.{ .file = b.path("targets/cli/audio/decoder.c"), .flags = &.{"-O3"} });
            addCoreSources(tests, b, &cflags, true, false);
            addSven(tests, b, &cflags, .in_program);
            tests.root_module.link_libc = true;

            const run_tests = b.addRunArtifact(tests);
            run_tests.setCwd(b.path("."));
            // Functional tests shell out to the installed `olaf` binary.
            // Build+install it first and tell the test where to find it.
            run_tests.step.dependOn(b.getInstallStep());
            test_step.dependOn(&run_tests.step);

            if (std.mem.eql(u8, test_file, "support/test/olaf_functional_tests.zig")) {
                const portable = b.addRunArtifact(tests);
                portable.step.dependOn(ape);
                portable.setEnvironmentVariable("OLAF_TEST_APE", "1");
                if (b.option([]const u8, "ape-loader", "Absolute path to the native APE loader for test-ape")) |loader| {
                    portable.setEnvironmentVariable("OLAF_TEST_APE_LOADER", loader);
                }
                b.step("test-ape", "Run functional tests through the APE launcher").dependOn(&portable.step);
            }
        }
    }
}

/// The "olaf_rest" module: the HTTP front end and load balancer in targets/cli/rest/.
fn restModule(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode) *std.Build.Module {
    return b.createModule(.{
        .target = target,
        .optimize = optimize,
        .root_source_file = b.path("targets/cli/rest/olaf_rest.zig"),
        // listenExclusive uses the libc socket calls (POSIX).
        .link_libc = true,
    });
}

/// The browser module: a WASI reactor with the in-memory database. It exports
/// olaf_fingerprint_match, malloc and free; the match callback is imported
/// from JavaScript (see targets/wasm/js/olaf_processor.js).
fn webModule(b: *std.Build) *std.Build.Step.Compile {
    const web = b.addExecutable(.{
        .name = "olaf",
        .root_module = b.createModule(.{
            .target = b.resolveTargetQuery(.{ .cpu_arch = .wasm32, .os_tag = .wasi }),
            .optimize = .small,
            .link_libc = true,
            .strip = true,
        }),
    });
    web.entry = .disabled;
    web.wasi_exec_model = .reactor;
    web.root_module.export_symbol_names = &.{ "malloc", "free" };
    addSrcIncludes(web.root_module, b);
    web.root_module.addCSourceFiles(.{
        .files = &.{
            "src/olaf_wasm.c",
            "src/vendored/pffft/pffft.c",
            "src/vendored/c-algorithms/hash-table.c",
            "src/olaf_max_filter_perceptual_van_herk.c",
            "src/olaf_features.c",
            "src/olaf_ep_extractor.c",
            "src/olaf_fp_extractor.c",
            "src/olaf_db_mem.c",
            "src/olaf_db_id.c",
            "src/olaf_fp_db_writer_mem.c",
            "src/olaf_fp_matcher.c",
            "src/olaf_config.c",
        },
        .flags = &.{ "-Wall", "-Wextra", "-Werror=return-type", "-std=gnu11" },
    });
    return web;
}

/// Offline file inspection uses the desktop algorithms with a temporary
/// reference table. Keep the existing embedded/browser matcher independent.
fn inspectorModule(b: *std.Build) *std.Build.Step.Compile {
    const inspector = b.addExecutable(.{
        .name = "olaf-inspector",
        .root_module = b.createModule(.{
            .target = b.resolveTargetQuery(.{ .cpu_arch = .wasm32, .os_tag = .wasi }),
            .optimize = .small,
            .link_libc = true,
            .strip = true,
        }),
    });
    inspector.entry = .disabled;
    inspector.wasi_exec_model = .reactor;
    inspector.root_module.export_symbol_names = &.{ "malloc", "free" };
    const flags = &.{ "-Wall", "-Wextra", "-Werror=return-type", "-std=gnu11", "-DOLAF_GABOR", "-DOLAF_INSPECTOR" };
    addGabor(inspector, b, flags);
    inspector.root_module.addCSourceFiles(.{
        .files = &.{
            "src/olaf_wasm_inspector.c",
            "src/olaf_spectral_frontend.c",
            "src/olaf_geometry.c",
            "src/vendored/pffft/pffft.c",
            "src/vendored/c-algorithms/hash-table.c",
            "src/olaf_max_filter_perceptual_van_herk.c",
            "src/olaf_features.c",
            "src/olaf_ep_extractor.c",
            "src/olaf_fp_extractor.c",
            "src/olaf_fp_matcher.c",
            "src/olaf_config.c",
        },
        .flags = flags,
    });
    return inspector;
}

/// Olaf's own headers plus the vendored ones they include by name
/// (`pffft.h`, `hash-table.h`, `queue.h`, `lmdb.h`). See src/vendored/README.md.
const src_include_dirs = [_][]const u8{
    "src",
    "src/vendored/lmdb",
    "src/vendored/pffft",
    "src/vendored/c-algorithms",
};

fn addSrcIncludes(module: *std.Build.Module, b: *std.Build) void {
    for (src_include_dirs) |dir| module.addIncludePath(b.path(dir));
}

const gabor_sources = [_][]const u8{
    "src/vendored/gbr/src/gbr_analyze.c",
    "src/vendored/gbr/src/gbr_analyzer.c",
    "src/vendored/gbr/src/gbr_fft.c",
    "src/vendored/gbr/src/gbr_grid.c",
    "src/vendored/gbr/src/gbr_kernel.c",
    "src/vendored/gbr/src/gbr_math.c",
    "src/vendored/gbr/src/gbr_olaf_fft.c",
    "src/vendored/gbr/src/gbr_resample.c",
    "src/vendored/gbr/src/gbr_scale.c",
    "src/vendored/gbr/src/gbr_vector.c",

    "src/olaf_log_peaks.c",
};

fn withGabor(flags: []const []const u8) bool {
    return std.mem.eql(u8, flags[flags.len - 1], "-DOLAF_GABOR");
}

fn addGabor(exe: *std.Build.Step.Compile, b: *std.Build, flags: []const []const u8) void {
    addSrcIncludes(exe.root_module, b);
    exe.root_module.addIncludePath(b.path("src/vendored/gbr/src"));
    exe.root_module.addCSourceFiles(.{ .files = &gabor_sources, .flags = flags });
}

// Common sources used by all builds
const common_sources = [_][]const u8{
    "src/vendored/c-algorithms/hash-table.c",
    "src/vendored/pffft/pffft.c",
    "src/olaf_max_filter_perceptual_van_herk.c",
    "src/olaf_config.c",
    "src/olaf_db_id.c",
    "src/olaf_features.c",
    "src/olaf_ep_extractor.c",
    "src/olaf_fp_db_writer_cache.c",
    "src/olaf_fp_file_writer.c",
    "src/olaf_fp_extractor.c",
    "src/olaf_fp_matcher.c",
    "src/olaf_reader_stream.c",
    "src/olaf_runner.c",
    "src/olaf_stream_processor.c",
};

// LMDB sources (only for native builds)
const lmdb_sources = [_][]const u8{
    "src/vendored/lmdb/mdb.c",
    "src/vendored/lmdb/midl.c",
};

const desktop_sources = common_sources ++ lmdb_sources ++ .{ "src/olaf_gabor.c", "src/olaf_diagnostics.c", "src/olaf_spectral_frontend.c", "src/olaf_db.c", "src/olaf_fp_db_writer.c" };
const memory_sources = common_sources ++ .{ "src/olaf_db_mem.c", "src/olaf_fp_db_writer_mem.c" };

const sven_model_path = "targets/cli/olaf_sven.model";

const sven_sources = [_][]const u8{
    "src/olaf_sven.c",
    "src/olaf_sven_code.c",
    "src/olaf_sven_index.c",
    "src/olaf_sven_network.c",
    "src/olaf_sven_search.c",
    "src/olaf_sven_spectrum.c",
};

/// Where a program finds the trained network of the sven preset.
const SvenModel = enum { in_program, in_ape };

/// Select Sven kernels from the target CPU so baseline binaries stay portable.
fn addSven(exe: *std.Build.Step.Compile, b: *std.Build, cflags: []const []const u8, model: SvenModel) void {
    const target = exe.root_module.resolved_target.?.result;
    const apple = target.os.tag == .macos and target.cpu.arch == .aarch64;
    const avx2 = target.cpu.arch == .x86_64 and std.Target.x86.featureSetHas(target.cpu.features, .avx2);
    exe.root_module.addCSourceFiles(.{ .files = &sven_sources, .flags = cflags });
    const dispatch = exe.kind == .exe and target.cpu.arch == .x86_64 and !avx2;
    const portable = &.{ "src/olaf_sven_compare.c", "src/olaf_sven_mix.c" };
    const optimized = &.{ "src/olaf_sven_compare_avx2.c", "src/olaf_sven_mix_avx2.c" };
    if (dispatch) {
        // A separate target keeps AVX2 instructions out of the baseline binary's
        // startup and portable paths, including when cross-compiling with Zig.
        var query = exe.root_module.resolved_target.?.query;
        query.cpu_features_add.addFeature(@backingInt(std.Target.x86.Feature.avx2));
        query.cpu_features_sub.removeFeature(@backingInt(std.Target.x86.Feature.avx2));
        const lib = b.addLibrary(.{ .name = "sven_avx2", .root_module = b.createModule(.{
            .target = b.resolveTargetQuery(query),
            .optimize = exe.root_module.optimize.?,
            .link_libc = true,
        }) });
        inline for (.{ "portable", "avx2" }, .{ exe.root_module, lib.root_module }, .{ portable, optimized }) |suffix, module, files| {
            const names = .{ "mix", "compare_code", "compare_centers", "compare_sketches" };
            const flags = b.allocator.alloc([]const u8, cflags.len + names.len) catch @panic("OOM");
            @memcpy(flags[0..cflags.len], cflags);
            inline for (names, 0..) |name, j| {
                flags[cflags.len + j] = "-Dolaf_sven_" ++ name ++ "=olaf_sven_" ++ name ++ "_" ++ suffix;
            }
            module.addCSourceFiles(.{ .files = files, .flags = flags });
        }
        exe.root_module.linkLibrary(lib);
    } else {
        exe.root_module.addCSourceFiles(.{
            .files = if (apple) &.{ "src/olaf_sven_compare_neon.c", "src/olaf_sven_mix_neon.c" } else if (avx2) optimized else portable,
            .flags = cflags,
        });
    }
    exe.root_module.addAnonymousImport("sven_model", .{ .root_source_file = b.path(sven_model_path) });
    const options = b.addOptions();
    options.addOption(bool, "shared", model == .in_ape);
    options.addOption(bool, "dispatch", dispatch);
    options.addOption([]const u8, "kernels", if (apple) "NEON" else if (avx2) "AVX2" else "portable");
    exe.root_module.addOptions("sven_options", options);
}

/// Add core Olaf C source files to an executable
fn addCoreSources(
    exe: *std.Build.Step.Compile,
    b: *std.Build,
    cflags: []const []const u8,
    include_lmdb: bool,
    include_olaf_main: bool,
) void {
    exe.root_module.addCSourceFiles(.{
        .files = if (include_lmdb) &desktop_sources else &memory_sources,
        .flags = cflags,
    });

    if (include_lmdb and withGabor(cflags)) {
        addGabor(exe, b, cflags);
        exe.root_module.addCSourceFile(.{ .file = b.path("src/olaf_geometry.c"), .flags = cflags });
    }
    // Optionally add main executable source
    if (include_olaf_main) {
        exe.root_module.addCSourceFile(.{ .file = b.path("./src/olaf.c"), .flags = cflags });
    }
}

fn bindings(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, testing: bool) *std.Build.Module {
    const translator = @import("translate_c").Translator.init(b.dependency("translate_c", .{}), .{
        .c_source_file = b.path("targets/cli/olaf_bindings.h"),
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    for (src_include_dirs) |dir| translator.addIncludePath(b.path(dir));
    if (testing) {
        translator.addIncludePath(b.path("support/test"));
        translator.defineCMacro("OLAF_TEST_BINDINGS", "1");
    }
    return translator.mod;
}

fn cliExecutable(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, cflags: []const []const u8, model: SvenModel) *std.Build.Step.Compile {
    const exe = b.addExecutable(.{
        .name = "olaf",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .root_source_file = b.path("./targets/cli/olaf_cli.zig"),
        }),
    });
    const cli_options = b.addOptions();
    cli_options.addOption([]const u8, "version", version);
    exe.root_module.addOptions("cli_options", cli_options);
    exe.root_module.addIncludePath(b.path("targets/cli"));
    addSrcIncludes(exe.root_module, b);
    exe.root_module.addImport("olaf_c", bindings(b, target, optimize, false));
    const zigzag = b.dependency("zigzag", .{ .target = target, .optimize = optimize });
    exe.root_module.addImport("zigzag", zigzag.module("zigzag"));
    // The REST API (targets/cli/rest/) only depends on std; the CLI links it in.
    exe.root_module.addImport("olaf_rest", restModule(b, target, optimize));
    // Expose union semun for LMDB on BSDs that omit it by default.
    switch (target.result.os.tag) {
        .freebsd => exe.root_module.addCMacro("_WANT_SEMUN", "1"),
        .netbsd => exe.root_module.addCMacro("_SEM_SEMUN_UNDEFINED", "1"),
        else => {},
    }
    @import("targets/cli/vendored/ffmpeg/build.zig").link(b, exe, target);
    exe.root_module.addCSourceFile(.{ .file = b.path("targets/cli/audio/decoder.c"), .flags = &.{"-O3"} });
    addCoreSources(exe, b, cflags, true, false); // true = include LMDB sources
    addSven(exe, b, cflags, model);
    exe.root_module.link_libc = true;
    return exe;
}

fn addApeSteps(b: *std.Build, cflags: []const []const u8) *std.Build.Step {
    const core = b.addSystemCommand(&.{"bash"});
    core.addFileArg(b.path("targets/ape/core.sh"));
    const sdk = core.addOutputDirectoryArg("cosmo");
    if (withGabor(cflags)) {
        core.addFileArg(b.path("src/olaf_geometry.c"));
        for (gabor_sources) |src| core.addFileArg(b.path(src));
    }
    for (desktop_sources) |src| core.addFileArg(b.path(src));
    core.addFileArg(b.path("src/olaf_fft.c"));
    // The external compiler and copied headers are outside Zig's dependency graph.
    core.has_side_effects = true;
    const install = b.addInstallDirectory(.{ .source_dir = sdk, .install_dir = .prefix, .install_subdir = "cosmo" });
    b.step("ape-core", "Build the Cosmopolitan static library and raw CLI").dependOn(&install.step);

    const pack = b.addSystemCommand(&.{"python3"});
    pack.addFileArg(b.path("targets/ape/package.py"));
    pack.addFileArg(.zig_exe);
    pack.addFileArg(b.path("targets/ape/launcher.c"));
    pack.addFileArg(b.path("targets/ape/digest.zig"));
    const output = pack.addOutputFileArg("olaf.com");
    // The programs in olaf.com share one copy of the network.
    pack.addFileArg(b.path(sven_model_path));
    for ([_]std.Target.Os.Tag{ .linux, .macos, .windows, .freebsd, .openbsd, .netbsd }) |os| {
        for ([_]std.Target.Cpu.Arch{ .x86_64, .aarch64 }) |arch| {
            // cosmocc 4.0.2 libc/dce.h limits the AArch64 support vector.
            if (arch == .aarch64 and os != .linux and os != .macos and os != .freebsd) continue;
            const target = b.resolveTargetQuery(.{
                .cpu_arch = arch,
                .os_tag = os,
                .abi = switch (os) {
                    .linux => .musl,
                    .windows => .gnu,
                    else => null,
                },
            });
            const exe = cliExecutable(b, target, .small, cflags, .in_ape);
            pack.addArg(b.fmt("{s}-{s}", .{ @tagName(os), @tagName(arch) }));
            pack.addFileArg(exe.getEmittedBin());
        }
    }
    const ape = b.step("ape", "Package the full CLI with Cosmopolitan");
    ape.dependOn(&b.addInstallBinFile(output, "olaf.com").step);
    // For programs that start Olaf without a shell, which olaf.com needs on OpenBSD.
    const openbsd = cliExecutable(b, b.resolveTargetQuery(.{ .cpu_arch = .x86_64, .os_tag = .openbsd }), .small, cflags, .in_program);
    ape.dependOn(&b.addInstallBinFile(openbsd.getEmittedBin(), "olaf-openbsd-x86_64").step);
    return ape;
}

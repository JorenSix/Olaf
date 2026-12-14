const std = @import("std");
const testing = std.testing;
const Io = std.Io;

// C imports for Olaf core
const c = @import("olaf_c");

// ============================================================================
// Unit Tests - Testing C Core Components
// ============================================================================

test "olaf_config: default config creation and destruction" {
    const config = c.olaf_config_default();
    try testing.expect(config != null);
    try testing.expectEqual(@as(c_int, 16000), config.*.audioSampleRate);
    try testing.expectEqual(@as(c_int, 1024), config.*.audioBlockSize);
    c.olaf_config_destroy(config);
}

test "olaf_config: test config creation" {
    const config = c.olaf_config_test();
    try testing.expect(config != null);
    c.olaf_config_destroy(config);
}

test "olaf_config: mem config creation" {
    const config = c.olaf_config_mem();
    try testing.expect(config != null);
    c.olaf_config_destroy(config);
}

test "olaf_config: esp32 config creation" {
    const config = c.olaf_config_esp_32();
    try testing.expect(config != null);
    c.olaf_config_destroy(config);
}

test "olaf_reader: read raw audio file" {
    const audio_file_name = "support/test/16k_samples.raw";
    const io = testing.io;

    // Check if test file exists
    Io.Dir.cwd().access(io, audio_file_name, .{}) catch |err| {
        std.debug.print("\nSkipping test: {s} not found ({})\n", .{ audio_file_name, err });
        return error.SkipZigTest;
    };

    const config = c.olaf_config_test();
    defer c.olaf_config_destroy(config);

    const reader = c.olaf_reader_new(config, audio_file_name);
    try testing.expect(reader != null);
    defer c.olaf_reader_destroy(reader);

    const audio_data = try testing.allocator.alloc(f32, @intCast(config.*.audioBlockSize));
    defer testing.allocator.free(audio_data);

    const samples_expected: usize = @intCast(config.*.audioStepSize);
    var tot_samples_read: usize = 0;

    // Read the first block
    var samples_read = c.olaf_reader_read(reader, audio_data.ptr);
    tot_samples_read += samples_read;

    while (samples_read == samples_expected) {
        samples_read = c.olaf_reader_read(reader, audio_data.ptr);
        tot_samples_read += samples_read;
    }

    try testing.expectEqual(@as(usize, 16000), tot_samples_read);
}

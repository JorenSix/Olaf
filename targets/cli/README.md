# Zig CLI

Run `git submodule update --init --depth 1` before the first `zig build`.
The [native audio profile](vendored/ffmpeg/README.md) supplies decoding,
metadata and clip encoding. See the [CLI guide](../../docs/source/cli.md)
for stdin and overlapping queries.


Run `zig build` from the repository root, then `zig-out/bin/olaf help`. The [example configuration](olaf_config.example.json) and [schema](olaf_config.schema.json) describe runtime settings.

[Full guide](../../docs/source/cli.md)

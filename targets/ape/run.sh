#!/bin/bash
# Non-shell callers such as Zig's process.spawn cannot fall back on ENOEXEC.
# The Apple Silicon bootstrap invokes clang, which cannot link with an
# empty TMPDIR. Hand the unmodified environment to the official loader.
if [[ -n "${OLAF_TEST_APE_LOADER:-}" ]]; then
    exec "$OLAF_TEST_APE_LOADER" "$OLAF_APE_BIN" "$@"
fi
exec "$OLAF_APE_BIN" "$@"

#!/bin/bash
# Non-shell callers such as Zig's process.spawn cannot fall back on ENOEXEC.
exec "$OLAF_APE_BIN" "$@"

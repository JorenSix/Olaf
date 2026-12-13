#!/usr/bin/env bash
# Build the raw-audio CLI and paired archives expected by cosmocc.
set -euo pipefail

output=$1
shift
mkdir -p "$output/lib" "$output/include"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Cosmopolitan 4.0.2 has shared POSIX mutexes but no robust mutex API.
flags=(-std=gnu11 -O2 -DMDB_USE_ROBUST=0)
if [[ "$*" == *"gbr_grid.c"* ]]; then
    flags+=(-Isrc -Ivendor/gbr/src -DOLAF_GABOR)
fi
objects=()
for source in "$@"; do
    obj="${source##*/}"
    obj="$work/${obj%.c}.o"
    cosmocc "${flags[@]}" -c "$source" -o "$obj"
    objects+=("$obj")
done
cosmoar rcs "$work/libolaf.a" "${objects[@]}"
cosmocc "${flags[@]}" src/olaf.c "$work/libolaf.a" -o "$work/olaf-core.com"

mkdir -p "$output/lib/.aarch64"
cp "$work/libolaf.a" "$output/lib/"
cp "$work/.aarch64/libolaf.a" "$output/lib/.aarch64/"
cp "$work/olaf-core.com" "$output/"
cp src/*.h "$output/include/"

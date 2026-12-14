#!/usr/bin/env bash
# Usage: bash targets/ape/smoke.sh PREFIX AUDIO.raw [loader and arguments...]
# Supply 25s of non-silent mono f32le at 16 kHz.
set -euo pipefail
prefix=$1
audio=$2
shift 2
launch() { "$@"; }
if [[ $# -eq 0 ]]; then set -- launch; fi
loader=("$@")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export HOME="$work/test home"
mkdir -p "$HOME/.olaf/db"
cp "$prefix/bin/olaf.com" "$work/olaf cli.com"
cli() { "${loader[@]}" "$work/olaf cli.com" "$@"; }
core() { "${loader[@]}" "$prefix/cosmo/olaf-core.com" "$@"; }

echo '{"fragment_duration_in_seconds":47}' > "$work/olaf_config.json"
pids=()
for i in 1 2 3 4; do
    cli config > "$work/config.$i" &
    pids+=("$!")
done
for pid in "${pids[@]}"; do wait "$pid"; done
for file in "$work"/config.*; do grep -q 'fragment_duration_in_seconds: 47' "$file"; done
files=("$HOME"/.olaf-ape/*)
[[ ${#files[@]} == 1 && -x ${files[0]} ]]
echo "Cached payload: ${files[0]##*/}"
ln "${files[0]}" "$work/first"
cli help > /dev/null
[[ ${files[0]} -ef "$work/first" ]]
printf broken > "${files[0]}"
cli help > /dev/null
cmp -s "${files[0]}" "$work/first" && exit 1
if cli unknown-command >/dev/null 2>&1; then exit 1; else [[ $? == 2 ]]; fi

core print "$audio" reference.mp3 > "$work/print.csv"
cut -d, -f1 "$work/print.csv" > "$work/hashes"
[[ $(wc -l < "$work/hashes") -gt 10 ]]
cksum "$work/hashes"
core store "$audio" reference.mp3
core query "$audio" reference.mp3 | tee "$work/query"
grep -q 'reference.mp3' "$work/query"

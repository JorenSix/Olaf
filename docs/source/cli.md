# Command line

[Install Olaf](getting-started.md) and run `olaf help` for the command list.
Use `olaf --version` or `olaf -V` to print the package version.
Run `olaf` alone for the terminal browser. Press **s** to store, **m** to match,
**f** for a fragmented query or **q** to quit.

## Find help

Use `--help` or `-h` after any command, including REST subcommands.
You can also put `help` before the command.

```sh
olaf query --help
olaf help sync
olaf rest -h
olaf help rest query
```

Help and version requests work even with a broken configuration. They leave
the database and cache untouched.

## Check your installation

Run `doctor` after installing Olaf, moving an index or changing presets.

```sh
olaf doctor
olaf doctor --format json
```

The report shows the configuration source, preset, sample rate and Sven CPU
kernels. Olaf decodes an in-memory WAV and loads the model if Sven is selected.
It checks directory permissions and reports available space where supported.
For an existing index, it opens the database and checks the extraction profile.
This uses normal database locking. It does not scan recordings, repair the
index, create directories or write test files.

A fresh installation can pass with no index. Run `olaf store <audio-file-or-directory>`
to create one. An unset `music_dir` is optional. A configured music directory
must be accessible. Missing database and cache folders pass if Olaf has
permission to create them.

JSON output contains `version`, `platform`, `ok` and a list of `checks`. Each
check has a `name`, `status`, `detail` and a nullable `remedy`. Exit status is
0 for a usable setup (including `WARN` and `SKIP`), 1 for any `FAIL` and 2 for
invalid command arguments.

## Inputs and identifiers

- Pass files or folders. Olaf searches folders recursively. Run `olaf config` to see
  the 70 default extensions or your own `allowed_audio_file_extensions`.
  Containers such as MP4, Matroska and WebM need a supported audio stream.
- Use `.txt`, `.csv` or `.tsv` lists with one path per line. An optional identifier
  comes **before** the path, separated by a comma, tab or spaces. Lines beginning
  with `#` are ignored. Invalid entries are reported and skipped.
- By default Olaf hashes the canonical absolute path. With `--with-ids` put the
  identifier **after** each file. Use the same identifier when deleting it.
  Canonical unsigned 32-bit decimal IDs are used directly. Other labels are hashed.

```sh
olaf store --threads 4 music/
olaf store --with-ids concert.flac concert-42
olaf query excerpt.opus
olaf delete --with-ids concert.flac concert-42
```

File workers can run in parallel with `--threads`. Database writes are serialized.
Reindexing skips known identifiers by default. Use `-f` to force storage.

The number on each store line identifies the input file. Workers can finish
out of order. For batches that take at least ten seconds, terminal output also
reports completed files, failures, files per second, combined realtime speed
and estimated time remaining. Updates appear when files finish. The estimate
excludes skipped entries and assumes the remaining files take about as long
as those already processed.

Store and query timings measure elapsed time per file or fragment. Realtime
speed is the audio duration divided by that elapsed time. Store CSV and JSON
retain the historical field name `cpu_seconds` for compatibility. Avoid adding
these times to estimate batch duration because parallel operations overlap.

## Search and interpret matches

```sh
olaf query --format json excerpt.mp3
olaf query --fragmented show.mkv
olaf has --threshold 20 --format text recording.wav
olaf dedup --skip-store music/
```

| Command | Behavior |
| --- | --- |
| `query` | Write matches to stdout as CSV or JSON. Use `--no-identity-match` to exclude the same identifier. |
| `has` | Check the strongest fragment against `has_min_match_count` (default 20). JSON includes available reference tags. Text omits tags. |
| `dedup` | Store the collection and query it with self-matches excluded. Use `--skip-store` for an indexed collection. |
| `stats` | [Inspect the collection](#inspect-the-collection) or export its recording list. |

**Fragments.** `query --fragmented`, `dedup --fragmented` and `has` search long recordings
in overlapping windows. The defaults are 30 seconds with 5 seconds of overlap.
The first three `query_offset` values are 0, 25 and 50 seconds. Adjust
`fragment_duration_in_seconds` and `fragment_overlap_in_seconds` in the
[configuration](configuration.md). Zero overlap gives adjacent windows.

**Duplicates.** Check the matched interval. A short common passage can be a sample
within two different recordings. A match covering nearly the entire recording
suggests a full duplicate.

**Output.** All presets have the same commands, switches, CSV columns and messages.
In JSON, a match always has `match_count`, `path`, `match_identifier` and the start and stop
in query and reference. The Gabor presets and `sven` add what they calculate, such as `score`,
`time_factor` and `pitch_factor`.

**Damaged audio.** Olaf refuses a file that is corrupt or incomplete, stores nothing of it and
ends with exit code 1.

Store summaries go to stderr (`human`, `csv` or `json`).
For `dedup`, `--format human` keeps query output in CSV. Use `--format json` for
machine-readable results from both phases.

## Inspect the collection

```sh
olaf stats
olaf stats --limit 20
olaf stats --db --format json
olaf stats --files --format csv > recordings.csv
```

`olaf stats` shows the database location, recording count, indexed duration,
fingerprint count and density, file size and storage per hour of audio.
File size includes reusable space in `data.mdb`.

- `--files` lists recordings in database order. `--limit N` shows the first
  N recordings and still computes totals for the whole collection.
- `--db` adds the LMDB page size, tree depth and index entry count.
  The fingerprint total comes from recording metadata. Identical index entries
  can share a single stored occurrence.
- `--verbose` combines `--files` and `--db`. The configuration setting
  `verbose: true` has the same effect.

For scripts, use `--format json` or `--format csv`. Durations are in seconds
and sizes in bytes. JSON includes optional `files` and `db` fields. In CSV,
each recording has type `file` and the last row has type `summary`.
Use `olaf stats --help` for the option list.

## Standard input

Use `-` for a stream. Supply a stable identifier when storing or caching.
Use a file for containers that need random access.

```sh
olaf query - < excerpt.mp3
olaf store --with-ids - track-42 < song.mp3
```

An external producer can send mono little-endian float32 PCM at the configured sample rate.
For example, if you already use FFmpeg:

```sh
ffmpeg -i recording.mp4 -ac 1 -ar 16000 -f f32le - | olaf query --stdin-format f32le -
```

## Cache, inspect and convert

```sh
olaf cache --threads 4 music/
olaf store_cached
olaf print excerpt.mp3 > features.jsonl
olaf to_raw excerpt.mp3
olaf to_wav excerpt.mp3
```

- `cache` saves fingerprints in `~/.olaf/cache` by default. `store_cached` imports them without decoding the audio again.
- `print` writes frequency information, peaks and fingerprints as JSON Lines. Add `--verbose` for spectra.
  With `sven` there are no peaks, and a fingerprint has its complete `code` next to the `hash` for lookups.
- `to_raw` writes `olaf_audio_excerpt.raw` in the working directory. `to_wav` writes a mono WAV beside the input. Existing outputs are skipped unless forced.

## Remove data

Sven can delete by path even after the audio is gone. Supply the original
path or use numeric IDs from `olaf stats --files`. For an explicit label, use
the same file and label pair as when storing. Other presets still need the
original audio to recompute fingerprints.

```sh
olaf delete ~/Music/Jazz/track.flac
olaf delete --id 123 456
olaf delete --with-ids old.flac concert-42
```

`clear` prompts before removing database and cache files. **`clear -f` bypasses confirmation.**
Check the active paths with `olaf config` first.

### Portable reference paths

With [music_dir](configuration.md#portable-music-directories) configured,
`query`, `has`, `dedup` and `stats --files` show local absolute reference paths.
Add `--relative` for the stored path within the music directory. External paths
and explicit identifiers keep their original spelling. Use a fresh cache when
switching to portable paths.

### Synchronize a Sven index

```sh
olaf sync --dry-run
olaf sync --threads 4
olaf sync ~/Music/Jazz --prune --dry-run
olaf sync /other/audio --format json
```

| Option | Effect |
| --- | --- |
| `directory` | Scan this subtree. Defaults to `music_dir`. |
| `--dry-run` | Preview changes without writing the index. |
| `--prune` | Remove missing entries only. |
| `-f`, `--force` | Allow removal of all indexed recordings in scope. |
| `--threads n` | Use up to n workers for additions. |
| `--format human\|json` | Print a readable summary or a JSON plan. |

With no argument, `sync` scans `music_dir`. Supply a directory to limit the
scan to that subtree or to index another collection by absolute path, even
without a configured root. Sync adds new files and removes missing entries
from the index. It leaves audio, caches, explicit labels and unmarked legacy
entries alone. A rename counts as an addition and a removal. To update audio
replaced at the same path use `olaf store -f path`.

Use `--prune` for removals only. Preview either mode with `--dry-run`.
JSON on stdout describes the plan, including `add` and `remove` path arrays.
Check the exit status to confirm completion. A missing directory or a failed
scan stops sync. Imports run before removals. If an import fails, earlier
imports can remain and no removals run. Removing every indexed recording
in scope requires `--force`. Check the mount and preview the plan first.

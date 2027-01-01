# Changelog

All notable changes to Olaf. The release notes on GitHub are taken from the section of the released version.

## [Unreleased]

## [4.4.0] - 2027-01-01

### Installation checks

- `olaf doctor` checks configuration, audio decoding, storage and index compatibility. Use `--format json` for scripts.
- A fresh install passes without an index. Existing indexes are checked against the selected extraction profile without scanning the collection.

### Live microphone matching

- The REST query page now matches microphone audio continuously, starting after four seconds and updating every second with a rolling 10, 15 or 20-second window. Synchronized reference playback is optional.
- The query interface shows the active preset and marks each live request. Matches show estimated tempo and pitch differences when available and flag likely playback speed changes.

### Documentation and compatibility

- The introduction includes a new SVG diagram of fingerprint lookup.
- Existing 4.3.x indexes and caches remain compatible. No reindexing is needed.

## [4.3.1] - 2026-12-30

### Sven on x86-64

- The standard x86-64 downloads now select AVX2 at startup when the CPU and operating system support it. The same executable uses portable kernels on older machines. Apple silicon continues to use NEON. Run `olaf config` to check the active kernels.
- Existing 4.3.0 indexes and caches remain compatible. No reindexing is needed.

### Command line

- Fixed inflated processing times during parallel indexing and queries. Store reports retain fractional realtime speeds. Long indexing runs in a terminal also show completed files, throughput and estimated time remaining.
- Store CSV and JSON retain the field name `cpu_seconds` for compatibility. It now measures elapsed time per file.
- Every command, including REST subcommands, supports `--help`, `-h` and `olaf help <command>`. Help and `olaf --version` (`-V`) report the package version and work even when the configuration is invalid.

## [4.3.0] - 2026-12-29

### Portable music libraries

- Set `music_dir` on each computer to its own copy of the collection. All desktop presets store paths inside that directory relative to it. Files outside it keep absolute paths. Use `--relative` with `query`, `has`, `dedup` and `stats --files` to see library paths.
- **Start with a fresh index and cache to use portable paths.** Changing `music_dir` does not convert an existing index. [Try it with one recording](https://jorensix.github.io/Olaf/html/portable-tutorial.html) or [copy a Sven index to another computer](https://jorensix.github.io/Olaf/html/portable-transfer.html).
- REST clients can resolve matches under their own music directory. Browser playback uses the server's copy. [REST path settings](https://jorensix.github.io/Olaf/html/rest.html#portable-paths-across-computers)

### Sven

- `olaf sync` adds new recordings and removes missing entries under `music_dir`. Supply a directory to sync another tree. Preview changes with `--dry-run` or use `--prune` for removals only. Removing every recording in scope requires `--force`. Sync compares paths. Use `olaf store -f` for audio replaced at the same path.
- Delete a recording by its original path or with `olaf delete --id 123` even when the audio is gone. Find IDs with `olaf stats --files`.
- Fixed matching beyond nine hours in a single recording and excluded silent padding from reported durations for short recordings.
- Builds targeting x86-64 with AVX2 accelerate code comparisons and channel mixing.

### Command line

- All presets now have the same commands, switches and output. `query` and `dedup` also print the CSV header and the summary line with `robust`, `gabor-pair` and `gabor-triplet`. **Scripts that read CSV from these presets have to skip the header line.**
- `cache`, `store_cached` and `print` work with `sven`.
- With `sven`, `match_count` is now the score in hundredths. It was the number of compared codes, which is the same for every match. `olaf has` therefore picks the best match, and `--threshold` is useful.
- A corrupt or incomplete file is still refused as a whole. The message now says so for every preset: `the audio is corrupt or incomplete`. The REST server answers with status 422 instead of 500.

## [4.2.1] - 2026-12-29

### Downloads

- The universal `olaf.com` is a third of its size in 4.2.0: 38 instead of 120 MB. Its nine programs now share one copy of the network for the `sven` preset and read it from `olaf.com`. Keep that file in place while Olaf runs.
- The program that `olaf.com` installs in `~/.olaf-ape` is about 13 MB smaller too. You can delete older files in that folder.
- The programs for a single platform, results and indexes are the same as in 4.2.0. **Existing indexes and fingerprint caches remain compatible.**

## [4.2.0] - 2026-12-28

### New preset: Sven

- The new `sven` preset recognizes excerpts that are noisy or have another tempo, pitch or speed, also in a large collection. A small neural network, included in the program, turns audio into compact codes. [What to expect from Sven](https://jorensix.github.io/Olaf/html/olaf-v4.html#use-sven) · [How it differs from the other presets](https://jorensix.github.io/Olaf/html/introduction.html#three-ways-to-recognize-a-recording)
- With 200,000 tracks in the index, it recognized 98-100% of 10-second excerpts with a tempo, pitch or speed change of 1 to 11%. The index took 6.7 GB and a query about 0.8 s on one core of an Apple M3 Pro. Searches take much longer than with `olaf`.
- Recognizing music through a phone is experimental: about half of the test recordings were found.
- To try it, set `"preset": "sven"` and use a new `db_folder`. [Configuration example](https://jorensix.github.io/Olaf/html/configuration.html#select-a-preset)
- `olaf` remains the default. **Existing 4.1.x indexes and fingerprint caches remain compatible.**
- Downloads are about 12 MB larger because of the trained network. The universal `olaf.com` contains nine programs with a network each and grows from 26 to 120 MB. Use the download for your own platform where you can.

### Reliability

- On macOS, starting an `olaf` command while another one finished using the same database could fail with "No such file or directory". Opening now retries.
- The Makefile targets compile with GCC 14 on Linux again.

### Matching

- The default `olaf` preset combines votes that one alignment splits over two adjacent offset cells. Matches gain votes, appear as one row instead of two and are located more reliably after small speed or tempo changes. Only a match that already passes every threshold can gain votes, so no additional recordings are reported. **Existing indexes and caches remain compatible.**
- `match_count` can be higher than before. Review custom thresholds such as `has_min_match_count` if you rely on exact counts. FFT pairs, Gabor presets and the ESP32 matcher are unchanged.

## [4.1.2] - 2026-12-16

### Desktop audio and installation

- Olaf now accepts 70 audio and media file extensions by default, up from 10. Containers such as Matroska and WebM need a supported audio stream. Olaf mixes the selected stream down to mono. A custom `allowed_audio_file_extensions` list still takes precedence.
- **Existing 4.1.x indexes and fingerprint caches remain compatible.**
- [Install the latest release](https://jorensix.github.io/Olaf/html/getting-started.html) on macOS, Linux or Windows (Git Bash). The installer prefers a native x86-64 or ARM64 binary and tries the experimental Cosmopolitan build if needed.

```bash
curl -fsSL https://jorensix.github.io/Olaf/install.sh | bash
```

### Guides and demos

- The [guides and browser demos](https://jorensix.github.io/Olaf/) have a new design. Follow a recorded store and query session, [choose a preset](https://jorensix.github.io/Olaf/html/olaf-v4.html) or [compare recordings and monitor a microphone](https://jorensix.github.io/Olaf/html/rest.html#browser-interface).

### C API

**Breaking source change.** Public structures now consistently use the `Olaf_` prefix. Update these names in C callers and bindings before rebuilding. Structure layouts and fingerprint hashes are unchanged. See the [C API reference](https://jorensix.github.io/Olaf/doxygen/).

| Previous name | New name |
| --- | --- |
| `struct eventpoint` | `Olaf_Event_Point` |
| `struct extracted_event_points` | `Olaf_Event_Points` |
| `struct fingerprint` | `Olaf_Fingerprint` |
| `struct extracted_fingerprints` | `Olaf_Fingerprints` |
| `Olaf_Resource_Meta_data` | `Olaf_Resource_Metadata` |

## [4.1.1] - 2026-12-15

### Desktop audio

- The desktop CLI includes FFmpeg 9.1 for decoding, resampling, metadata and previews. Files and REST uploads stream into the fingerprint pipeline without temporary audio files. Existing 4.1.0 indexes remain usable.
- Read compressed audio from stdin with `olaf query -` or `olaf print -`. For store and cache, supply an identifier with `--with-ids - track-42`. Some MP4 files require seekable input.
- **The microphone command has been removed.** Pipe external capture into `olaf query --stdin-format f32le -` using mono samples at the configured rate. See the [CLI guide](https://github.com/JorenSix/Olaf/blob/v4.1.1/docs/source/cli.md#audio-from-standard-input).
- Fragmented queries now use 30-second windows with five seconds of overlap by default. Set `fragment_overlap_in_seconds` to zero for adjacent windows. Storage still processes each recording once.
- REST previews use AAC in MP4. Live monitoring uses WAV.

### Building from source

Run `git submodule update --init --depth 1` before `zig build` to fetch the pinned FFmpeg sources. The browser, ESP32 and Python wrapper continue to accept decoded samples.

## [4.1.0] - 2026-12-15

### Index compatibility

**Rebuild FFT indexes and caches from source audio when upgrading to 4.1.0.** The `olaf` and `olaf-lite` presets now extract peaks in previously skipped frequency bands. The default triplet hash and fingerprint selection have also changed. Regenerate custom embedded reference headers and rebuild native bindings.

If you are upgrading from before 3.4.0, back up your database first. LMDB 1.0 cannot open older databases directly. See the [LMDB migration guide](https://github.com/JorenSix/Olaf/blob/v4.1.0/docs/source/getting-started.md#upgrading-to-olaf-340).

### Fingerprinting and matching

- Restore FFT peak detection in bins 82–132 and 461–470. The inclusive `max_frequency_bin` setting defaults to 470 (7,344 Hz at 16 kHz).
- Store up to two ranked triplets per anchor and probe up to four per query anchor. Triplets encode relative power for identical first and last bins and refine the first frequency gap for anchors below bin 16.
- Narrow lookups for crowded hashes and require evidence across query frames. The desktop collision limit increases to 2,500. ESP32 retains its 50-hit buffer.
- Reuse FFT maxima and vectorize small Gabor filters. The C streaming API supports caller-owned FFT feature storage.

### Embedded, browser and evaluation tools

- ESP32 and the classic browser matcher use a 12-row temporal filter, pair distances of 1–17 hops and five anchor-frame runs. Arduino ESP32 static FFT storage drops by 25,392 bytes. Desktop FFT pairs keep their one-run default.
- Explore all five strategies with aligned spectra and linked hover details in the browser fingerprint inspector.
- Add a [seeded 1,000-query benchmark and OTA replay tools](https://github.com/JorenSix/Olaf/tree/v4.1.0/support/eval). Build the Python wrapper with out-of-line CFFI.
- Organize platform code under `targets/`, evaluation tools under `support/` and third-party C code under `src/vendored/`. Publish the guides, demos and C API reference together.

## [4.0.0] - 2026-12-14

- Keep classic FFT triplets and fixed-offset matching as the default. Compatible Olaf 3.4 FFT indexes and caches still work with 4.0.0.
- Add opt-in constant-Q pair and triplet presets and a [robust Gabor preset](docs/source/olaf-v4.md) for speed, tempo and pitch changes. Robust uses 36 bands per octave, up to two stored triplets and five query triplets per anchor. Use a separate database and cache when switching extraction profiles.
- Document the five presets, [measured retrieval and playback results](docs/source/olaf-v4.md#measured-retrieval), and the C streaming and matching APIs. Include the vendored gbr license and notice in desktop release archives.

## [3.4.0] - 2026-12-12

### Breaking change

- Olaf now uses [LMDB 1.0.4](https://git.openldap.org/openldap/openldap/-/tree/LMDB_1.0.4/libraries/liblmdb). **Existing databases cannot be opened directly.** Stop Olaf and back up your database. Reindex into a fresh directory or export all named databases with LMDB 0.9 `mdb_dump -a` and import with LMDB 1.0 `mdb_load`. See the [migration instructions](https://github.com/JorenSix/Olaf/blob/v3.4.0/README.md#upgrading-to-olaf-340).

### Changed

- Ported the CLI, test suite and Cosmopolitan payloads to Zig 0.17.1. C bindings are generated per target with translate-c. The fingerprint algorithm is unchanged.

## [3.3.5] - 2026-12-12

### Changed

- Updated the vendored [PFFFT library](https://github.com/bungee-audio-stretch/pffft/tree/67a4a6a113179ab4ac398298f46fce8dd60498dc) to `67a4a6a`. This updates SIMD detection and removes obsolete 32-bit ARM assembly. Olaf retains its allocation failure checks.

## [3.3.4] - 2026-12-12

### Added

- Experimental `olaf.com` download with nine native CLI builds in a single executable. It caches the matching build under `~/.olaf-ape/` and uses FFmpeg from PATH.
- Native OpenBSD amd64 archive and experimental Cosmopolitan C library for x86-64 and ARM64.

### Fixed

- The raw C CLI can now print fingerprints without a metadata file.
- Container builds use FFmpeg 8.1.4, available for both supported architectures in Alpine 3.24.

## [3.3.3] - 2026-10-16

### Added

- Versioned container images at `ghcr.io/jorensix/olaf` for Linux ARM64 and x86-64, published alongside Olaf release tags with OCI metadata, provenance, and an SBOM.
- Native container smoke tests for audio decoding, matching, persistent database volumes, and MP3 clip encoding.

### Changed

- Docker uses a non-root distroless runtime containing Olaf and prebuilt FFmpeg/ffprobe 8.1.2, without a shell or package manager.
- Persistent database/cache storage lives under `/data`, with music collections mounted at `/music`. Compose uses a named data volume and a read-only music mount.
- The container entrypoint is now `olaf`; pass commands directly, for example `docker run ... ghcr.io/jorensix/olaf:3.3.3 store /music/sample.mp3`.

### Migration

- To reuse the previous container database, mount the old host data directory's `docker` subdirectory at `/data`. Preserve indexed music paths or re-index using `/music`.
- No fingerprinting algorithm or database format changes.

## [3.3.2] - 2026-10-01

### Fixed

- Live reference playback keeps the same source through repeated matches and temporary missing results, fading only after 15 seconds without recent confirmation. Clip handoffs preserve the playback timeline; different references still switch immediately.
- Live alignment uses capture-frame timestamps and elapsed AudioContext time, with fixed latency compensation of 20 ms for input and 20 ms for output. These are device latency assumptions, not measured values.
- Explicit gain anchors prevent premature fades during clip handoffs and reference changes.
- Browser demos load their bundled sample audio correctly.

### Added

- Bundled sample audio for browser demos and regression coverage for live playback continuity, latency compensation, and clip handoffs.

## [3.3.1] - 2026-10-01

### Added

- Microphone recording beside file upload at `/ui`, with in-memory capture and **Stop and query** submission to the existing endpoint.
- Continuous microphone monitoring at `/ui_live`, enabled by `rest_ui`, with a Zig backend and a single self-contained HTML frontend. Rolling 15-second WAV queries use XMLHttpRequest and prioritize matches from the newest five seconds.
- Automatic reference playback aligned using capture-frame timestamps and a shared AudioContext clock, including request and decoding delays. Reference clips span five seconds before through 25 seconds after the matched current position, crossfade during replacement, and fade out after ten seconds without recent confirmation.
- Tests for live capture timing, stale responses, recent-song priority, WAV validation, and the live HTTP endpoint.

### Changed

- Web UI results omit matches shorter than 0.75 seconds.
- Playback controls use **Query** terminology and a single mixing slider, without redundant preset buttons.

### Known issues

- Microphone access requires HTTPS or localhost. Headphones avoid recapturing reference playback.
- Reference playback requires indexed audio files to remain accessible. Live monitoring is unavailable on `olaf rest serve-lb`.

## [3.3.0] - 2026-09-30

### Added

- A web page at `/ui` on `olaf rest serve`, enabled with `"rest_ui": true` (off by default). Drop or pick an audio file and the results page lists every match with its match count and the verified part in green on the query timeline. It plays the query and the selected match in sync from the start of the query, with a slider from only the original to only the match. The page is self-contained: the audio of the query and of every match is in it as base64 MP3, cut with ffmpeg. It lives in `cli/ui/` and plugs into the server as an optional extension.
- List files can be `.csv` or `.tsv` as well as `.txt`. A line is a file name, or `identifier file_name` separated by a tab, a comma or spaces, so identifiers can be given in bulk, as with `--with-ids`. This works for `store`, `query`, `delete` and the other commands that take audio files.

### Changed

- `olaf help` and usage errors wrap descriptions and option tables to the terminal width.

### Known issues

- `/ui` has no audio for items stored with an explicit identifier (`--with-ids`, an identifier in a list file, `/api/store`): the database records the identifier, not the file.
- `/ui` is not available on `olaf rest serve-lb` and does not fragment long queries.

## [3.2.2] - 2026-09-27

### Added

- `olaf rest serve --listen host:port` (or a port alone, on `127.0.0.1`), so `--listen 0.0.0.0:8920` serves other machines. The same for `olaf rest serve-lb`.
- `olaf rest serve -n count`: serves count instances in one process, on consecutive ports, each with its own database, and prints the `rest_lb_backends` to use. `-n 2` matches the default backends of `serve-lb`.
- `rest_append_db_path_with_addr` (default `true`): `olaf rest serve` keeps its database in `db_folder/<host>_<port>/` (e.g. `127-0-0-1_8920/`), so servers on one machine never share a database. `false` serves `db_folder` itself.
- Informative request logs: the identifier and upload size, where audio was stored or skipped, how many endpoints answered, the number of matches and the best one. A failed backend gets a warning line of its own.
- `olaf rest serve-lb` checks the health of every backend at startup. `olaf rest serve` logs the database it serves.
- The browser spectrogram demo has a logarithmic frequency axis option.

### Changed

- The REST settings are one address per server: `rest_listen` (`127.0.0.1:8920`) and `rest_lb_listen` (`127.0.0.1:9920`) replace `rest_host`, `rest_port` and `rest_lb_port`. The default `rest_lb_backends` are `127.0.0.1:8921` and `127.0.0.1:8920`.
- `--port` is replaced by `--listen`.
- `rest_endpoint` is removed: `olaf rest store`, `query` and `has` default to the `olaf rest serve` on `rest_listen`.
- Startup messages go through the log like the request lines; `olaf rest serve-lb` logs with the `olaf_rest_lb` scope, `olaf rest serve` with `olaf_rest`.
- By default `olaf rest serve` now serves `db_folder/<host>_<port>/` instead of `db_folder`: set `rest_append_db_path_with_addr` to `false` to serve an existing database.

## [3.2.1] - 2026-09-26

### Added

- `wasm/spectrogram.html`: a browser demo that draws Olaf's own spectra of the resampled audio (WebGL) with the event points on the block and frequency bin they were found in. It plays the microphone, the test query or a local file. `basic.html` stays the simple demo.
- `node wasm/olaf_wasm_test.mjs` runs the browser module in node: the test query must match, noise must not, and every event point must lie on its spectral peak. `zig build test` runs it (skipped without node, ffmpeg or the dataset).
- An architecture diagram of the Olaf components in the README.

### Changed

- The browser module is built with Zig (`zig build web`, or `make web`) into `wasm/js/olaf.wasm` (about 75KB, checked in). Emscripten is no longer used.
- The worklet is a plain ES module (`wasm/js/olaf_processor.js`) that imports libsamplerate-js 2.1.2 (`libsamplerate.worklet.js`, vendored once instead of three copies) and a shared loader (`olaf_wasm.js`). `wasm/js/olaf.js` creates the worklet node for the demo pages.
- The demos are served from the repository root with `python3 -m http.server`; `wasm/cors_server.py` is removed. The microphone demos switch off echo cancellation, noise suppression and automatic gain control.

### Fixed

- `make web` failed to link with current Emscripten (`--bind`); it now calls `zig build web`.
- `src/olaf_wasm.c` read the configuration before it was initialized on the first call, and passed the matched name as a pointer instead of a string.

## [3.2.0] - 2026-09-26

### Added

- `olaf rest serve`: a REST API over the local database, with `POST /api/store`, `POST /api/query`, `GET /api/stats` and `GET /api/healthz`. Audio is sent as the request body and parameters in the query string.
- `olaf rest serve-lb`: a load balancer with the same API over several `olaf rest serve` instances, for horizontal scaling. It stores on one backend (random, or by identifier hash) and queries all of them.
- Every response lists one result per database plus a combined summary, even when there is only one database.
- `olaf rest store` / `olaf rest query`: store and query through one REST endpoint, with the arguments and output of `olaf store` / `olaf query`. The endpoint is a URL argument or `rest_endpoint`. Through an `olaf rest serve-lb` the output matches that of a single database holding everything, capped at `max_results` matches per query.
- `olaf has` / `olaf rest has`: whether each file is indexed. It runs a fragmented query and reports a match when the best `match_count` reaches `has_min_match_count` or `--threshold`. Output is JSON (with `ffprobe` tags of the matched file, when available) or `--format text`.
- `olaf rest serve` / `serve-lb` own their port: when the port is already in use they stop with an error (exit status 1) instead of sharing it. A stopped server's port can be taken again right away.
- New settings `has_min_match_count`, `rest_endpoint`, `rest_host`, `rest_port`, `rest_max_body_mb`, `rest_workers`, `rest_lb_port`, `rest_lb_backends` and `rest_lb_store_strategy`. `--port` overrides the port.
- The HTTP code lives in `cli/rest/` (Zig module `olaf_rest`, std only) and is linked into the CLI.

## [3.1.1] - 2026-09-24

### Fixed

- Cache and print modes write the final batch of fingerprints at the end of audio. This also fixes missing fingerprints and shortened tail matches when using the cache-backed CLI store path.
- Added dataset regressions checking cache row counts against metadata and comparing tail matches between direct and cache-backed storage.

### Changed

- `olaf stats` prints summary statistics by default. Use `--verbose` or config `"verbose": true` to include the per-file table; neither CLI mode dumps individual fingerprints. The default config remains nonverbose.
- Added `olaf_db_print_stats(db, include_files)` for summary and optional per-file reporting while preserving the legacy `olaf_db_stats()` behavior.

### Validation and compatibility

- Native suite: 77 tests passed, 1 skipped. Clean memory-backend build passed.
- Existing databases remain readable. Regenerate affected caches and re-index affected audio to recover fingerprints omitted by earlier versions; upgrading alone does not restore missing entries.

## [3.1.0] - 2026-09-23

Core safety improvements for native and embedded use. Default fingerprints and existing databases remain compatible; unsafe custom configurations are now rejected.

### Fixed

- Fingerprint database writers flush at buffer capacity, preventing buffer overruns when extraction produces large batches.
- LMDB handles for the same directory share an environment with coordinated writer and snapshot lifetimes, avoiding premature environment closure and races during parallel CLI work.
- Core constructors validate configuration before allocating buffers or opening audio, return NULL with EINVAL for invalid settings, and clean up partial allocations on ENOMEM. Configurations must outlive their objects and structural settings must remain unchanged while in use.
- The CLI validates JSON and programmatic configurations before narrowing C casts, creating storage, decoding audio, or starting workers. The schema documents supported bounds and relationships.
- Event-point extraction uses an owned time-filter scratch buffer; ARM NEON handles short and non-multiple-of-four filters safely.
- Matcher duration conversions use checked double-precision arithmetic, and configuration-sized result buffers are allocated during construction.
- Zig, standalone C, Python, and ESP32 callers handle constructor failures and partial initialization safely.

### Tests

- Added buffer-capacity, LMDB concurrency, configuration-boundary, allocation-failure, C/Zig parity, and Python cleanup regressions.
- Verified native and Linux ASan/UBSan checks, database TSan checks, 32-bit compilation, memory-backend and shared-library builds. ESP32 hardware validation was not run; WASM-specific work is excluded.

## [3.0.0] - 2026-09-23

A robustness release of the Zig command line interface. The C core and its public headers are unchanged, so existing databases stay compatible.

### Breaking changes

- Options and files a command does not use are rejected with exit status 2 instead of silently ignored (e.g. `cache --fragmented`, `store_cached song.mp3`, `query --format human`). A `--with-ids` identifier may not start with `-`.
- Usage errors exit with status 2; processing failures with status 1.
- JSON query output: `fingerprints_matched` is renamed to `query_fingerprints`, which is what it counts.
- `store` numbers stored and skipped files together (`2/5 Skipped ...`); skip records carry an index in every format.
- Release archives ship `olaf_config.example.json` and `olaf_config.schema.json` instead of a live `olaf_config.json`. The previous archives' config next to the binary stored the database in `/tmp` and resampled to 2000 Hz.
- TUI (`olaf` without arguments): `m` matches (queries) the selected file, `q`/`Q` quits.
- `make uninstall` no longer deletes `~/.olaf` (your database).

### Added

- `store` skips already indexed files (`skip_duplicates`); `-f` stores them anyway.
- `-f` for `to_raw`, `to_wav` and `cache` redoes existing outputs; reused outputs are reported.
- Store extraction runs in parallel; only the database write is serialised.
- The config is validated: unknown keys are warned about, wrongly typed values and out-of-range integers are errors. A JSON schema (`cli/olaf_config.schema.json`) matches the code.
- The TUI runs store and query in a background thread, stays responsive, skips already indexed files and writes ffmpeg/core messages to `~/.olaf/olaf_tui.log` (Linux, macOS).

### Fixed

- Crashes and data loss:
  - `delete` of a file that is not indexed no longer kills the run inside the core.
  - The database is checked (writable folder, lock and data files) before workers start, so LMDB errors do not `exit()` halfway through a batch; parallel queries on a new database no longer race.
  - `delete` and queries on a fresh install no longer exit inside the core.
  - An interrupted `cache` no longer blocks a file forever; cache files are written to `.part` files and renamed into place.
  - `store_cached` reports a malformed cache file and continues, with a per-file line and a summary; it stores exactly what `store` stores.
- Output:
  - CSV paths with commas are quoted so strict RFC 4180 readers parse them.
  - JSON is valid for file names that are not UTF-8.
  - Query output is flushed, so live (`microphone`) results are not lost when piped.
  - Long paths and identifiers no longer lose their record.
  - The end-of-query row is kept when only self-matches are found (`dedup`).
  - Output redirected to a file is complete.
  - `delete` and `cache` print one numbered line per file; `dedup --format csv` has a header.
- Paths and platforms:
  - Builds and runs on Windows again; `~` resolves from `USERPROFILE`.
  - Identifiers are derived from the canonical absolute path; symlinked audio files in a folder are stored.
  - Temp raw audio goes to `$TMPDIR` (an empty value is ignored); a missing home directory is an error instead of a literal `./~` folder.
  - `db_folder` without a trailing slash works; directories are processed in sorted order.
- Commands:
  - `--fragmented` honours `fragment_duration_in_seconds` and reports the fragment offset.
  - `microphone` uses per-platform defaults, prints live results, does not leave ffmpeg running on errors and fails clearly on Windows.
  - `clear` deletes only Olaf-owned files, removes temp audio leftovers and accepts `y`/`yes`.
  - `to_raw`/`to_wav` no longer report stale or foreign output as converted.
  - Config files up to 1 MiB are accepted.
- Python wrapper: audio identifiers match the CLI's.
- Make: C builds on Linux (`strdup` declaration), `make test` runs the C tests, `make lib` does not link stale objects.

### Changed

- The C bridge is replaced by a Zig session layer (`cli/olaf_cli_session.zig`, `olaf_cli_core.zig`, `olaf_cli_output.zig`) over the public C API.
- Functional tests use one fixture and an output snapshot (`tests/golden/output_snapshot.txt`).

### Documentation, build and eval

- README, AGENTS.md, test and Windows docs describe the current CLI (TUI, `ffprobe` for `--fragmented`, runtime JSON config, per-platform microphone defaults).
- `eval/olaf_benchmark/olaf_benchmark.py` works again and runs in a sandboxed home; `eval/olaf_memory_use.rb` is repaired; `olaf_result_utils.py merge` takes the fragment length.
- CI runs the C tests and `zig build test`.

### Known limitations

- A read-only `data.mdb` cannot be queried: the bundled LMDB opens a write descriptor for its meta page.
- `store_cached` identifiers longer than 511 bytes are truncated by the core and get a different id than `store` gives them.
- Progress lines go to stdout for some commands and stderr for others.

## [2.0.10] - 2026-06-20

See the [GitHub release](https://github.com/JorenSix/Olaf/releases/tag/v2.0.10).

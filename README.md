<img align="right" src="docs/olaf.svg" width="100" height="100" alt="Olaf acoustic snowflake logo">

# OLAF - Overly Lightweight Acoustic Fingerprinting

![Olaf build and test status](https://github.com/JorenSix/Olaf/actions/workflows/make.yml/badge.svg)! [![JOSS Paper](https://joss.theoj.org/papers/f5b4572fd51939c2ab8363e561bdb2b7/status.svg)](https://joss.theoj.org/papers/f5b4572fd51939c2ab8363e561bdb2b7)

Olaf is a C application or library for content-based audio search. Olaf is able to extract fingerprints from an audio stream, and either store those fingerprints in a database, or find a match between extracted fingerprints and stored fingerprints. Olaf does this efficiently in order to be used on **embedded platforms**, traditional computers or in web browsers via WASM.

Please be aware of the patents US7627477 B2 and US6990453 and perhaps others. They describe techniques used in algorithms implemented within Olaf. These patents limit the use of Olaf under various conditions and for several regions. Please make sure to consult your intellectual property rights specialist if you are in doubt about these restrictions. If these restrictions apply, please **respect the patent holders rights**. The main aim of Olaf is to serve as a learning platform on efficient (embedded) acoustic fingerprinting algorithms.

> **Upgrading to Olaf 3.4.0** — LMDB 1.0 cannot open older Olaf databases. [Back up and migrate your index](#upgrading-to-olaf-340) before switching binaries or Docker images.

## Olaf 4.0

The default `olaf` preset uses three FFT peaks per fingerprint and fast fixed-offset matching. Use it for large indexes and queries at the original playback speed and pitch. The `olaf-lite` preset uses two FFT peaks with the same offset matcher.

For queries with speed, tempo or pitch changes, opt in to `{"preset":"robust"}` in the desktop CLI. It uses 36 Gabor bands per octave and estimates time and pitch factors. The `gabor-pair` and `gabor-triplet` presets use 24 Gabor bands per octave and fixed-offset matching for comparing spectral frontends. Use a separate database and cache when changing extraction profiles.

See the [v4 algorithm guide](docs/olaf-v4.md) for setup, trade-offs and measured retrieval rates.

## Overview

1. [Why Olaf?](#why-olaf)
2. [Olaf on traditional computers](#olaf-on-traditional-computers)
   - [Compilation](#compilation)
   - [Compilation with Zig](#compilation-with-zig)
   - [Olaf on Docker](#olaf-on-docker)
3. [Olaf in the browser](#olaf-in-the-browser)
4. [Embedded Olaf](#embedded-olaf)
5. [Olaf Usage](#olaf-usage)
   - [Store fingerprints](#store-fingerprints)
   - [Query fingerprints](#query-fingerprints)
   - [Delete fingerprints](#delete-fingerprints)
   - [Deduplicate a collection](#deduplicate-a-collection)
   - [Database stats](#database-stats)
   - [Cache fingerprints and store cached fingerprints](#cache-fingerprints-and-store-cached-fingerprints)
6. [Configuring Olaf](#configuring-olaf)
7. [Testing, evaluating and benchmarking Olaf](#testing-evaluating-and-benchmarking-olaf)
   - [Testing Olaf](#testing-olaf)
   - [Evaluating Olaf](#evaluating-olaf)
   - [Benchmarking Olaf](#benchmarking-olaf)
8. [Contribute to Olaf](#contribute-to-olaf)
9. [Olaf documentation](#olaf-documentation)
10. [Limitations of Olaf](#limitations-of-olaf)
11. [Further Reading](#further-reading)
12. [Credits](#credits)

## Why Olaf?

With respect to other audio search systems, Olaf stands out for three reasons:

* Olaf runs on embedded devices.
* Olaf is fast on traditional computers.
* Olaf runs in the browsers.

There seem to be no lightweight acoustic fingerprinting libraries that are straightforward to run on embedded platforms. On embedded platforms memory and computational resources are severely limited. Olaf is written in portable C with these restrictions in mind. Olaf mainly targets 32-bit ARM devices such as some Teensy's, some Arduino's and the ESP32. Other modern **embedded platforms** with similar specifications and should work as well.

Olaf, being written in portable C, also targets **traditional computers**. There, the efficiency of Olaf makes it run fast. On embedded devices reference fingerprints are stored in memory. On traditional computers fingerprints are stored in a high-performance key-value-store: LMDB. LMDB offers a B+-tree based persistent storage ideal for small keys and values with low storage overhead.

Olaf works in **the browser**. Via Zig Olaf can be compiled to [WASM](https://en.wikipedia.org/wiki/WebAssembly). This makes it relatively straightforward to combine the capabilities of the [Web Audio API](https://developer.mozilla.org/en-US/docs/Web/API/Web_Audio_API) and Olaf to create browser based audio fingerprinting applications.

![Olaf in the browser](./docs/olaf_in_browser.svg)
*Olaf running in a browser*

![Olaf components](./docs/olaf-architecture.svg)
*Olaf components: the ESP32, browser (WASM), Python and Zig CLI/REST front ends all use the same portable C core, with an in-memory index on ESP32 and WASM and LMDB on desktop*

Olaf was featured on [hackaday](https://hackaday.com/2020/08/30/olaf-lets-an-esp32-listen-to-the-music/). There is also a small discussion about Olaf on [Hacker News](https://news.ycombinator.com/item?id=24292817).

## Olaf on traditional computers

To use Olaf `ffmpeg` (and `ffprobe`, which `--fragmented` uses to read durations) need to be installed on your system. While the core of Olaf is in pure c, a Zig wrapper provides an easy to use interface to its capabilities. The Zig wrapper converts audio (with `ffmpeg`), parses command line arguments and reports results in a readable format.

To install ffmpeg on a Debian like system: `apt-get install ffmpeg`. On macOS `ffmpeg` can be installed with [homebrew](https://brew.sh/) by calling `brew install ffmpeg`.


### Compilation

To compile Olaf for traditional computers, [Zig 0.17.1](https://ziglang.org/download/) is used: the default `make` target simply calls `zig build`. Make sure Zig and `ffmpeg` are installed. Compilation and installation:

```bash
#sudo apt-get install ffmpeg

git clone https://github.com/JorenSix/Olaf
cd Olaf
make
sudo make install
```

By default, a directory named `.olaf` is created in the current user home directory. The command line binary is installed to `/usr/local/bin/olaf`, which is assumed to be on the user's path.

The Makefile additionally contains `gcc` based targets (C11 standard) for special purposes: `make compile_core` builds the standalone C core binary `bin/olaf_core`, `make lib` builds the shared library used by the python wrapper, `make mem` builds the in-memory version `bin/olaf_mem` used to generate embedded fingerprint headers and `make web` builds the browser WebAssembly module (via `zig build web`). Note that `zig build` compiles the C core with stricter flags (`-Wextra -Werror=return-type -fPIC`) than the gcc targets (`-W -Wall -pedantic`).

### Upgrading to Olaf 3.4.0

Olaf now embeds [LMDB 1.0.4](https://git.openldap.org/openldap/openldap/-/tree/LMDB_1.0.4/libraries/liblmdb).
The [on-disk format changed](http://www.lmdb.tech/doc/upgrading.html). This affects the CLI, REST server, Python wrapper and Cosmopolitan builds that use LMDB. The fingerprint algorithm and in-memory indexes are unchanged.

Stop all readers and writers and back up the entire database directory. Keep your old binary and database together for rollback. Use a fresh directory or Docker volume for the new index. Never share a database between the two versions.

**Reindex from audio** by setting `db_folder` to an empty directory in `olaf_config.json` and running `olaf store` with the original references and fingerprint settings.

**To retain an existing index**, use LMDB 0.9's `mdb_dump` and LMDB 1.0's `mdb_load` on the same host. The example uses the default database location. Adjust the tool paths and directory for your installation. Run these commands in a shell that stops on errors.

```sh
set -e
old="$HOME/.olaf/db"
new="$HOME/.olaf/db-1.0"
mkdir "$new"
dump=$(mktemp)
/path/to/lmdb-0.9/mdb_dump -a -f "$dump" "$old"
/path/to/lmdb-1.0/mdb_load -f "$dump" "$new"
```

The `-a` option exports both named databases. Set `db_folder` to the new directory, then check `olaf stats` and query a known recording before resuming service. Keep the backup until you have verified the results. For Docker, migrate the volume's `/data/db` directory offline and mount the new volume at `/data`.

### Compilation with Zig

Zig can also be invoked directly. Zig is a programming language which also ships with a c compiler. In this project Zig is employed as an easy to use cross-compiler.

A `build.zig` file is provided. Just call "zig build" to compile for your platform. On an M1 mac it gives the following:

```bash
zig build
file zig-out/bin/olaf # Mach-O 64-bit executable arm64
```

The power of Zig is, however, more obvious when an other target is provided. For a list of platforms, please consult the output of `zig targets`. To build a windows executable run the following commands.

```bash
zig build -Dtarget=x86_64-windows-gnu -Doptimize=small
file zig-out/bin/olaf.exe # PE32+ executable (console) x86-64, for MS Windows
```

Download [olaf.com](https://github.com/JorenSix/Olaf/releases/latest/download/olaf.com) for the experimental single-file CLI. On Unix, run `chmod +x olaf.com` and `./olaf.com help`. It caches the native CLI in `~/.olaf-ape/` and requires FFmpeg for audio decoding. See [Cosmopolitan builds](targets/ape/README.md) for platforms and build instructions.

Zig also supports WebAssembly as a target platform. The browser module, with the memory db, is built with `zig build web` (see [Olaf in the browser](#olaf-in-the-browser)). Passing a WebAssembly target installs the same module:

```bash
zig build -Dtarget=wasm32-wasi-musl
file zig-out/bin/olaf.wasm #WebAssembly (wasm) binary module version 0x1 (MVP)
```


Olaf has been designed with a UNIX like environment in mind but also works on Windows thanks to the Zig cross compilation. It is less tested on Windows.

### Olaf on Docker

Release images are published to `ghcr.io/jorensix/olaf` for **linux/amd64** and **linux/arm64**, using the same version as Olaf (`vX.Y.Z` and `X.Y.Z` tags). `latest` tracks stable releases. The distroless `scratch` runtime contains static Olaf, FFmpeg 8.1.4, and ffprobe, with no shell or package manager. FFmpeg and ffprobe are prebuilt [Alpine 3.24 packages](https://pkgs.alpinelinux.org/package/v3.24/community/x86_64/ffmpeg), pinned to `8.1.4-r0`; they are not compiled during the Olaf build. Only the binaries, their shared-library dependencies, and CA certificates enter the runtime.

```bash
# Replace latest with a published version to pin your deployment.
IMAGE=ghcr.io/jorensix/olaf:latest
docker volume create olaf-data
docker run --rm -v olaf-data:/data -v "$PWD:/music:ro" "$IMAGE" store /music/sample3.mp3
docker run --rm -v olaf-data:/data -v "$PWD:/music:ro" "$IMAGE" query /music/sample3.mp3
docker run --rm -v olaf-data:/data "$IMAGE" stats
```

`/data/db` holds the database and `/data/cache` holds the cache. Mount your music collection at `/music` (the working directory), keeping the same container paths for indexing, querying, and UI playback. Music can be mounted read-only; conversion commands that write beside the input require a writable music mount. The image runs as UID/GID `65532:65532`. Named volumes work immediately; for a bind mount, create a host directory writable by that UID, or use `--user "$(id -u):$(id -g)"` with a directory writable by your user. Mount a custom configuration at `/data/.olaf/olaf_config.json`, keeping its database and cache paths under `/data`.

The entrypoint is now `olaf`: pass `store`, `query`, or other arguments directly, without repeating `olaf`. Older images used `/root/.olaf/docker/{db,cache}`; to reuse that data, mount the old host directory's `docker` subdirectory at `/data`. Keep existing music paths available if reusing an index, or re-index using `/music`.

For Compose, set `OLAF_MUSIC_DIR` to your collection's absolute host path and optionally `OLAF_IMAGE` to a versioned image:

```bash
export OLAF_MUSIC_DIR=/absolute/path/to/music
docker compose -f targets/docker/compose.yml run --rm olaf store /music/sample3.mp3
docker compose -f targets/docker/compose.yml run --rm olaf query /music/sample3.mp3
docker compose -f targets/docker/compose.yml run --rm olaf stats
# Build locally instead:
docker compose -f targets/docker/compose.yml build
```

For REST service access, publish the port and listen on all container interfaces:

```bash
docker run --rm -p 8920:8920 -v olaf-data:/data -v "$PWD:/music:ro" "$IMAGE" rest serve --listen 0.0.0.0:8920
```

The [container workflow](.github/workflows/docker.yml) builds and smoke-tests both architectures on native runners before publishing on `v*` tags. It checks that the tag matches `build.zig.zon`, adds OCI source/version/revision/date labels, and publishes provenance and an SBOM. Publishing uses the GitHub environment **`docker`**, with `DOCKER_TOKEN` as an optional environment secret (a GitHub token with `write:packages`, not a Docker Hub token), and optional `DOCKER_USERNAME` environment variable for its owner. Without that secret, it uses the workflow's automatic `GITHUB_TOKEN` with `packages: write`, as described in [GitHub's GHCR authentication documentation](https://docs.github.com/en/packages/working-with-a-github-packages-registry/working-with-the-container-registry). Set the package visibility to public after its first publication if anonymous pulls are desired.

Build and check locally (requires the reference fixture from `zig build test`):

```bash
docker build -f targets/docker/Dockerfile -t olaf:local .
bash targets/docker/smoke-test.sh olaf:local linux/arm64 "$PWD/dataset/ref" # or linux/amd64
docker buildx build -f targets/docker/Dockerfile --platform linux/amd64,linux/arm64 -t ghcr.io/jorensix/olaf:VERSION --push .
```

## Olaf in the browser

Zig compiles Olaf to a small (about 75KB) WebAssembly module, `targets/wasm/js/olaf.wasm`, without extra tooling. The module runs in an [AudioWorklet](https://developer.mozilla.org/en-US/docs/Web/API/AudioWorklet) which resamples the audio to 16kHz with [libsamplerate-js](https://github.com/aolsenjazz/libsamplerate-js) and reports matches to the page. A prebuilt module is included; to rebuild it and try the demos:

```bash
zig build web                        # writes targets/wasm/js/olaf.wasm
python3 -m http.server               # serve the repository root
open "http://localhost:8000/targets/wasm/basic.html"       # match microphone input
open "http://localhost:8000/targets/wasm/spectrogram.html" # spectrogram with event points
open "http://localhost:8000/targets/wasm/test.html"        # automated test with a query from the test dataset
```

With [just](https://github.com/casey/just) installed, `just demo`, `just spectrogram` and `just test-page` build the module, serve the repository and open the page; `just` lists the other tasks (build, tests, benchmarks).

The spectrogram demo shows what Olaf extracts: its own spectra of the resampled audio, drawn with WebGL, with the event points on the time block and frequency bin they were found in. It plays the microphone, the test query or a local audio file.

### Compare recordings in the fingerprint inspector

```sh
zig build web-inspector
python3 -m http.server 8000 --bind 127.0.0.1 --directory zig-out/inspector
```

Open [the inspector](http://127.0.0.1:8000) in a browser with WebGL2. Drop a reference and one or more excerpts. Change the reference or switch among the five desktop presets from the toolbar. Olaf analyzes the files in WebAssembly in a worker and keeps the audio in the browser.

Drag to pan, scroll to zoom, or use the timeline controls. Click the plot to seek and use Play on a track to hear that source. Cyan points and connections support the displayed match. Hover a point to highlight its counterparts, or click it to pin the highlight. On a focused plot, use the arrow keys to browse visible points, Enter to pin, and Escape to clear.

Matched tracks share reference time. Unaligned tracks show their source times, and the colored bar above a matched spectrum marks the supporting query interval. Robust mode estimates both tempo and pitch factors. The frequency axis always shows the original frequencies, so a pitch shift remains visible. The inspector handles up to eight files, with ten minutes per file and twenty minutes of audio per session.


`node targets/wasm/olaf_wasm_test.mjs` runs the module outside the browser; `zig build test` includes it. Note that the web version does not use a key value store but a list of hashes stored in a header-file (`src/olaf_fp_ref_mem.h`). See below for more info.

## Embedded Olaf

Olaf has been tested on the ESP32 microcontroller. Other, similar microcontrollers might work as well. The embedded version does not use a key value store but a list of hashes stored in a `.h` header file. This header file is the fingerprint index.

The 'index' or header file can be created on a computer to contain fingerprints extracted from audio. To create this header file do the following:

```bash
make mem
olaf to_raw your_audio_file.mp3
bin/olaf_mem store olaf_audio_your_audio_file.raw "arandomidentifier" > your_header_file.h
```

To test and debug this header file, use the `mem` version of Olaf on your computer. The ESP32 version is basically the same as the `mem` version, only the audio comes from microphone input and not from a file.

For debugging there are also two conversion commands: `olaf to_raw [--threads n] audio_files...` converts audio to RAW format (`f32le`, mono, at `target_sample_rate`, 16 kHz by default) in the current directory, and `olaf to_wav [--threads n] audio_files...` converts audio to a single channel wav file next to the input. An existing output is kept (and reported as `SKIPPED`) unless `-f` is given.


## Olaf Usage

On traditional computers, Olaf provides a *command line interface* it can be called using `olaf sub-application [argument...]`. For each task Olaf has to perform, there is a sub-application. There are sub-applications to store fingerprints, to query audio fragments,... . A typical interaction with Olaf could look like this:

![Olaf interaction](./docs/olaf_interaction.svg)

In a more copy-paste friendly way the following demonstrates example use of Olaf. In the example, Olaf is built and the test dataset is downloaded (by `zig build test`), then all audio files in a folder are indexed and a query is matched against them. Finally statistics about the index are printed.

```bash
git clone https://github.com/JorenSix/Olaf
cd Olaf
make && sudo make install
zig build test

#store all audio in a folder and execute a query
olaf store dataset/ref
olaf query dataset/queries/1051039_34s-54s.mp3

#print statistics of the index:
olaf stats
```

Running `olaf` without arguments opens an interactive terminal browser: pick an audio file and press `s` to store it, `m` to match (query) it or `f` for a fragmented query, and `q` to quit; the database statistics are shown next to it. On Linux and macOS, messages from ffmpeg and the core go to `~/.olaf/olaf_tui.log` instead of the screen.

### Store fingerprints

The store command extracts fingerprints from an audio file and stores them in a reference database. The incoming audio is decoded and resampled using `ffmpeg`. `ffmpeg` needs to be installed on your system and available on the path.

```bash
olaf store [-f] [--threads n] [--format <human|csv|json>] audio_item...
olaf store --with-ids audio_item identifier [audio_item identifier ...]
```

Audio items that are already in the index are skipped, so re-running `olaf store` on a folder only indexes new files. This is governed by `skip_duplicates` in the configuration (default `true`).

**-f, --force** stores audio items again even when they are already indexed.

**--threads n** uses multiple threads to extract fingerprints in parallel.

**--format \<human|csv|json>** sets the per-file summary format printed on stderr (default: `human`).

**--with-ids** lets you provide your own identifier for each audio item instead of relying on the automatically generated hash. Items are given as `audio_item identifier` pairs.

The `audio_item` can be:

1. An audio file: `olaf store audio.mp3`, if the audio file contains multiple channels they are mixed to a mono.
2. A video file. The **first audio stream** is extracted from the video container and used as input: `olaf store video.mkv`
3. A folder name: Olaf attempts to **recursively** find all audio files within the folder. It does this with a limited allowlist of known audio file name extensions. `olaf store /home/user/Music`
4. A list file (`.txt`, `.csv` or `.tsv`): one audio item per line, either a file name or `identifier file_name`. The identifier comes first and is separated from the file name by a tab, a comma or spaces; lines starting with `#` are ignored and bad lines are reported and skipped.

The following commands recursively finds all mp3 within the current directory and subsequently stores them in the reference database.

```bash
find . -name "*.mp3" > list.txt
olaf store list.txt
```

A list file can also give each file its own identifier, as with `--with-ids`. The same list works for `olaf query`, `olaf delete`, etc.

```
# identifier,file
173050,/music/a.flac
my-song,/music/b.flac
/music/c.flac
```

Internally each audio stream is given an identifier using a one time [Jenkins Hash](https://en.wikipedia.org/wiki/Jenkins_hash_function) function of its canonical absolute path (symlinks resolved), so the same file gets the same identifier however it is referenced. This identifier is returned when a match is found. A list connecting these identifiers to file names is also stored automatically.

### Query fingerprints

The query command extracts fingerprints and matches them with the database:

```bash
olaf query [--threads n] [--fragmented] [--no-identity-match] [--format <csv|json>] query.opus
```

The query command has several options.

**--threads n** tells Olaf to use multiple threads to query the index. This can significantly speed up matching if multiple cores are available on your system.

**--fragmented** this chops the query into fragments of `fragment_duration_in_seconds` (default 30 seconds) and matches each fragment with the reference database separately. The first fragment is matched and matches are reported, then it goes on with the next fragment and so forth. Each result reports the fragment start as `query_offset`. This is practical if an unsegmented audio file needs to be matched with the reference database.

**--no-identity-match** If the query is present in the index it obviously matches itself. This option prevents identity matches to be reported. This is useful for deduplication.

**--format \<csv|json>** sets the output format (default: `csv`).

To query audio coming from the microphone there is the `olaf microphone` command. It spawns `ffmpeg` to capture the default microphone, streams the audio into the matcher, and prints CSV matches live as they are found.

```bash
olaf microphone
```

The input is captured with `ffmpeg` and configured via the `microphone_input_format` and `microphone_device` settings (see [Configuring Olaf](#configuring-olaf)). The defaults follow the platform: `avfoundation` / `:default` on macOS and `alsa` / `default` on Linux. Any `ffmpeg` input works, see [the `ffmpeg` input devices docs](http://www.ffmpeg.org/ffmpeg-devices.html#Input-Devices); to list the macOS devices:

```bash
ffmpeg -f avfoundation -list_devices true -i ""
```

Results are printed every `print_result_every` seconds (3 by default for live input). Live capture only supports CSV output, and the command is not available on Windows. `olaf query` itself always needs audio files; it does not read standard input.

### Delete fingerprints

Deletion of fingerprints is similar to adding prints:

```bash
olaf delete item.mp3
olaf delete --with-ids item.mp3 identifier
```

Use **--with-ids** to delete by explicit identifier (the same identifier used during `olaf store --with-ids`), given as `audio_item identifier` pairs.

Note that it is currently unclear what the performance implications are when adding and removing many items to the db. In other words: how balanced the B+ tree remains with many leaves removed. To make sure the tree remains balanced it is always an option to clear the database and re-index the audio:

```bash
olaf clear
```

The clear command deletes the database and optionally clears the folder with cached fingerprints. It requests permission before deleting. To force deletion the `-f` flag can be used: `olaf clear -f`.

### Deduplicate a collection

This command finds duplicate audio content in a folder. First each audio file is stored in the reference database. Next each file is used as a query and matched with the reference database. The file should, evidently, match itself but self-matches are ignored, leaving only duplicates.

A duplicate means that audio from the original is found in another file. The start and stop times of the found fragment are reported. If the match reports a start of nearly zero and a duration similar to the duration of the original audio file then a 'full duplicate' is found: it is almost certainly the same exact track. If only a couple of seconds are reported it means that only a couple of seconds of the original audio are found in the duplicate.

```bash
olaf dedup [-f] [--threads n] [--fragmented] [--skip-store] [--format <human|csv|json>] field_recordings/archive
```

**--threads n** tells Olaf to use multiple threads, for both the store and the query step. This can significantly speed up indexing if multiple cores are available on your system.

**--format** sets the format of the store records (on stderr, as with `store`) and of the query results (`csv` for `human`, or `json`). **-f** stores files again that are already indexed.

**--fragmented** this tells Olaf to chop each query into fragments of `fragment_duration_in_seconds` (default 30 seconds) during matching. The first fragment is matched with the reference database and matches are reported, then it goes on with the next fragment and so forth. This is practical for partial matches with the reference database.

**--skip-store** skips the store step. Use this when the index already contains the folder, so dedup only runs the query phase.


### Cache fingerprints and store cached fingerprints

Caching prints can be practical to speed up indexing. Olaf is single threaded mainly for use on embedded platforms. Additionally, the data storage of Olaf only allows one write thread (multiple readers are allowed). However, on more powerful computing machinery it might be of interest to use multiple cores to extract fingerprints. This can speed up indexing significantly.

The way around this is to cache fingerprints to a file with all available cores - or multiple machines - and later store all prints in the index.

```bash
olaf cache [--threads n] *.mp3
olaf store_cached
```

Also a default is the storage place for cached items: `~/.olaf/cache`. The configuration can be found at the top.


### Is this audio indexed?

`olaf has` answers, per file, whether it is in the database. Each file is queried in fragments of `fragment_duration_in_seconds`, as with `query --fragmented`. It is a match when the best match has at least `has_min_match_count` (20) matching fingerprints, or `--threshold n`. Output is one JSON line per file. When the matched identifier is the path of an audio file on this machine, the line includes that file's tags, read with `ffprobe` (no tags if `ffprobe` isn't installed). `--format text` prints one plain line per file instead, without tags.

```bash
olaf has recording.mp3
{"query_path":"/rec/recording.mp3","match":true,"match_count":172,"threshold":20,"fragments_matched":1,"fragments_total":1,
 "reference":{"path":"/music/11266.mp3","match_identifier":488372097,"query_offset":0.000,"reference_start":70.864,"reference_stop":88.232,
              "tags":{"title":"Politik/Affektif - position 3","artist":"SAMi",...}}}
olaf has --format text unknown.mp3
/rec/unknown.mp3: no match (best match_count 0 < 20)
```

`olaf rest has [url] ...` does the same through a REST endpoint, with the same output (see below).

### Database stats

To get statistics on the database use `stats`. It prints information on the b-tree structure backing the storage.

```bash
olaf stats
```

### REST API and load balancer

`olaf rest serve` serves the database over HTTP, on the `rest_listen` address (default `127.0.0.1:8920`). `--listen` overrides it with `host:port` or a port alone, which listens on `127.0.0.1`: `--listen 0.0.0.0:8920` makes the API reachable from other machines. The server keeps its database in a subfolder of `db_folder` named after its address, e.g. `~/.olaf/db/127-0-0-1_8920/`, so servers on one machine never share a database. Set `"rest_append_db_path_with_addr": false` to serve `db_folder` itself, the database that the local `olaf store` fills. Audio goes in the request body, in any format `ffmpeg` can read. Parameters go in the query string and are named like the CLI options:

```bash
olaf rest serve [--listen host:port|port] [-n count] &
curl --data-binary @song.mp3 'localhost:8920/api/store?identifier=song'   # also: &force
curl --data-binary @fragment.mp3 'localhost:8920/api/query'               # also: ?identifier=label&no_identity_match&fragmented
curl localhost:8920/api/stats
curl localhost:8920/api/healthz
```

`olaf rest serve-lb` offers the same API on `rest_lb_listen` (default `127.0.0.1:9920`), but it answers from the `olaf rest serve` instances listed in `rest_lb_backends`. These can run locally or on other machines, each with its own database. A store goes to one backend, chosen at random or, with `"rest_lb_store_strategy": "hash"`, by identifier. With `hash`, storing the same audio again is skipped instead of being indexed twice. A backend that cannot be reached is skipped for stores. Query, stats and health go to all backends at once. `olaf rest serve -n 2` starts two servers in one process, on consecutive ports (8920 and 8921), each with its own database. These are the default `rest_lb_backends`, so the following is a working setup on one machine:

```bash
olaf rest serve -n 2 &     # prints the rest_lb_backends for its instances
olaf rest serve-lb &       # on 127.0.0.1:9920, checks every backend at startup
olaf rest store http://127.0.0.1:9920 --threads 4 songs/*.mp3
```

Backends on other machines are listed the same way:

```json
{ "rest_lb_listen": "0.0.0.0:9920", "rest_lb_backends": ["http://10.0.0.1:8920", "http://10.0.0.2:8920"] }
```

Everything is logged through one chain: `olaf rest serve` as `olaf_rest`, starting with the database it serves, and `olaf rest serve-lb` as `olaf_rest_lb`, starting with a check of every backend. Each answered request is logged with what the databases answered. A backend that fails gets a warning line of its own:

```
info(olaf_rest): database: /home/me/.olaf/db/127-0-0-1_8920/ (db_folder /home/me/.olaf/db/ + 127-0-0-1_8920/, rest_append_db_path_with_addr)
info(olaf_rest): olaf rest serve listening on http://127.0.0.1:8920

info(olaf_rest_lb): 2 backends, store strategy random
info(olaf_rest_lb): backend http://127.0.0.1:8921: ok
warning(olaf_rest_lb): backend http://127.0.0.1:8920: backend unreachable: ConnectionRefused
info(olaf_rest_lb): olaf rest serve-lb listening on http://127.0.0.1:9920
info(olaf_rest_lb): POST /api/store identifier=song.mp3 2.1 MB -> 200 in 364 ms: stored on http://127.0.0.1:8921 (internal_id 2438215205)
info(olaf_rest_lb): POST /api/query 314 KB -> 200 in 99 ms: 1/2 endpoints ok, 39 matches, best song.mp3 (match_count 93) on http://127.0.0.1:8921
warning(olaf_rest_lb): http://127.0.0.1:8920: 502 backend unreachable: ConnectionRefused
```

Every response has the same shape, even when a single database answers. `results` has one entry per database (`endpoint` is `local`, or the backend's URL). `summary` combines them:

- query: all matches, best first, tagged with their endpoint
- stats: totals over all databases
- store: where the audio was stored
- health: `ok`, `degraded` or `down`

```json
{ "ok": true, "endpoint_count": 1, "endpoints_ok": 1,
  "results": [ { "endpoint": "local", "ok": true, "status": 200, "data": { "queries": [ { "query_path": "upload", "matches": [...] } ] } } ],
  "summary": { "match_count": 1, "matches": [ { "endpoint": "local", "match_count": 104, "path": "song", ... } ] } }
```

**Web page.** With `"rest_ui": true` in the configuration, `olaf rest serve` also serves a page at `/ui` (e.g. http://127.0.0.1:8920/ui). Drop an audio file there, or pick one, and the results page lists every match with its match count and shows the verified part in green on the query timeline. It plays the query and the selected match in sync from the start of the query, with a slider that fades from only the query to only the match. All audio is inside the page (MP3, base64), so nothing else is shared, but the page grows with the query length and the number of matches. Clips are cut with ffmpeg from the files the database records, so items stored with an explicit identifier (`--with-ids`, `/api/store`) are listed without audio. The page plays excerpts of the indexed audio to anyone who can reach the port, so it is off by default. It is not available on `olaf rest serve-lb`. The page lives in `targets/cli/ui/` and plugs into the server as an optional extension.

**Live monitoring.** The same `rest_ui` setting enables `/ui_live`. Click **Start monitoring** to recognize microphone audio continuously and automatically play the reference in sync. The page sends rolling WAV windows (up to 15 seconds) via XMLHttpRequest every 2.5 seconds, giving matches from the newest five seconds priority. Reference clips cover five seconds before through 25 seconds after the matched current position, and are replaced with a short crossfade. Capture frame timestamps and a shared AudioContext clock compensate for request and decoding delays. Playback fades after ten seconds without recent confirmation. Both web pages omit matches shorter than 0.75 seconds. Microphone access requires HTTPS or localhost; headphones avoid feeding the reference playback back into the microphone. All live HTML, CSS, JavaScript, and AudioWorklet code lives in `targets/cli/ui/olaf_ui_live.html`.


`olaf rest store`, `olaf rest query` and `olaf rest has` do the same work through a REST endpoint instead of the local database. They take the arguments of `olaf store`, `olaf query` and `olaf has` and print the same records and result rows, so scripts don't need to change. The endpoint is the URL given as the first argument, or else the `olaf rest serve` on `rest_listen` (default `http://127.0.0.1:8920`; a `0.0.0.0` address is reached on `127.0.0.1`). The client talks to that one endpoint. To use several databases, point it at an `olaf rest serve-lb`, which combines their results and returns at most `max_results` matches per query, as one database would.

```bash
olaf rest store http://10.0.0.5:9920 --threads 4 songs/*.mp3
olaf rest query --fragmented recording.mp3        # uses rest_listen
```

A failed endpoint has `error` instead of `data`. A rejected request, such as a missing `identifier`, gets an HTTP 4xx status, no results and a top-level `error`. A server owns its port: when another program already listens on it, `olaf rest serve` stops with "already in use". The API has no authentication, so listen on `0.0.0.0` only on a trusted network. The other `rest_` settings are uploads up to `rest_max_body_mb` (512 MB) and at most `rest_workers` (4) stores or queries processed at the same time.



## Configuring Olaf

Olaf reads its configuration at runtime from a JSON file: `~/.olaf/olaf_config.json`, or else `olaf_config.json` next to the `olaf` executable. Without either file the built-in defaults are used. `targets/cli/olaf_config.example.json` is an annotated starting point and `targets/cli/olaf_config.schema.json` describes every setting, its type, default and bounds (editors can use it for completion and validation). An unknown key is reported as a warning, a value of the wrong type or out of range is an error.

The configuration includes the location of the database and cache folders, the accepted audio file extensions, the amount of fingerprints extracted, matching parameters, ... Changing the fingerprint extraction settings (for example `target_sample_rate`) makes an existing index incompatible with new queries: re-index after such a change.

To print the configuration in use, and which file it came from, use `olaf config`.

The `olaf rest serve` commands use the `rest_` settings described [above](#rest-api-and-load-balancer). The `microphone` command uses two more settings: `microphone_input_format` (the `ffmpeg` input format) and `microphone_device` (the device passed to `ffmpeg -i`). Their defaults depend on the platform: `avfoundation` / `:default` on macOS and `alsa` / `default` on Linux.

## Testing, Evaluating and Benchmarking Olaf

The tests check **whether Olaf works**. The evaluation verifies **how well** Olaf works. The benchmark checks **how fast** Olaf works and how it deals with scalability.

[More details on testing, evaluating and benchmarking Olaf](./support/eval) can be found in the separate page. There information on memory use can be found together with a comparison against Panako.

### Testing Olaf

The first thing this checks is whether Olaf compiles correctly. Afterwards, a small dataset is indexed and some queries are fired. The result of the queries is evaluated for correctness. Also the memory version of Olaf is checked. To run this yourself, with `ffmpeg` and `ffprobe` installed:

```bash
git clone https://github.com/JorenSix/Olaf
cd Olaf
make && sudo make install
zig build test
```

Less interesting are the unit tests, these are mainly of interest for developing Olaf. The unit test can be compiled with `make test` and ran with `./bin/olaf_tests`.

### Evaluating Olaf

In the `eval` folder there is a recognition benchmark which takes a folder as input, indexes a fraction of it and evaluates queries, optionally with several modifications. [SoX](https://sox.sourceforge.net/) needs to be available on the system for the distortions to work.

```bash
python3 support/eval/olaf_recognition_benchmark.py /folder/with/music
```

### Benchmarking Olaf

With the script a folder of audio files is stored and it is registered how long it takes to store 64, 128, 256, 512,... files. If run with the [FMA full](https://github.com/mdeff/fma) dataset a total of more than 200 days of audio are stored at a rate of just under 2000 times real-time with a 96 CPU-core system. An interpretation of the graph is that indexing remains linear on larger datasets. At every doubling of the database the [query performance](./support/eval/olaf_benchmark/olaf_benchmark_query.svg) is also checked. Run the benchmark yourself:

```bash
python3 support/eval/olaf_benchmark/olaf_benchmark.py /folder/with/music
```

![Olaf indexing](./support/eval/olaf_benchmark/olaf_benchmark.svg)

## Contribute to Olaf

There are several ways to contribute to Olaf. The first is to use Olaf and report issues or feature requests using the Github Issue tracker. Bug reports are greatly appreciated, but keep in mind the note below on responsiveness.

Another way to contribute is to dive into the code, fork and improve Olaf yourself. Merge requests with additional documentation, bug fixes or new features will be handled and end up in the main branch if correctness, maintainability and simplicity are kept in check. However, keep in mind the note below:

My time to spend on Olaf is limited and goes in activity bursts. If an issue is raised it might take a couple of months before I am able to spend time on it during the next burst of activity. A period of relative silence does not mean your feedback / pull request is not greatly valued!

## Olaf documentation

GitHub Actions builds the [Olaf API documentation](https://jorensix.github.io/Olaf/) from `main` with [Doxygen](https://www.doxygen.nl/). To preview it locally, run `python3 docs/update_docs.py` and open `docs/api/html/index.html`.

## Limitations of Olaf

* ~~Currently a complete audio file is read in memory in order to process it. While the algorithm allows streaming, the current implementation does not allow to store incoming streams.~~ Now you can choose whether to compile in the single or stream reader: choose either `olaf_reader_single.c` or `olaf_reader_stream.c`, which is a bit slower.
* Only one write process: LMDB limits the number of processes that can write to the key-value store to a single process. Attempting to write to the key-value store while an other write-process is busy should put the process automatically in a wait state untile the write lock is released (by the other process). Reading can be done frome multiple processes at the same time.
* Audio decoding is done externally. The core of Olaf does fingerprinting. ffmpeg or similar audio decoding software is required to decode and resample various audio formats.
* ~~Removing items from the reference database is currently not supported. The underlying database does support deletion of items so it should be relatively easy to add this functionality.~~
* Performance implications when removing many items from the database are currently unclear. In other words: how balanced does the B+tree remain when removing many leaves.
* ~~Olaf is single threaded. The main reasons are simplicity and limitations of embedded platforms. The single threaded design keeps the code simple. On embedded platforms with single core CPU's multithreading makes no sense. On traditional computers there might be a performance gain by implementing multi-threading. However, the time spent on decoding audio and storing fingerprints is much larger than analysis/extraction so the gain might be limited. As an work-around multiple processes can be used simultaniously to query the database.~~
* For the classic FFT algorithm, the limitation of the number of tracks that can be indexed and queried on a single computer is not known. Olaf has been used to index and query the [fma_full dataset](https://github.com/mdeff/fma). This dataset contains 100 000 tracks totaling more than 340 days of audio. The dataset, around 800GB of mp3s, were indexed in a 15GB database and query speed remained at a respectable 80 times realtime: it only takes a single second to query 80 seconds of audio. With the datastructure having logaritmic complexity the limit of the number of songs per pc might be a couple of times higher.

## Further Reading

Some relevant reading material about (landmark based) acoustic fingerprinting. The order gives an idea of relevance to the Olaf project.

1. Wang, Avery L. **An Industrial-Strength Audio Search Algorithm** (2003)
2. Six, Joren and Leman, Marc **[Panako - A Scalable Acoustic Fingerprinting System Handling Time-Scale and Pitch Modification](http://www.terasoft.com.tw/conf/ismir2014/proceedings/T048_122_Paper.pdf)** (2014)
3. Cano, Pedro and Batlle, Eloi and Kalker, Ton and Haitsma, Jaap **A Review of Audio Fingerprinting** (2005)
4. Arzt, Andreas and Bock, Sebastian and Widmer, Gerhard **Fast Identification of Piece and Score Position via Symbolic Fingerprinting** (2012)
5. Fenet, Sebastien and Richard, Gael and Grenier, Yves **A Scalable Audio Fingerprint Method with Robustness to Pitch-Shifting** (2011)
6. Ellis, Dan and Whitman, Brian and Porter, Alastair **Echoprint - An Open Music Identification Service** (2011)
7. Sonnleitner, Reinhard and Widmer, Gerhard **Quad-based Audio Fingerprinting Robust To Time And Frequency Scaling** (2014)
8. Sonnleitner, Reinhard and Widmer, Gerhard **[Robust Quad-Based Audio Fingerprinting](http://dx.doi.org/10.1109/TASLP.2015.2509248)** (2015)

The programming style of Olaf attempts to use an OOP inspired way to organize code and divide responsibilities and interfaces. For more information see on this style consult this document about [OOP in C](https://www.state-machine.com/doc/AN_OOP_in_C.pdf). Also of interest is the [Modern C book by Jens Gustedt](https://modernc.gforge.inria.fr/).

## Credits

Olaf vendors [gbr](src/gbr/UPSTREAM.md), Joren Six’s ANSI C port of the original C++ Gaborator library by Andreas Gustafsson. [Gaborator](https://gaborator.com/) · [Vendored license and attribution](src/gbr/NOTICE)

* [PFFFT](https://github.com/bungee-audio-stretch/pffft/tree/67a4a6a113179ab4ac398298f46fce8dd60498dc), a BSD-licensed FFT library by [Julien Pommier](https://github.com/julienpommier) and contributors. Olaf vendors revision `67a4a6a` from [Bungee Audio](https://github.com/bungee-audio-stretch)'s mirror and retains two allocation checks in `pffft_new_setup`.
* [LMDB](https://symas.com/lmdb/) [Lightning Memory-Mapped Database](https://en.wikipedia.org/wiki/Lightning_Memory-Mapped_Database), a fast key value store with a permissive software license (the OpenLDAP Public License) by Howard Chu.
* [Hash table](https://github.com/fragglet/c-algorithms) and dequeue by Simon Howard, ISC lisence
* [libsamplerate-js](https://github.com/aolsenjazz/libsamplerate-js) the browser based version of Olaf uses a WASM build of an audio resampling library [SRC](http://www.mega-nerd.com/SRC/) which is BSD licensed. `libsamplerate-js` is MIT licensed.

Olaf by Joren Six at IPEM, Ghent University.
# AGENTS.md

This file provides guidance to AI coding assistants when working with code in this repository.

## Project Overview

Olaf (Overly Lightweight Acoustic Fingerprinting) is an acoustic fingerprinting system designed to run efficiently on embedded platforms, traditional computers, and in web browsers via WebAssembly. The project extracts audio fingerprints and stores/matches them against a database for content-based audio search.

### Key Design Constraints
- **Portable C11**: Core implementation in C11 for embedded compatibility
- **Memory efficiency**: Designed for 32-bit ARM platforms (ESP32, Teensy, Arduino)
- **Multi-target**: Supports embedded (memory DB), desktop (LMDB), and web (WASM)
- **Patent awareness**: Implementation is primarily for learning; be aware of US7627477 B2 and US6990453

## Build System

The project uses **two build systems**. A `justfile` offers shortcuts on top of them (`just` lists the recipes, e.g. `just test`, `just spectrogram`).

### 1. Makefile (Traditional)
```bash
make                    # Build default version with LMDB
make install            # Install to /usr/local/bin
make mem                # Build memory-only version (for embedded/testing)
make web                # Build the browser WebAssembly module (zig build web)
make lib                # Build shared library (libolaf.so) for Python wrapper
make test               # Build and run the C unit tests
make clean              # Clean build artifacts
```

### 2. Zig Build (Modern, Cross-Platform)
```bash
zig build                            # Build CLI version with LMDB
zig build -Dcore=true                # Build core C library only
zig build -Doptimize=small   # Optimized build
zig build run -- [args]              # Build and run with arguments
zig build -Dtarget=x86_64-windows-gnu  # Cross-compile for Windows
zig build web                        # Build the browser module into targets/wasm/js/olaf.wasm
```

**When modifying build logic**: The Zig build is the modern approach and should be preferred for new features.

## Code Architecture

### Core Processing Pipeline

```
Audio Input → Reader → Stream Processor → EP Extractor → FP Extractor → DB Writer/Matcher
                ↓
              FFT (PFFFT)
                ↓
        Max Filter (Peak Detection)
                ↓
            Event Points
                ↓
           Fingerprints
```

1. **Reader** (`olaf_reader_stream.c`): Streams audio data in blocks (default 1024 samples @ 16kHz)
2. **Stream Processor** (`olaf_stream_processor.c`): Coordinates FFT and processing pipeline
3. **FFT** (`pffft.c`): Fast Fourier Transform to convert to frequency domain
4. **EP Extractor** (`olaf_ep_extractor.c`): Extracts Event Points from spectral peaks using perceptual max filtering (`olaf_max_filter_perceptual_van_herk.c`)
5. **FP Extractor** (`olaf_fp_extractor.c`): Combines 2-3 Event Points into fingerprint hashes with time/frequency deltas
6. **Writers/Matcher**: Store fingerprints or find temporal alignment matches against database

### Database Implementations (Three-Tier Architecture)

Three implementations exist depending on target platform:

- **LMDB** (`olaf_db.c`): B+-tree key-value store for desktop (production)
  - Uses Lightning Memory-Mapped Database for persistent storage
  - Supports multiple concurrent readers, single writer
  - Stores fingerprint hashes as keys with (audio_id, timestamp) as values

- **Memory** (`olaf_db_mem.c`): In-memory array for embedded/testing
  - Fingerprints stored in static arrays or header files
  - No persistent storage, loaded at compile time or initialization
  - Used for ESP32 and similar microcontrollers with limited resources

- **WASM** (`olaf_wasm.c`): Similar to memory version, runs in browsers
  - Built with `zig build web` as a WASI reactor (`targets/wasm/js/olaf.wasm`); it exports `olaf_fingerprint_match` and imports the match callback from JavaScript
  - `targets/wasm/js/olaf_wasm.js` loads it (shared by the AudioWorklet `olaf_processor.js` and the node test `targets/wasm/olaf_wasm_test.mjs`); `targets/wasm/js/olaf.js` creates the worklet node. Demos: `targets/wasm/basic.html` (matching), `targets/wasm/spectrogram.html` (WebGL spectrogram of Olaf's own spectra with event points, `targets/wasm/js/olaf_spectrogram.js`), `targets/wasm/test.html` (automated)
  - Integrates with Web Audio API for microphone/file input
  - Fingerprints pre-compiled into WASM module

### CLI Interface (Zig)

The CLI is implemented in Zig (`targets/cli/olaf_cli.zig`) and calls the public C core API directly (no C glue code; `src/` is never modified by the CLI):

- `olaf_cli_core.zig`: imports the C bindings generated from `targets/cli/olaf_bindings.h`; maps the CLI config to `Olaf_Config` (one field table)
- `olaf_cli_session.zig`: the single runner/stream-processor lifecycle (`Session.run`), the store/query/delete/cache operations, the Zig result callback, and read-only DB access (`ReadDb`)
- `olaf_cli_output.zig`: every printed record (store summaries, skip records, query CSV rows and JSON) and the CSV/JSON escaping
- `olaf_cli_threading.zig`: `forEachParallel` (the one executor for all per-file work), `TempRaw` (temp raw audio via ffmpeg) and `fragments`
- Command structure: Modular commands in `targets/cli/olaf_cli_commands/`; each exports a `CommandInfo` struct and `execute` function
- Configuration: JSON-based (`olaf_config.json`), checked in home dir first; loaded and printed by reflection over the `Config` struct
- REST API: `targets/cli/rest/` is a separate Zig module (`olaf_rest`, std only: HTTP server, parameters, response envelope, load balancer `LbBackend`) imported by the CLI; `targets/cli/olaf_cli_rest_backend.zig` implements its `Backend` interface on the session layer, and the `olaf rest` command group (`olaf_cli_cmd_rest.zig` with the subcommands `serve`, `serve-lb`, `store`, `query` in `olaf_cli_cmd_rest_*.zig`, the clients in `targets/cli/olaf_cli_rest_client.zig`) uses it. Keep `targets/cli/rest/` free of CLI and core imports
- Web UI (optional extra): `targets/cli/ui/olaf_ui.zig` with its two self-contained pages `olaf_ui_upload.html` and `olaf_ui_results.html` (inline CSS/JS; the results page gets its data, including base64 MP3 clips cut by ffmpeg, through a placeholder). It plugs into `olaf rest serve` as a `rest.server.Extension` when `rest_ui` is true and imports only std and `olaf_rest`; keep UI code in `targets/cli/ui/`

### Python Wrapper (CFFI)

Located in `targets/python-wrapper/`, provides high-level Python API using CFFI:

**Setup**:
```bash
make lib                                     # Build libolaf.so
pip install ./targets/python-wrapper                  # or: uv sync --project targets/python-wrapper
python targets/python-wrapper/setup.py              # Build CFFI wrapper
export LD_LIBRARY_PATH=$(pwd)/bin           # Set library path
```

**Commands**:
- `STORE`: Index audio file or numpy array
- `QUERY`: Find matches, returns dictionary with match details
- `EXTRACT_EVENT_POINTS`: Returns time/frequency pairs (debugging)
- `EXTRACT_FINGERPRINTS`: Returns fingerprint hashes with metadata
- `EXTRACT_MAGNITUDES`: Returns magnitude spectrum (visualization)

Accepts filenames or numpy arrays (mono audio @ 16kHz sample rate).

### Configuration System

**Core configuration** (`src/olaf_config.c/.h`): Algorithm parameters that affect fingerprint compatibility
- Audio parameters: sample rate (16kHz), block size (1024), step size (128)
- Event point extraction: filter sizes, minimum magnitude thresholds, max EPs per block
- Fingerprint generation: time/frequency distance ranges, number of EPs per FP (2-3)
- Matching parameters: search range, minimum match counts, temporal alignment thresholds
- **Important**: Changes to these make existing databases incompatible with new queries
- Multiple preset configs: `olaf_config_default()`, `olaf_config_esp_32()`, `olaf_config_mem()`, `olaf_config_test()`

**Runtime config** (Zig CLI): Operational settings in `olaf_config.json` (annotated example: `targets/cli/olaf_config.example.json`, schema: `targets/cli/olaf_config.schema.json`)
- Database/cache paths (default: `~/.olaf/db/`, `~/.olaf/cache/`)
- Audio file extensions allowlist
- Query fragmentation settings
- File checked in order: `~/.olaf/olaf_config.json`, then `olaf_config.json` next to the executable; unknown keys are warned about, wrongly typed values are an error
- Use `olaf config` command to view current configuration

## Testing

### Zig Tests (Recommended - No Ruby Required)
```bash
zig build test              # Run all Zig unit tests
```

The Zig test suite (`build.zig` test step) runs:
- `support/test/olaf_unit_tests.zig`: C core components (config, deque, reader)
- `support/test/olaf_functional_tests.zig`: the real `olaf` binary in an isolated HOME, one test per command/behaviour, via a `Fixture` helper; plus the output snapshot `support/test/golden/output_snapshot.txt` (skipped outside the environment it was generated in; regenerate with `OLAF_UPDATE_GOLDEN=1 zig build test`)
- `targets/cli/olaf_cli_session.zig`, `targets/cli/olaf_cli_threading.zig` (and the modules they import): unit tests of the CLI layer, e.g. config/schema consistency and store equivalence
- `support/test/dataset_download.zig`: downloads the test dataset
- the functional tests also run the browser module (built by the `web` step) in node via `targets/wasm/olaf_wasm_test.mjs`

Tests automatically skip when dependencies (ffmpeg, node, test files) are unavailable.

### C Unit Tests
```bash
make test                   # Build C unit tests
./bin/olaf_tests            # Run C unit tests
```

Legacy C tests in `support/test/olaf_tests.c` test deque, max filter, and reader components.

### Evaluation & Benchmarking
```bash
# Recognition benchmark (indexes a fraction, queries random cuts; requires
# ffmpeg/ffprobe, optionally SoX for distortions). The test dataset is
# downloaded automatically by `zig build test`.
python3 support/eval/olaf_recognition_benchmark.py /folder/with/music

# Benchmark indexing and query throughput (requires only olaf + ffmpeg)
python3 support/eval/olaf_benchmark/olaf_benchmark.py /folder/with/music
```

### Remaining Ruby (to be ported in later iterations)
A small tail of Ruby remains in `support/eval/` and still requires a Ruby interpreter:
```bash
# Olaf vs Panako timing comparison (requires panako installed)
ruby support/eval/olaf_vs_panako.rb /folder/with/music

# Query memory profiler (requires `make mem` build + macOS /usr/bin/time -l)
ruby support/eval/olaf_memory_use.rb /folder/with/music
```

CSV result-line utilities (sort/filter/merge/check) have been ported to Python:
```bash
cat result_output.csv | python3 support/eval/olaf_result_utils.py sort
```

## Development Notes

### When Adding New Commands

1. Create new file in `targets/cli/olaf_cli_commands/olaf_cli_cmd_[name].zig`
2. Export `CommandInfo` struct with name, description (plain prose), help (the usage synopsis), options (`types.Option` name/text pairs for the help table), flags and needs_audio_files; `olaf help` wraps it all to the terminal width (`targets/cli/olaf_cli_help.zig`)
3. Implement `execute(allocator: std.mem.Allocator, args: *types.Args) !void`
4. Register in `targets/cli/olaf_cli.zig` commands array

### When Modifying Core Algorithm

- **Always rebuild completely**: `make clean && make` or `zig build`
- Algorithm changes in `src/` may require database re-indexing
- Test both desktop (LMDB) and memory versions if changing core processing
- Update configuration in `olaf_config.c` if adding new parameters

### Embedded Development

For targets/ESP32/embedded targets:
1. Build memory version: `make mem`
2. Generate header file index:
   ```bash
   olaf to_raw audio.mp3
   bin/olaf_mem store olaf_audio_audio.raw "identifier" > fingerprints.h
   ```
3. Include header in ESP32 project

### Cross-Compilation

Zig makes cross-compilation trivial:
- Windows: `zig build -Dtarget=x86_64-windows-gnu -Doptimize=small`
- Linux: `zig build -Dtarget=x86_64-linux-gnu`
- macOS ARM: `zig build -Dtarget=aarch64-macos.11.0.0-none`
- macOS x86: `zig build -Dtarget=x86_64-macos-gnu`
- WebAssembly (browser module): `zig build web` (or `-Dtarget=wasm32-wasi-musl`)


### Docker

Build and run in Docker container (Alpine Linux based):
```bash
docker build -f targets/docker/Dockerfile -t olaf:1.0 .
docker run --rm -v olaf-data:/data -v "$PWD:/music:ro" olaf:1.0 store /music/audio.mp3

# Or with docker compose
docker compose -f targets/docker/compose.yml run --rm olaf store /music/dataset/ref
docker compose -f targets/docker/compose.yml run --rm olaf query /music/dataset/queries
```

## Common Patterns

### OOP-Style C
The C code uses OOP-inspired patterns:
- Structs with constructor/destructor: `olaf_*_new()` / `olaf_*_destroy()`
- Function pointers for polymorphism (see database interface)
- Opaque pointers in headers, implementation in .c files

### Memory Management
- C core: Manual malloc/free, caller responsible for cleanup
- Zig CLI: Arena allocators, GPA with defer statements
- Always pair `_new()` with `_destroy()` calls

### Threading
- Core C library is single-threaded (embedded compatibility)
- Zig CLI implements multi-threading for query/store commands
- Use `--threads n` flag for parallel processing on desktop

## Important Files

**Core Algorithm**:
- `src/olaf_config.c/h`: Algorithm configuration and presets
- `src/olaf_runner.c/h`: Main execution coordinator
- `src/olaf_stream_processor.c/h`: Audio processing pipeline coordination
- `src/olaf_ep_extractor.c/h`: Event point extraction from spectral peaks
- `src/olaf_fp_extractor.c/h`: Fingerprint generation logic
- `src/olaf_fp_matcher.c/h`: Temporal alignment matching algorithm

**Database Implementations**:
- `src/olaf_db.c/h`: LMDB database for desktop
- `src/olaf_db_mem.c`: Memory database for embedded
- `src/mdb.c`, `src/midl.c`: LMDB implementation (embedded)

**CLI and Wrappers**:
- `targets/cli/olaf_cli.zig`: Main CLI entry point
- `targets/cli/olaf_cli_session.zig`, `targets/cli/olaf_cli_core.zig`: Zig layer over the C core
- `targets/cli/rest/olaf_rest.zig`: REST API server and load balancer (`olaf rest serve`, `olaf rest serve-lb`)
- `targets/python-wrapper/olaf.py`: Python CFFI wrapper
- `targets/python-wrapper/setup.py`: CFFI build script

**Build System**:
- `build.zig`: Zig build configuration (preferred for new features)
- `Makefile`: Traditional build system

## External Dependencies

- **LMDB**: Embedded in `src/mdb.c`, `src/midl.c` (OpenLDAP Public License)
- **PFFFT**: Fast FFT library in `src/pffft.c` (BSD license)
- **Hash table/queue**: Simon Howard's c-algorithms in `src/hash-table.c`, `src/queue.c` (ISC license)
- **ffmpeg**: External tool for audio decode/resample (not linked, invoked as subprocess)
- **Python 3**: For evaluation/benchmark scripts (stdlib only, desktop only)
- **Ruby**: Only for the remaining un-ported eval scripts (`olaf_vs_panako.rb`, `olaf_memory_use.rb`); being phased out
- **libsamplerate-js**: Audio resampling for browser version (MIT/BSD license), vendored as `targets/wasm/js/libsamplerate.worklet.js`
- **Node.js**: Optional, runs the browser module test (`targets/wasm/olaf_wasm_test.mjs`)

## Patent Notice

Be aware of patents US7627477 B2 and US6990453 covering acoustic fingerprinting techniques. Olaf's primary purpose is educational and as a learning platform. Consult intellectual property specialists before production use in regions where these patents apply.

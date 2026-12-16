# DSP acceleration experiments

These are standalone host experiments for Olaf 4.1. No backend is linked into
normal builds. Run commands from the repository root with Python 3.11,
NumPy, a C11 compiler, Zig 0.17.1 and FFmpeg. Use an empty scratch directory
per experiment. On Apple Silicon select a Python installation with MLX
including its C++ headers, dynamic library and Metal library. The M3 Pro
run used MLX 0.29.3. GPU access must be available to the process.

## Reproduce

Use the [digital fixture](../README.md#seeded-fft-regression-baseline)
directory containing manifest.json. Supply the physical captures.json files
in a consistent order, or omit --captures to skip OTA.

```sh
work=$(mktemp -d)
p=support/eval/acceleration
cache=/path/to/fft-v1-42-fixture
python3 "$p/build.py" "$work"
python3 "$p/run.py" "$work" "$cache" --captures /path/to/session/captures.json
python3 "$p/run.py" "$work" "$cache" --pairs --captures /path/to/session/captures.json
python3 "$p/profile.py" "$work" "$cache"
python3 -m unittest support.eval.acceleration.test_backends
zig build -Doptimize=ReleaseFast
python3 -m support.eval.acceleration.cli --cache "$cache" --binary zig-out/bin/olaf --out "$work"
python3 -m support.eval.acceleration.trial "$work" "$cache"
python3 "$p/report.py" "$work" zig-out/acceleration
```

On Linux the build and replay default to the four CPU variants. For a Mac
without MLX pass `--backends stock direct early wide vdsp` to both build
and replay. The report includes all completed JSON files in the work
directory. Run measurements sequentially on an idle machine for comparisons.

For a separate NAS trial use an SSH host with FFmpeg, Python 3 and a
read-only collection manifest. Each JSONL row is an array whose first
element is the absolute MP3 path. Set `SSH_HOST` to the host and
`REMOTE_MANIFEST` to the manifest path on that host before running this
optional step ahead of `report.py`.

```sh
python3 "$p/nas.py" "$work" zig-out/bin/olaf "$SSH_HOST" "$REMOTE_MANIFEST" --count 1000 --seed 42
```

The relay remuxes up to 20 seconds per recording. A batch of 32 compressed
excerpts is staged locally. The CLI writes a fresh local index across batches
and a separate pipe decode supplies PCM to the CPU tests. Transfer wait
includes staging and can overlap remote reads. Wall time includes all trials.
This measures an SSH relay, not direct SMB performance. The content digest
identifies the remuxed input. FFmpeg may recover damaged frames and print
diagnostics. An empty decode, missing store or failed command aborts the run.

## Interpreting results

- The stock control uses the real spectral frontend with its original
  priming and EOF rules. The harness copies output into a common buffer and
  times the control at one frame per call. This overhead particularly affects
  comparisons with large batches. The CLI trial is the end-to-end check.
- Direct uses the same PFFFT on overlapping PCM views. Early also short-circuits
  the time filter on finite powers. Wide adds a frequency-axis maximum filter
  using two overlapping 64-bin ranges. It uses extra stack space. These two
  detectors implement the power-only benchmark path and omit the visualization
  copy. They are unsuitable for direct use in the inspector.
- vDSP batches real FFTs and corrects power scaling. MLX forms overlapping
  views, computes a real FFT and power on the GPU and synchronizes before
  reading back 512 bins. Both pack Nyquist with DC. GPU execution includes
  input and output handling. MLX runtime allocations are managed by MLX.
- The harness expects native float32 PCM at 16 kHz, at most ten minutes per
  record. Framing uses 768 leading zeros and a final partial or zero hop.
  Timers exclude PCM staging, IPC and setup. RSS is a process high-water
  mark including test buffers and retained allocations. It is not device
  memory or per-stream storage. Peak and hash comparisons are byte exact
  across every ordered (value, timestamp) pair. Changed ordinals are zero-based
  within each cohort. Only selected batches receive full-corpus checks.
- Batch selection uses one warmup and five timed runs on the first reference.
  Corpus results are aggregate wall times from one pass. Profile timers
  measure six passes separately, including their own overhead. Peak work
  excludes frequency filtering. Remaining time includes stream handling and
  event collection. A stock CLI sweep measures all presets and worker counts.
- The trial builds two disposable CLI trees and swaps just the peak filters
  in one. Both retain the stock frontend, Zig worker scheduling and LMDB.
  Alternate order for five rounds on 100 references. Round one compares
  1,000 queries, later rounds the first 100. Compare paired throughput,
  never pool raw times of different-sized workloads. Decision differences
  include changed query print counts. Compare those alongside the stricter
  ordered replay checks. No alternative gets a compatibility exemption.

## Desktop decoder experiment

The [native decoder](../../../targets/cli/vendored/ffmpeg/README.md) provides
the built-in audio path and an optional Node comparison with ffmpeg.audio.wasm.
Put an unmodified Olaf 4.1 CLI in `$work/control/bin/olaf`, with FFmpeg 9.1 on PATH. Reuse that directory
for the stock replay harness and point `cache` at the existing seeded WAV cache.

```sh
p=support/eval/acceleration
python3 "$p/build.py" "$work" --backends stock
zig build -Doptimize=fast --prefix "$work/native"
zig build check-ffmpeg --prefix "$work/native"
python3 "$p/decoder.py" "$work/native/bin" "$work/stock" dataset/ref/*.mp3 \
    --wasm ../ffmpeg.audio.wasm/dist/decode/decode.js > "$work/mp3.json"
python3 "$p/decoder_store.py" "$work" dataset/ref/*.mp3 > "$work/store.json"
python3 -m support.eval.acceleration.trial "$work/wav" "$cache" \
    --binaries "$work/control/bin/olaf" "$work/native/bin/olaf" --repeats 3 --workers 5
```

The optional WASM comparison reuses one decoder per batch in Node. The CLI
control invokes one FFmpeg process per file. The native PCM test uses a single
process for the batch. All three write PCM to a null sink for timing. The
three mismatch counts are files with different PCM, ordered FFT triplets and
ordered FFT pairs respectively, including timestamps. Limit each input to
ten minutes. The store test uses five paired runs with fresh indexes and
checks per-file counts and durations. For the seeded CLI trial, use different
output directories per worker count. Set `--queries 100` for a shorter sweep.

### FFmpeg 9.1 comparison on macOS ARM64

The December 2026 run compared the 4.1 CLI and built-in decoder with five
workers and fresh databases. Times are elapsed seconds on one machine.
The seeded WAV trial ran once. MP3 results are median paired speedups over
five alternating runs and include database writes.

| Workload | Control | Built-in | Speedup |
| --- | ---: | ---: | ---: |
| 100 WAV references, store | 6.36 | 2.20 | 2.90× |
| 1,000 WAV queries | 7.93 | 1.46 | 5.45× |
| 100 MP3 excerpts, store | 1.85 | 1.05 | 1.76× |
| 10 full MP3 references, store | 0.90 | 0.60 | 1.50× |

The seeded trial produced 305,589 fingerprints in each index and zero
changed query classifications. A separate 135-file comparison included
those MP3 inputs, 15 transcodes and 10 physical captures. All ordered FFT
pair and triplet hashes and times matched. PCM differed for three Opus
transcodes. The ten physical queries against an index built by 4.1 returned
identical CSV rows and classified eight positives and two negatives correctly.
Repeat these checks on other platforms before claiming cross-platform parity.

# Olaf - Evaluation & Benchmarking

The tests check **whether Olaf works**. The evaluation verifies **how well** Olaf works. The benchmark checks **how fast** Olaf works and how it deals with scalability and resources. There are a few evaluation and benchmarking scripts available for Olaf. This text describes each script.

See the [FFT triplet experiments](triplets/README.md) for peak caching, parameter sweeps, physical playback and scaling.

See the [DSP benchmark](acceleration/README.md) to compare PFFFT, vectorized peak filters, Accelerate and MLX against the same ordered fingerprint streams.

## Seeded FFT regression baseline

Use [fft_baseline.py](fft_baseline.py) to compare hash, peak detector or matcher changes against the same queries. It requires Python 3.10+, FFmpeg with the libmp3lame encoder and the standalone `rubberband` command. Use a release build for the evaluation. The input folder is read-only. Keep the local cache and JSON report outside it.

```sh
zig build -Doptimize=fast
music=/path/to/music
cache="$HOME/.cache/olaf-eval"
python3 -B support/eval/fft_baseline.py "$music" --seed 42 \
  --cache-dir "$cache" --output /tmp/olaf-before.json

# After rebuilding Olaf, replay exactly the same audio against a fresh database.
python3 -B support/eval/fft_baseline.py "$music" --seed 42 \
  --cache-dir "$cache" --evaluate-only --compare /tmp/olaf-before.json \
  --output /tmp/olaf-after.json
```

The default run selects 100 references and 25 held-out recordings. The sampler sorts and shuffles files and interleaves folders at the first two levels. It ignores hidden files and symlinks, skips failed decodes, digital silence and recordings shorter than eight seconds, and removes exact duplicates of the normalized WAVs. Different masters of the same recording can still overlap. Use a curated folder if this matters. Each recording contributes up to its first 120 seconds of mono 16 kHz audio.

Each work supplies eight different queries. Each of the ten conditions gets 80 indexed queries and 20 held-out queries. Short clips last 3–5 seconds, other excerpts 6–16 seconds before transformation. The reported `start_sample` and `seconds` describe the original cut. The `strength` field uses these units.

| Condition | Strength |
| --- | --- |
| Clean, short | Unmodified |
| MP3 | 32, 64 or 96 kb/s |
| Noise, simulated acoustic playback | Signal-to-noise ratio in dB. Playback also includes filtering and echoes. |
| High-pass, low-pass | Cutoff in Hz |
| Speed, tempo, pitch | Factor from 0.97 to 1.03. Speed changes both tempo and pitch. Rubber Band varies them independently. |

Every run creates an isolated HOME and indexes the references again. The cache stores private audio and a manifest, never recognition decisions. Allow about 1 GiB locally for the defaults. The seed determines sampling, the split, excerpt offsets, distortion parameters and each noise stream. The cache key includes the resolved folder, seed, counts and fixture version. A matching cache freezes the selection even when the input folder changes. Use a new cache directory to resample a changed library. `--evaluate-only` requires the existing fixture and verifies every checksum. `--compare` rejects different fixtures and prints transitions such as `tp -> fn`. A changed encoder or audio tool can change generated samples.

Use `--binary` to select an executable, `--preset olaf-lite` for FFT pairs, or `--workers` to bound parallelism. A small smoke run can use `--references 4 --queries 40` with five tracks. Run `python3 -B support/eval/test_fft_baseline.py` for the deterministic tests.

### Reading the results

The [committed report](fft_baseline.json) uses the default `olaf` triplets with same-bin power, finer low-anchor gaps, adaptive 1/2/4 lookup and a 2,500-hit limit, seed 42, and a private music library. Only anonymous work IDs, query parameters, checksums and derived metrics are published. To benchmark a different library, first make your own before report.

| Indexed queries | Held-out queries | TP | TN | FP | FN |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 800 | 200 | 696 | 200 | 0 | 104 |

The highest-vote result must identify the indexed work and locate its start within 64 ms, following the [robustness scorer](robustness/metrics.py). Of the 104 misses, 56 had no match and 48 found the right work at the wrong offset. This gives **87% localized recall** and **93% recording recall**. The false positive rate is the fraction of held-out queries with any accepted match, **0%**. Each query contributes to exactly one of TP, TN, FP and FN. Failed commands abort the run.

Compare `summary`, `conditions` and individual `results` alongside `indexed_fingerprints` and `query_fingerprints`. Counts expose changes in index and lookup volume. This small corpus measures recognition at a fixed size. Use the scaling benchmark below to measure latency as the index grows.

## Benchmark index size - **how fast** does Olaf run?

The benchmark script stores a large amount of audio in an index and keeps the time it takes to store the audio. Each time the size of the index is doubled a number of queries run to check the time it takes to query the index.

With the script a folder of audio files is stored and it is registered how long it takes to store 64, 128, 256, 512,... files. If run with the [FMA full](https://github.com/mdeff/fma) dataset a total of more than 200 days of audio are stored at a rate of just under 2000 times real-time with a 96 CPU-core system. An interpretation of the graph is that indexing remains linear on larger datasets. At every doubling of the database the [query performance](./olaf_benchmark/olaf_benchmark_query.svg) is also checked. Run the benchmark yourself (requires only `olaf` and `ffmpeg`, no third-party Python packages; it builds its index in a temporary HOME, never in your `~/.olaf`):

```bash
python3 support/eval/olaf_benchmark/olaf_benchmark.py /folder/with/music
```

The absolute values might differ significantly from one machine to another and are not that relevant. The fact that store speed and query speed do not halve each time the index size doubles is relevant: this shows that the system is scalable. This relatively limited effect of index size is expected to be similar on all machines.

<div align="center">
<img src="./olaf_benchmark/olaf_benchmark.svg" alt="Benchmark results for Olaf" />
<br>
<small><strong>Fig.</strong> This reports the time it takes to store 200 days of audio (or reference 10^7 is about 100 days of audio) The log-log linear relation means that the speed of storing audio is not slower for larger database.</small>
</div>

<div align="center">
<img src="./olaf_benchmark/olaf_benchmark_query.svg" alt="Benchmark results for Olaf" />
<br>
<small><strong>Fig.</strong> This reports the time it takes to query audio. Each time the same audio is queried. This shows that a query goes slower when the index is larger but, crucially, the slowdown is not proportional to the increase in index size: this indicates a level of scalability.</small>
</div>

## Evaluating Olaf - **how well** does Olaf recognize audio?

The recognition benchmark takes a folder of media files, indexes a fixed fraction of them (80% by default) and then cuts random short audio segments (5-10s) with `ffmpeg` and checks whether Olaf finds them back in the index. It reports a **recognition rate** (true-positive rate) and, optionally, a false-positive rate. This establishes a reproducible baseline to compare before and after tuning fingerprint or matcher parameters.

Each run is controlled: it rebuilds Olaf (`zig build -Doptimize=fast`), writes a fixed configuration, and isolates the database in a temporary sandbox by overriding the `HOME` environment variable, so your real `~/.olaf` database is never touched. Only `ffmpeg`/`ffprobe` and Python 3 (standard library only) are required.

```bash
python3 support/eval/olaf_recognition_benchmark.py /folder/with/music
```

Useful options (see `--help` for the full list):

```
--index-fraction 0.8       fraction of files added to the index
--segments-per-file 1      random query segments cut per indexed file
--min-seg 5 --max-seg 10   segment length bounds in seconds
--negatives N              also cut N segments from held-out (non-indexed) files,
                           expected NOT to match (measures false positives)
--seed 42                  RNG seed for reproducible runs
--threads N                worker threads for cutting segments and olaf store (queries run one at a time)
--skip-build               deprecated no-op (the script always runs an incremental fast build)
--keep-workdir             keep the temp sandbox for inspection
--csv results.csv          write per-segment results
--distortions LIST         apply SoX distortions to the positive query segments and
                           report a recognition rate per distortion (requires sox).
                           Comma list of flanger,band_passed,chorus,echo,tremolo,
                           fm_compressed, time_shift_{0_5,1,3}, pitch_shift_{0_5,1,3},
                           speed_up_{0_5,1,3}, or 'all'. Default: none (clean baseline).
--log results.log          write a DEBUG-level per-action log (every store, query and
                           sox invocation, with exit code, elapsed time and match count)
```

The fixed configuration lives in the `FIXED_CONFIG` dictionary at the top of the script (the Olaf defaults). To evaluate a recognition-rate change, edit a value there and re-run with the same `--seed`; the recognition rate is directly comparable. The result depends on the input audio but for clean re-encoded segments of music-like signals the recognition rate should be near `1.000`. Each modification gets a full confusion matrix — TPR (recall) with TP/FN, TNR (specificity) with FP/TN, precision (`P`), `F1`, mean match count (`mc`) and the time-accuracy check — followed by an `OVERALL` line that sums every cell:

```
none           TPR 1.000 (TP=16 FN=0)  TNR 1.000 (FP=0 TN=5)  P 1.000  F1 1.000  mc=53.4 | time 100ms: 1.000 (16/16, max err 0.007s)
OVERALL        TPR 1.000 (TP=16 FN=0)  TNR 1.000 (FP=0 TN=5)  P 1.000  F1 1.000  acc 1.000
```

#### Robustness to degraded audio (`--distortions`)

To measure how well Olaf recognizes audio that has been degraded, pass `--distortions`. Each segment is first cut clean (the `none` baseline), then a distorted sibling is produced with [SoX](http://sox.sourceforge.net/) for every requested effect and queried separately. Distortions are applied to **both** the positive segments and the held-out negatives, so every modification gets its own full confusion matrix: the positives drive TPR (does the degradation hurt recall?) while the distorted negatives drive TNR (does the degradation provoke a false positive?):

```bash
python3 support/eval/olaf_recognition_benchmark.py /folder/with/music --distortions all --log eval.log
```

```
none           TPR 1.000 (TP=16 FN=0)  TNR 1.000 (FP=0 TN=5)  P 1.000  F1 1.000  mc=53.4 | time 100ms: 1.000 (16/16, max err 0.007s)
flanger        TPR 0.688 (TP=11 FN=5)  TNR 1.000 (FP=0 TN=5)  P 1.000  F1 0.815  mc=16.4 | time 100ms: 0.818 (9/11, max err 26.802s)
band_passed    TPR 1.000 (TP=16 FN=0)  TNR 1.000 (FP=0 TN=5)  P 1.000  F1 1.000  mc=29.9 | time 100ms: 1.000 (16/16, max err 0.009s)
chorus         TPR 0.500 (TP=8 FN=8)   TNR 1.000 (FP=0 TN=5)  P 1.000  F1 0.667  mc=12.4 | time 100ms: 0.875 (7/8, max err 1.204s)
...
OVERALL        TPR 0.828 (TP=212 FN=44)  TNR 1.000 (FP=0 TN=80)  P 1.000  F1 0.906  acc 0.869
```

Each row is a confusion matrix for one modification: TPR (recall) with its TP/FN, TNR (specificity) with its FP/TN, precision (`P`), `F1`, mean match count (`mc`), and the time-accuracy check (fraction of correct hits whose reported position lands within 100 ms of the true cut offset). The time-axis distortions (`time_shift`, `speed_up`) scale the timeline, so large time errors there are expected. The `OVERALL` line sums every cell across all modifications and adds accuracy (`acc`).

Available distortions include (`flanger`, `band_passed` at 2000 Hz, `chorus`, `echo`, `tremolo`) plus `fm_compressed`, a multiband FM-broadcast processing chain, and three time-axis families at 0.5/1/3 %: `time_shift` (tempo change, pitch preserved), `pitch_shift` (pitch change, duration preserved) and `speed_up` (resample, both change). With `--distortions all` the negative query count grows from `--negatives N` to `N × (1 + number of distortions)`, since each negative is also distorted. The `--log` file records one line per store, query and sox action (command, exit code, elapsed time, and for queries the parsed match count), so a run is auditable and failures are diagnosable.
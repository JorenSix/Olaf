# Index scaling trial

The performance test measures growth within one robust index. It uses separate scratch space on the Linux host and reads sources from the read-only dataset mount. The selected corpus is for development. It contains archival material and has a different distribution from the blind music pilot.

## Reproduction

In an empty work directory outside the source tree, copy the two scale Python scripts from this directory and place a UTF-8 `sources.jsonl` file there with one JSON array per line containing the absolute source path and its size in bytes. Use the same ordered manifest on resumption. The run on hebe enumerated sorted directories and files in British_Library_Sounds/archive followed by CREM-LESC/archive. It stopped at 14,000 unique basenames, excluding hidden paths and files smaller than 3,700,000 bytes. Allowed formats were MP3, WAV, FLAC, M4A and Ogg. All source paths, query audio and indexes stay outside version control.

```sh
cc -O3 -std=gnu11 -I"$OLAF/src" -I"$OLAF/src/vendored/lmdb" "$OLAF/support/eval/robustness/scale_buckets.c" \
  "$OLAF/src/vendored/lmdb/mdb.c" "$OLAF/src/vendored/lmdb/midl.c" -pthread -o buckets
python3 -B scale_index.py "$OLAF/zig-out/bin/olaf"
```

The driver shuffles inputs using seed 42. Each file contributes up to one clip from the beginning. It requires exactly 3,840,000 decoded mono 16-bit samples at 16 kHz and excludes duplicate PCM digests across both sets. The first four eligible files are held out. The next 5,000 form the index, totaling 1,200,000 seconds. Four parallel decoders prepare batches of up to 16 files. Four Olaf workers index the batches. The driver preserves eight cohort clips and discards other temporary indexing audio after successful checkpoints. The 2 GiB free-space check reserves room for the next batch. Re-run the same command after interruption. Keep state.json and the associated LMDB together.

Each stage stores cumulative excerpt preparation and CLI store wall seconds separately. These exclude the source scan, manifest writes, query generation, querying and collision scan. Index bytes measure data.mdb. Queries use separate CLI processes sequentially against the existing index. Wall latency includes launch, file decoding, feature extraction, retrieval and result serialization. The reported search interval comes from Olaf. Query speed is total resulting audio seconds divided by total wall time. Quantiles use nearest ranks. Caches and OS page residency are shared between queries. These are warm workload measurements.

At 100, 500, 1,000, 2,000, 3,000, 4,000 and 5,000 recordings the same four positives and four negatives provide 10, 20 and 30 second excerpts beginning at 55 seconds. Each positive and one negative receive the original and both endpoints of speed, tempo and pitch. The three remaining negatives provide original excerpts. Each stage therefore has 84 positive and 30 negative queries. A correct localization requires the exact source and at most 64 ms reference-offset error. Four independent negative files cannot establish a 1% false-positive limit. Byte-distinct recordings can represent the same music.

Generated WAV assets live under `queries/` and are reused across stages. Their cache keys include decoded source digest, start sample, sample count, rate, filter, seed, FFmpeg version and generator revision. Sidecar checksums guard reuse. Per-query records allow partial-stage resumption. Aggregates in `stage-N.json` group by duration, effect and indexed status.

The read-only LMDB scan counts occurrences, distinct keys, keys with multiple occurrences, largest bucket and unordered colliding occurrence pairs. For bucket size n, the pair count is n(n−1)/2. Full keys include context. Geometry prefixes drop the low 19 bits. Both counts include repeated material in one recording. Neither measures false identifications.

## Candidate pressure

To reproduce the diagnostic on Linux, also copy scale_pressure.py into scratch and run the following there with the same revision and executable as the trial.

```sh
cc -O3 -std=gnu11 -I"$OLAF/src" -I"$OLAF/src/vendored/lmdb" "$OLAF/support/eval/robustness/scale_pressure.c" \
  "$OLAF/src/"{olaf_geometry,olaf_fp_extractor,olaf_config,olaf_ep_extractor,olaf_max_filter_perceptual_van_herk}.c \
  "$OLAF/src/vendored/lmdb/"{mdb,midl}.c \
  -lm -pthread -o pressure
python3 -B scale_pressure.py "$OLAF/zig-out/bin/olaf"
```

This replays the eight original 20-second queries using the production geometric matcher and a filtered read-only LMDB cursor. For each completed stage, it includes only identifiers present at that stage before applying the 1,024-occurrence range limit. This permits replay against a later snapshot of the append-only index. Repeated identifiers cause an error. Replays are separate from timed queries. Hits count records from non-suppressed ranges before the local geometry check. Dropped votes count bounded history eviction and compaction after that check. These counters have different denominators.

Use the optional `--anchor-window` flag after the binary path to replay the same eight queries with a separate anchor band window for each ratio. The resulting `pressure-window-N.json` and `pressure-broad-N.json` files include top-candidate localization and false accepts under the default six-anchor and 0.05 score cutoffs. The replay excludes audio decoding and uses filtered snapshots. Use the regular CLI for throughput measurements.

## Reporting

Run `python3 -B support/eval/robustness/scale_report.py WORK_DIR REPORT_DIR` to export aggregate JSON, a performance CSV and an interactive HTML report with no source paths or audio. A saved aggregate.json can replace WORK_DIR. Only completed stages appear. Run both pressure replays before export for the search comparison.

## Replaying a different lookup policy

Build the helper in the scratch directory and run the comparison after the original stage completes. Use the same input manifest, state and query files. For example, to check the first 2,000 sources with the new single-range lookup, run

```sh
cc -std=gnu11 -O3 -I"$OLAF/src" -I"$OLAF/src/vendored/lmdb" "$OLAF/support/eval/robustness/scale_snapshot.c" \
  "$OLAF/src/vendored/lmdb/"{mdb,midl}.c -pthread -o snapshot
python3 -B "$OLAF/support/eval/robustness/scale_compare.py" "$OLAF/zig-out/bin/olaf" 2000
python3 -B "$OLAF/support/eval/robustness/scale_compare.py" "$OLAF/zig-out/bin/olaf" 2000 --lookup broad
```

The helper copies matching recording IDs from a read-only transaction into a fresh snapshot. The driver checks full and prefix occupancy against the original before running any queries. The final 5,000-recording comparison uses the completed index directly. Repacked snapshots have a different page layout. Compare timings between modes on the same snapshot. The original scaling workload continues to use its frozen executable and broad lookup.

At 2,000 recordings the 46,621,523 occurrences reproduced the original occupancy. The broad replay correctly identified and localized 7/84 positives at 2.08 queries/s. The single-range search recovered 81/84 at 4.08 queries/s. It localized all 56 longer positives. Three 10-second queries missed, two pitch shifts and one speed change. Both runs rejected 30/30 negative queries from four sources. These results prompted further tuning and are development evidence.


Use `--lookup ratio_window` for the same frequency shape with a tolerance of one step on the time ratio. It bounds the anchor band before applying the occurrence limit. On the same 2,000-recording snapshot the CLI localized **84/84** positives, including all 28 ten-second clips, and accepted **0/30** withheld clips. Throughput was 3.30 queries/s with the revised fit, or 66.31 times real time. An earlier build with only the lookup change gave the same decisions at 3.29 queries/s. Both measurements include startup and decoding.

Use `--exact-geometry` and `--ratio-window` separately with scale_pressure.py to measure the corresponding search ranges. The eight-query replay at 2,000 recordings skipped 70/11,570 exact ranges and 204/34,710 ratio-window ranges. Broad lookup skipped 72,953/80,990. All policies use a 1,024-occurrence limit. These counts describe the unmodified replay subset only.

## Additional recordings at the final checkpoint

The fixed cohort helps isolate index growth but contains only four distinct indexed sources. Before inspecting additional results, fix the new trial to `ratio_window`, the existing six-anchor and 0.05 score cutoffs, and a 64 ms localization tolerance. Keep one query per source. This second cohort tests generalization within the archive. It is separate from the music pilot.

Copy scale_holdout.py into the same scratch directory. The first command prepares the queries after the 3,000-source stage. The second runs the CLI against the completed 5,000-source index.

```sh
python3 -B scale_holdout.py
python3 -B scale_holdout.py --binary "$OLAF/zig-out/bin/olaf"
```

With seed 43, sample 84 sources without replacement from indexed positions 5 through 3,000. Re-decode and verify each against its original PCM hash. For 320 fresh negatives, walk backward through the seed-42 shuffled list of candidate files. Exclude short, unreadable and duplicate sources. Verify disjoint PCM digests again against all 5,000 entries before querying. Even different PCM can contain related content.

Cycle through the 21 combinations of duration and transformation in the same order as the fixed cohort. The positive set has four examples per combination. The negative set has 15 or 16. Use the same 55-second start and immutable source mount. The driver saves the manifest, checksummed audio and per-query results in `holdout/` for reuse. The report lists each replay with its executable hash prefix. Replays use the same cohort as the scaling run. Holdout results have separate denominators.

## Adaptive lookup

For the robust preset the CLI now uses `adaptive` unless explicitly overridden. The scaling driver pins `broad` for the original series. To replay a completed stage with adaptive lookup, pass `--lookup adaptive` to scale_compare.py. Add `--temporary-snapshot` to verify and discard a fresh historical copy in scratch. The original index and saved query results remain in place. Use `--adaptive` for the pressure helper.

Adaptive lookup searches the same three anchored time-ratio ranges first. When they contain fewer than eight occurrences in total and none overflow, it probes up to six additional frequency shapes, each with the same three ratios. It counts occurrences before the local span check and skips the center shape on expansion. The query stays single-pass and retains the existing limits on range size and history.

The 40-recording [music pilot](BLIND.md) was reused for development. The three-range policy localized 1,076/1,080. The four misses came from a single classical recording with 54–76 fingerprints per ten-second excerpt. The adaptive policy localized 1,080/1,080, with 4.06 ms median and 25.42 ms maximum absolute offset error. Both rejected 270/270 queries from ten withheld files. The cost on this small index was higher median latency, 79.5 ms versus 54.9 ms. These are exploratory reruns on a previously examined cohort.

On the 2,000-recording snapshot the adaptive replay localized 84/84 with 0/30 false accepts and 3.29 queries/s. For the eight unmodified clips at 4,000 recordings, adaptive and ratio-window searches each performed 34,710 range scans. No sparse expansion was needed there.

To compare the updated robust preset after completing the fixed ratio-window run, use `python3 -B scale_holdout.py --binary /path/to/olaf --lookup adaptive`. This reuses the verified clips and writes to a different checkpoint directory. Treat this as a paired follow-up on the same recordings.

## Completed index on hebe

Debian 13, x86-64 Intel Core i5-7260U at 2.20 GHz, four logical processors, FFmpeg 7.1.6 with Rubber Band and LMDB on tmpfs. The frozen scaling executable SHA-256 was `976e48655d20f4c3dc9e5d0cea8cadfd1f236fbed6b85769c0bb269d544cd139`. The run examined 7,040 source files and excluded 2,036, held out four and indexed 5,000. All 5,000 indexed source paths and decoded PCM hashes were distinct. Every CLI record reported 240.0 seconds, giving 333 hours 20 minutes in total.

| Recordings | Prepare s | Store s | Combined speed | LMDB MB | Occurrences | Shared full keys | Colliding pairs | Max per key |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 100 | 35.2 | 37.8 | 329.0× | 215.0 | 2,274,288 | 36,052 | 52,199 | 22 |
| 500 | 165.2 | 211.7 | 318.4× | 708.4 | 11,784,890 | 601,545 | 900,922 | 96 |
| 1,000 | 332.8 | 447.2 | 307.7× | 1277.5 | 23,533,282 | 1,988,288 | 3,167,161 | 98 |
| 2,000 | 679.6 | 939.8 | 296.4× | 2258.8 | 46,621,523 | 6,315,106 | 12,089,374 | 116 |
| 3,000 | 1038.5 | 1483.2 | 285.5× | 4541.7 | 69,796,394 | 11,652,765 | 25,661,569 | 133 |
| 4,000 | 1448.7 | 2089.7 | 271.3× | 4579.4 | 93,561,538 | 18,002,001 | 45,376,302 | 245 |
| 5,000 | 1870.1 | 2752.9 | 259.6× | 8787.0 | 117,802,822 | 24,813,367 | 70,833,118 | 421 |

Cumulative preparation and storage took 4,623.03 seconds (1 h 17 min 3 s). Store alone ran at 436× real time. At the final checkpoint the index averaged 98.17 fingerprints/s and 26.36 MB per audio hour. The late-run peak sampled every six seconds for the trial, clips and query directories was 8,872,748 KiB (9.09 GB). This excludes separate comparison snapshots and the supplementary query cache. Concurrent snapshot reads and benchmark jobs affected CPU, page reuse and file growth. The LMDB file size includes unused pages. These are measurements of one warm run.

At 5,000 recordings there were 79,272,264 distinct full keys, of which 24,813,367 were shared. All 91,304 distinct geometry prefixes were shared. Their largest bucket held 23,769 occurrences. Counting unordered pairs across those prefixes gives 122,002,865,155 compared with 70,833,118 on full keys. Neither count is a count of false identifications.

### Fixed queries at each checkpoint

The adaptive Linux executable SHA-256 was `7fbfb80bf9df54285e4db71edfdf3ab03e743550a7c497c8ec50d49cd76c7b3d`. Both policies rejected every one of the 30 negative queries at every stage. These are repeated measurements of four negative sources. A policy rejecting all positives can also reject all negatives.

| Recordings | Broad ≤64 ms | Broad Q/s | Adaptive ≤64 ms | Adaptive Q/s | Adaptive speed | p50 ms | p95 ms | p99 ms |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 100 | 84/84 | 3.73 | 84/84 | 3.56 | 71.5× | 259 | 482 | 555 |
| 500 | 84/84 | 2.57 | 84/84 | 3.26 | 65.6× | 282 | 616 | 709 |
| 1,000 | 84/84 | 2.24 | 84/84 | 2.61 | 52.5× | 355 | 662 | 809 |
| 2,000 | 7/84 | 2.28 | 84/84 | 3.29 | 66.1× | 284 | 513 | 692 |
| 3,000 | 0/84 | 2.02 | 84/84 | 3.00 | 60.3× | 313 | 569 | 626 |
| 4,000 | 0/84 | 1.68 | 84/84 | 3.02 | 60.7× | 324 | 558 | 677 |
| 5,000 | 0/84 | 1.76 | 84/84 | 4.21 | 84.7× | 202 | 444 | 515 |

The first six adaptive runs used verified historical copies while the index grew. At 5,000 both policies used the original complete index. At that point adaptive search took 123 ms on average inside Olaf. The end-to-end times include the CLI and decoding. Lower latency at the last stage coincided with the end of indexing. These timings do not establish that queries become faster as the database grows.

At 5,000 exact lookup returned 80/84 at 5.45 queries/s, compared with 84/84 at 4.16 queries/s with ratio_window. Adaptive also returned 84/84. The eight-query pressure replay skipped 74,617 of 80,990 broad ranges (92.13%). Adaptive skipped 1,052 of 34,710 (3.03%), considered 6,665,755 occurrences before context checks and discarded 3,056,281 votes during history compaction or eviction. These are separate stages of retrieval. The 5,000-file result gives no direct evidence of performance at 10,000 or 100,000 files.

### New queries from 404 recordings

The predeclared ratio_window run and the separate adaptive replay each localized 79/84 indexed queries within 64 ms and accepted 18/320 withheld queries (5.625%). Both missed the ≤1% false-positive target. Three indexed queries matched the wrong ID and two had no accepted match. By source length, localization was 25/28 at 10 seconds, 26/28 at 20 seconds and 28/28 at 30 seconds.

| Condition | Adaptive localized | False accepts |
|---|---:|---:|
| Original | 12/12 | 5/46 |
| Speed ×0.9 | 12/12 | 1/46 |
| Speed ×1.1 | 12/12 | 2/46 |
| Tempo ×0.9 | 10/12 | 4/46 |
| Tempo ×1.1 | 12/12 | 2/45 |
| Pitch ×0.9 | 11/12 | 3/46 |
| Pitch ×1.1 | 10/12 | 1/45 |

For the 79 correct adaptive results, median offset error was 2.42 ms and maximum error was 55.93 ms. Median and maximum time-factor errors were 0.0085% and 0.758%. Pitch errors were 15.00 and 17.60 cents respectively. Adaptive throughput was 3.27 queries/s (65.34× real time), with median, p95 and p99 wall latency of 274, 567 and 728 ms. The fixed ratio_window run measured 3.32 queries/s (66.43×).

### Checking possible source overlap

Run `python3 -B scale_overlap.py` in the same scratch directory with Python 3.12 or later. For each accepted wrong ID, the audit verifies the indexed PCM digest, regenerates the same transformation at 55 seconds and at the returned offset when available, and compares each rendering with the checksummed query. For each start, it searches ±16 ms on a subsample, then evaluates the selected lag at full rate. It keeps the larger absolute normalized dot product. This can reveal overlapping excerpts from files with different full-recording hashes. A low value cannot exclude a shared source after time warping or re-encoding.

Both the ratio_window and adaptive audits found 10/18 accepted withheld queries with similarity above 0.90. The three wrong indexed hits had similarities of 0.871, 0.908 and 0.969. The reported counts retain all errors. This post hoc audit cannot establish an independent false-positive rate. A new evaluation needs source grouping before splitting and a fresh held-out cohort. Avoid tuning rejection thresholds using these test labels.

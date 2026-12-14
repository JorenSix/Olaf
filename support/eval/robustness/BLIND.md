# Blind music pilot

Paths below use `$DATASETS` for the local dataset root and `$WORK` for scratch output outside the repository.

The frozen robust preset identified and localized **1,080 of 1,080 indexed queries** and accepted **0 of 270 withheld queries**. The positive identification and localization targets were met on this pilot. The pilot included only ten distinct negative recordings. A [supplemental trial](#supplemental-negative-trial) observed **0 false accepts among 320 additional files**, giving a one-sided 95% upper limit of 0.932% under the independence assumption. All 1,350 queries have valid results after the generator recovery described below.

## Timing against the FFT window

A stricter check added after the pilot found 1,080/1,080 positive results within one default FFT window (64 ms) and 825/1,080 within one hop (8 ms). The largest error was 27.186 ms. This uses the saved start times and factors from the original run. The updated evaluation runner prefers the direct affine offset when available to avoid rounding of printed timestamps.

## Endpoint results

The three duration columns count correctly identified and localized positives. Each cell also had 0/10 false accepts, giving a false positive identification rate (FPIR) of 0/90 for each duration. Each error column gives the median over all 120 indexed queries for that condition. Time error is the absolute relative error in the reference-time multiplier. Pitch error is the absolute log ratio in cents. Position error is the absolute difference between the inferred and known reference start for query time zero.

| Condition | 10 s | 20 s | 30 s | Time error (%) | Pitch error (cents) | Position error (ms) |
|---|---:|---:|---:|---:|---:|---:|
| Original | 40/40 | 40/40 | 40/40 | 0.000 | 0.000 | 3.750 |
| Speed ×0.90 | 40/40 | 40/40 | 40/40 | 0.018 | 7.404 | 2.153 |
| Speed ×1.10 | 40/40 | 40/40 | 40/40 | 0.021 | 9.996 | 2.263 |
| Tempo ×0.90 | 40/40 | 40/40 | 40/40 | 0.020 | 0.000 | 4.822 |
| Tempo ×1.10 | 40/40 | 40/40 | 40/40 | 0.024 | 0.000 | 4.941 |
| Pitch ×0.90 | 40/40 | 40/40 | 40/40 | 0.000 | 0.930 | 6.688 |
| Pitch ×1.10 | 40/40 | 40/40 | 40/40 | 0.000 | 9.996 | 4.000 |
| Duration ×0.90 | 40/40 | 40/40 | 40/40 | 0.018 | 0.000 | 5.460 |
| Duration ×1.10 | 40/40 | 40/40 | 40/40 | 0.027 | 0.000 | 4.810 |

| Pooled error | Median | p90 | p95 | Maximum |
|---|---:|---:|---:|---:|
| Time (%) | 0.00943 | 0.08565 | 0.14329 | 0.48582 |
| Pitch (cents) | 0.930 | 15.004 | 17.596 | 32.404 |
| Position (ms) | 4.463 | 11.384 | 14.625 | 27.186 |

The benchmark uses nearest-rank percentiles. Query wall times including process launch and decoding were 90.5 ms at the median, 152.5 ms at p95 and 188.7 ms at p99. The recordings were approximately 30 seconds long, so 30-second excerpts primarily test positions near the beginning. Longer references need a separate check.

## Uncertainty

Each recording contributes 27 correlated queries. The grouped bootstrap repeats the same observed success rates in every resample because no errors occurred. For a single condition, assuming independent recordings, the exact one-sided 95% lower limit with 40/40 positives is `0.05^(1/40)` or **92.78%**. This limit applies to one cell at a time. It does not establish 99% original recognition in a larger population.

For zero false accepts among ten independent negative recordings the corresponding upper limit is `1 − 0.05^(1/10)` or **25.89%**. At least 299 independent negative recordings with zero false accepts would be needed to bring this below 1%. No withheld query produced an accepted candidate. The run used ordinary thresholded output, so its score curves cannot measure behavior below the fixed cutoff.

## Frozen protocol

The pilot used the previously unseen `Popular Music/genres` directory. The predeclared settings specified 100 sampled files, seed 42, and the blind half of a 50/50 split by file digest. Of the 50 blind recordings across ten genres, 40 went into one index and 10 were withheld. The 1,200.5 seconds indexed produced 228,716 fingerprints and a 25,673,728-byte LMDB file. File hashes separate byte-identical copies. Different recordings of the same source may still be correlated.

The robust preset used minimum peak power 0.00001, a minimum count of six and a score cutoff of 0.05. We used the same binary for every query and retained its acceptance decisions. There was no parameter search or threshold adjustment on this material. A correct localization requires the exact recording ID and absolute reference-offset error at most 100 ms. Duration columns refer to the source cut. Faster tempo shortens output, whereas a duration multiplier of 1.10 lengthens it. Playback speed scales both tempo and pitch.

## Reproduction and recovery

The original scratch run is `$WORK/olaf4-blind`. The corrected results are in `$WORK/olaf4-blind-checked`, including `report.html`, `recovery.json` and the corrected SQLite table. The scratch directories contain local data and are disposable.

The original generator passed a one-sample seek to FFmpeg as `6.25e-05`. FFmpeg rejected that syntax before recognition. This affected all nine 30-second conditions for 12 indexed and two withheld recordings. The remaining 1,224 results were retained byte for byte. Commit `c6b86c2` expresses the same seek as `0.0000625` seconds.

The recovery script at `$WORK/olaf4-recover.py` waited for the original report, validated the manifest, tools, binary and affected source hashes, and copied the checkpoint and index to a separate directory. It regenerated only the 126 failed queries with their original parameters, read each match from the copied index and updated the corresponding row by query ID. It verified that exactly those keys changed, that the index data stayed unchanged and that original non-cache file checksums matched after recovery. The corrected report retains original run metadata alongside a separate record of generator changes and retry keys in `recovery.json`.

| Artifact | SHA-256 |
|---|---|
| Olaf ReleaseFast executable | `9132fd26e2ac0abdd5e2d941e01622b573fb0d38857b6a461d24fb41a1121902` |
| Saved manifest file | `469d1adbd164c4fed04bee3d7a44152d97d3990f8f2eafbce526bedec91caff9` |
| Original transforms.py | `adc4d70877dfb5cf27ff097bcc668a55c3ed694efb2ad0bfccae21dc2c164fd5` |
| Corrected transforms.py | `1e6f97e306793860b0c0658e81fac99561389d159cb352f43d5851e6d181b30f` |

For a fresh reproduction on the same corpus with the corrected generator, use the saved manifest. If regenerating the manifest, replace the manifest argument with the original directory and `--max-recordings 100 --split blind --seed 42`, then compare the manifest hash before interpreting results.

```sh
python3 -B eval/olaf_recognition_benchmark.py \
  --binary /tmp/olaf4-release/bin/olaf \
  --manifest $WORK/olaf4-blind/manifest.json \
  --strategies robust --robust-peak-power 0.00001 \
  --cache-size-gb 0.4 --durations 10,20,30 --distortions endpoints \
  --ffmpeg /opt/homebrew/bin/ffmpeg --transform-ffmpeg /usr/local/bin/ffmpeg \
  --work-dir $WORK/olaf4-blind-reproduction
```

## Supplemental negative trial

All **320/320** additional queries completed with no accepted match. At the frozen cutoff, observed FPIR was 0% and the one-sided 95% upper limit was `1 − 0.05^(1/320)` or **0.9318%**. The supplemental count excludes the original ten withheld recordings and all their repeated queries.

| Condition | False accepts at ×0.90 | False accepts at ×1.10 |
|---|---:|---:|
| Speed | 0/36 | 0/36 |
| Tempo | 0/36 | 0/36 |
| Pitch | 0/35 | 0/35 |
| Duration | 0/35 | 0/35 |

The remaining 36 unmodified queries produced 0 false accepts.

### Sampling and interpretation

This supplemental experiment was designed after the pilot to increase negative coverage. It used the same executable, configuration and a byte-for-byte copy of the 40-recording index. We reconstructed both halves of the original selection, excluded all 100 source paths and SHA-256 digests, then shuffled the 900 remaining AU paths with seed 42. A further duplicate was skipped during selection. The frozen sample contains 320 distinct file names and SHA-256 values across all ten genres. The selection file SHA-256 is `4b975eef9dc98adabd5b2b253169f381e4113e27e9e7372e351896f910ae7f36`.

Each file supplied exactly one seeded 20-second source excerpt. Before running recognition we assigned the nine pilot conditions in round-robin order and shuffled those assignments using the same random generator. This gives 35 or 36 observations per condition. The confidence limit applies to this mixture under an independent, common-rate binomial model. It does not bound each condition separately. Different excerpts, edits or encodings can share underlying music despite different file digests. The files have genre and sequence labels, so composition and artist independence could not be established. Shared music can also occur between the index and the supplemental files. Every acceptance counts against the file-level ground truth.

To reproduce the selection and run, use a fresh scratch directory with the original pilot artifacts. The script processes one temporary WAV at a time, verifies the source and index hashes, and keeps JSON checkpoints for resumption. It reports the one-sided 95% Clopper–Pearson upper limit and preserves all returned matches. No audio is stored in the repository.

```sh
python3 -B -m support.eval.robustness.negatives \
  $WORK/olaf4-blind $WORK/olaf4-negatives \
  --binary /tmp/olaf4-release/bin/olaf
```

## Additional blind run with adaptive search

The adaptive preset from 89c8944 was frozen before a separate test on Turkish Makam music. This test used 40 eligible files before splitting, the blind half, 16 indexed recordings and four withheld. Every recording contributed 27 excerpts, with one common start per duration. All 540 results were processed. The driver kept the original six-anchor and 0.05 score cutoffs. The reference index covered 3,616.13 seconds.

| Source duration | Correct identity | Correct identity and position within 64 ms | False accepts |
|---|---:|---:|---:|
| 10 s | 144/144 | 139/144 | 0/36 |
| 20 s | 144/144 | 144/144 | 0/36 |
| 30 s | 144/144 | 144/144 | 0/36 |
| All | 432/432 | 427/432 | 0/108 |

All unmodified clips passed. At 10 seconds, speed ×0.9, tempo ×0.9 and ×1.1, pitch ×0.9 and duration ×1.1 each returned 15/16 positions within 64 ms. Every other endpoint and duration returned 16/16. Across correct identities, median absolute offset error was 3.09 ms and maximum error was 9.420 s. Median relative time-factor error was 0.0048% and maximum 0.278%. Median pitch error was zero cents and maximum 18.33 cents. Four distinct withheld files give limited information about low false-positive rates.

The five failures all came from the same source, digest prefix `6e1d915e`. Its target starts at 28.41825 seconds. The returned offsets were 37.832–37.838 seconds. For a diagnostic, decode the first 50 seconds as 16 kHz mono signed 16-bit PCM. Compare the 160,000 samples at the target to a copy shifted by 150,648 samples (9.4155 s). Their normalized dot product is 0.99819. The repeated passage makes a unique location hard to infer from these excerpts. All five failures remain in the result. The strict per-match localization gate remains open.

The executable and source selection were frozen before the run. The saved manifest SHA-256 is `73e94df8c29dc395e6023f11f50459504b59e765e231695eb2dea8ecbbe80897`.

```sh
python3 -B eval/olaf_recognition_benchmark.py \
  "$DATASETS/datasets/Music/Turkish Makam Music/Music by Makam" \
  --binary "$PWD/zig-out/bin/olaf" --max-recordings 40 --seed 42 \
  --split blind --index-fraction 0.8 --strategies robust --cache-size-gb 0.22 \
  --durations 10,20,30 --distortions endpoints --work-dir $WORK/olaf4-makam
```

# Olaf v4 development measurements

Paths below use `$WORK` for scratch output outside the repository.

These are development checks on one Mac. The blind split has not been evaluated. The reported identification counts require both the exact SHA-256 recording identifier and a reference offset within 100 ms. Each query is a fixed source excerpt transformed after cutting, so its output duration varies with tempo.

The local ReleaseFast binary had SHA-256 `9132fd26e2ac0abdd5e2d941e01622b573fb0d38857b6a461d24fb41a1121902`. The experiments used seed 42, one indexing thread, FFmpeg 9.1 for decoding and FFmpeg 8.0 with Rubber Band for independent tempo and pitch. Each experiment used isolated indexes and a 0.46 GiB query cache limit. The benchmark recorded the actual tool versions, calibration, binary digest and resolved settings in scratch space.

## Five presets on identical queries

The development half of the 10 reference files contained four indexed recordings (500.1 seconds) and one withheld recording. Each recording supplied 10-, 20- and 30-second excerpts under nine conditions. The 675 evaluations finished without processing errors, and resuming retained all results. An earlier indexing attempt reported an audio open failure. A fresh run using a private TMPDIR succeeded.

| Preset | Original /12 | Speed /24 | Tempo /24 | Pitch /24 | Duration /24 | False accepts /27 | Index fingerprints | LMDB bytes |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| olaf-lite | 12 | 0 | 1 | 13 | 1 | 14 | 14,107 | 1,425,408 |
| olaf | 12 | 0 | 1 | 0 | 2 | 0 | 10,675 | 1,212,416 |
| gabor-pair | 12 | 0 | 0 | 0 | 0 | 0 | 64,112 | 6,111,232 |
| gabor-triplet | 12 | 0 | 0 | 0 | 0 | 0 | 83,696 | 8,306,688 |
| robust | 12 | 24 | 23 | 24 | 23 | 0 | 87,760 | 8,208,384 |

Both FFT presets matched the frozen v3.4.0 binary on all 270 query fingerprint counts, candidate records, scores and outcomes. The conventional Gabor presets used a minimum of 32 matches, selected after observing false accepts on this same development sample. The robust preset used a score cutoff of 0.05 and minimum peak power of 0.0001.

Robust identified the correct reference on all 108 positives. It localized 106 within tolerance, with a median absolute error of 4.31 ms. Both misses came from the 20-second excerpt of 1051039.mp3. At 1.10 tempo and 0.90 duration the absolute errors were 7.69 and 3.83 seconds respectively, giving 3/4 in each affected cell. All other duration and transformation cells scored 4/4. The 27 negative queries came from one recording, so they cannot establish a 1% false-positive limit.

## Separate music development sample

The external Popular Music directory was read without modification. The runner capped discovery at 40 distinct files before splitting. It used the 20 development files for 20-second excerpts. The initial file-level split indexed 16 and withheld four. It scored 81/144 localized positives, including 12/16 originals, 18/32 speed, 16/32 tempo, 18/32 pitch and 17/32 duration, with 0/36 false accepts. Four unmodified misses had only 0, 1, 4 and 10 query fingerprints. Some withheld tracks had rhythm-section versions in the index, so a second check kept those versions together.

### Grouped development check and peak-power sweep

Within those same 20 development recordings, grouping by album and normalized title gave 17 groups. The group identifier was the runner's `digest([parent_directory_name, title])` after removing the leading track number and the ` (rhythm section only)` suffix. Sorting groups by `digest([42, group_identifier])` and indexing the first 14 groups gave 16 indexed recordings and four withheld recordings in three independent groups. The grouped manifest SHA-256 was `ddcda02f55acaaf718856faeb2f5a2432b511da4ce7496288e616a493e3b198a`.

Each cell below counts correctly localized queries out of 16 at the indicated factor. Duration factors use reciprocal tempo. The same 180 cached excerpts were used at every setting.

| Minimum peak power | Original | Speed 0.90 / 1.10 | Tempo 0.90 / 1.10 | Pitch 0.90 / 1.10 | Duration 0.90 / 1.10 | Total /144 | False accepts /36 | Index fingerprints | LMDB bytes |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.0001 | 13 | 10 / 10 | 10 / 10 | 10 / 10 | 9 / 11 | 93 | 3 | 86,433 | 9,175,040 |
| 0.00001 | 16 | 16 / 16 | 16 / 16 | 16 / 16 | 16 / 16 | 144 | 0 | 256,445 | 27,738,112 |
| 0.000001 | 16 | 16 / 16 | 16 / 16 | 16 / 16 | 16 / 16 | 144 | 0 | 419,327 | 45,236,224 |

At 0.0001, the 51 failed positives consisted of 46 abstentions and five wrong identifications. All five wrong identifications confused a rhythm-section recording with its full arrangement. All three false accepts came from a single withheld track. A peak power of **0.00001** was the least expensive tested setting that recovered all indexed queries. It tripled LMDB size relative to 0.0001. Going another tenfold lower increased storage with no measured improvement.

At 0.00001 the median absolute offset error was 4.06 ms on the grouped sample. Rechecking the small development sample at that setting localized all 108 positives within 100 ms and rejected all 27 negatives. The small index grew to 109,472 fingerprints and 9,764,864 bytes. These measurements informed parameter selection. Confirmation needs independently held-out music and substantially more independent negatives.

### Repeating the checks

Use a fresh scratch directory per run. Set `--robust-peak-power 0.0001` for the first table and `0.00001` for the follow-up. Supply the saved grouped manifest to repeat the grouped experiment.

```sh
python3 -B eval/olaf_recognition_benchmark.py dataset/ref \
  --work-dir $WORK/paired-check --cache-size-gb 0.46 \
  --distortions endpoints --durations 10,20,30 --seed 42 \
  --strategies olaf-lite,olaf,gabor-pair,gabor-triplet,robust \
  --robust-peak-power 0.0001

python3 -B eval/olaf_recognition_benchmark.py \
  --manifest $WORK/olaf-v4-popular-dev/grouped.json \
  --work-dir $WORK/grouped-check --cache-size-gb 0.46 \
  --distortions endpoints --durations 20 --strategies robust \
  --robust-peak-power 0.00001
```

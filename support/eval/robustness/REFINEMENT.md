# Fractional peak coordinates

A controlled development test estimated a fractional offset along each axis using the quadratic vertex through three neighboring log powers. It left flat, invalid, boundary and tied peaks on the grid. It kept the C detector and set of peaks fixed within each resolution. The experiment does not change the stored hash.

Every one of the ten local reference files supplied a 14-second reference cut at 20 seconds. A 10-second excerpt starting 2.003 seconds into that cut was transformed with speed, tempo or pitch at factors 0.9 and 1.1. The nonintegral hop offset tests temporal rounding. The frequency filter was 9, 13 or 17 bins wide at 24, 36 or 48 bands per octave. This holds the radius at 200 cents. The temporal filter remained 24 frames.

After mapping query coordinates back to the reference, the matcher selected unique pairs in order of increasing normalized distance. Percentages divide matched peaks by all detected query peaks across 60 trials per resolution. Each error column is the median of 60 within-trial medians over the wider matching window.

| Bands/octave | Refinement | Within 24 ms and 60 cents | Within 4 ms and 12.5 cents | Time error (ms) | Pitch error (cents) |
|---:|---|---:|---:|---:|---:|
| 24 | Grid | 72.68% | 7.96% | 5.00 | 15.00 |
| 24 | Frequency | 73.03% | 27.47% | 5.00 | 2.93 |
| 24 | Time | 72.81% | 7.72% | 4.58 | 15.00 |
| 24 | Both | 73.17% | 29.68% | 4.59 | 2.98 |
| 36 | Grid | 74.18% | 17.21% | 5.00 | 1.66 |
| 36 | Frequency | 74.40% | 29.26% | 5.00 | 2.01 |
| 36 | Time | 74.24% | 21.22% | 4.69 | 1.66 |
| 36 | Both | 74.46% | 32.91% | 4.69 | 2.01 |
| 48 | Grid | 71.75% | 21.81% | 5.00 | 7.40 |
| 48 | Frequency | 71.74% | 27.53% | 5.00 | 1.73 |
| 48 | Time | 71.81% | 23.74% | 4.93 | 7.40 |
| 48 | Both | 71.80% | 30.24% | 4.96 | 1.73 |

The biggest improvement came from fractional frequency coordinates at 24 bands per octave. Timing improved modestly. The tight criterion is sensitive to how the specific factors line up with the grid. For example, a 10% pitch increase falls close to five whole bins at 36 bands per octave. The median pitch error there slightly worsened with interpolation. The results describe peak precision. Whether quantizing refined differences improves retrieval or final recognition requires another experiment with a separate extraction profile.

Run from the root with a built CLI and the ten local files. The script outputs CSV to standard output and discards generated audio on exit.

```sh
python3 -B support/eval/robustness/refinement.py --transform-ffmpeg /usr/local/bin/ffmpeg > /tmp/olaf-peak-study.csv
```

## One more bit of frequency information

The [bit experiment](bit_study.py) tested a possible refinement without modifying the production hash. It quantized the interpolated endpoint frequency displacement to the nearest half-band and retained the low bit. It replayed the same 60 transformations against the ten 14-second excerpts at 24 bands per octave. A third variant allowed either bit value if the query was within 0.1 band of a bit transition.

| Matching rule | Candidate occurrences | Query fingerprints with a correct anchor | Retained correct anchors |
|---|---:|---:|---:|
| Existing geometry neighborhood | 1,872,404 | 39,150 | 100% |
| Require equal bit | 995,857 | 28,151 | 71.91% |
| Allow either bit near transitions | 1,342,690 | 33,864 | 86.50% |

An anchor is counted once per query fingerprint when any occurrence matches the source within four hops (32 ms) of the expected time. The denominator for the last column is 39,150 recoverable fingerprints out of 131,655 total. The probe counts raw neighborhood occurrences before range suppression, context filtering or scoring. It simulates a filter, so it cannot establish a wall-time improvement or final recognition rate. The cost in lost support argues against making this bit mandatory without further testing.

```sh
python3 -B support/eval/robustness/bit_study.py --transform-ffmpeg /usr/local/bin/ffmpeg > /tmp/olaf-bit-study.csv
```

## Additional comparisons and fourth peaks

Repeating the 60-query test with the same 1,872,404 occurrences and 39,150 recoverable query fingerprints gave the following proportions. Each percentage compares with unmodified geometry.

| Rule | Candidates retained | Correct anchors retained | Candidates retained with fallback | Correct anchors retained with fallback |
|---|---:|---:|---:|---:|
| A above B in frequency | 100% | 100% | 100% | 100% |
| First time gap longer than second | 96.35% | 97.77% | 100% | 100% |
| A stronger than B | 57.41% | 93.12% | 73.85% | 99.05% |
| Fourth peak | 1.67% | 41.28% | 33.84% | 63.07% |

The direction comparison duplicates the sign of d+e. The gap comparison duplicates the test r>32 for the current 64-hop maximum. For these columns the fallback accepts either ordering within one query band or two ratio units of a tie. Power uses the observed first and middle peak powers, accepting either ordering when the stronger query peak has at most twice the power of the weaker one. This is roughly 3 dB. The fourth peak is the strongest additional interior peak at least four hops from each selected time and within one octave of the first frequency. Its relative frequency and normalized time must agree to one band and two ratio units respectively. Fallback retains the candidate if either triplet lacks a fourth peak.

The power comparison provided the best retention among the tested rules that reduced candidate volume substantially. Gain invariance alone does not ensure stability through noise, acoustics or compression. Validate these conditions and end-to-end search before changing the persisted key. These results concern one selection rule for a fourth peak. They do not measure other quad algorithms.

Re-run bit_study.py with `--feature direction`, `--feature gaps`, `--feature power` or `--feature quad`.

## Accounting for slow Gabor bands

The vendored grid selects the most recent coefficient using the integer sample index shifted by the band's native step exponent. At 24 bands per octave the lowest selected bands update every 512 samples (32 ms), so four consecutive 8 ms outputs can contain the same value. At 36 and 48 bands per octave the lowest bands update every 1,024 samples (64 ms). A repeated value is not independent timing evidence.

The diagnostic axis now includes `native_step_samples`. For bands where the native interval exceeds the hop, the experiment fits the time vertex using the preceding and following native coefficients at their actual separation. It retains the grid location if either neighbor is unavailable or the center is off the native update boundary. For faster bands the nearest available points are on the 8 ms output grid. Frequency interpolation is held fixed in this comparison.

| Bands/octave | Time support | Within 24 ms and 60 cents | Within 4 ms and 12.5 cents | Median time error (ms) |
|---|---|---:|---:|---:|
| 24 | Adjacent frames | 73.17% | 29.68% | 4.59 |
| 24 | Distinct updates | 73.65% | 29.95% | 4.46 |
| 36 | Adjacent frames | 74.46% | 32.91% | 4.69 |
| 36 | Distinct updates | 75.51% | 36.19% | 4.52 |
| 48 | Adjacent frames | 71.80% | 30.24% | 4.96 |
| 48 | Distinct updates | 73.34% | 32.32% | 4.82 |

The new variant is measured offline in refinement.py. Only diagnostic output constructs an additional analyzer to read band intervals. Store, query and streaming use the original integer peaks.

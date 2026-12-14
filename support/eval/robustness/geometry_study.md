# Geometric retrieval before verification

This development probe compares two ways of finding the same source anchor.
At 24 bands per octave and ten indexed tracks, neighboring cells recovered
**38.75%** of query fingerprints, versus **14.68%** with exact geometry.
The extra recovery cost about 24 times as many candidate occurrences.
These are fingerprint-level measurements from one source excerpt. They do
not estimate identification accuracy, false positives or large-index behavior.

## Reproduction

Run from the repository root with the ten Olaf reference files, a C compiler,
FFmpeg and an FFmpeg build providing Rubber Band. The recorded run used
FFmpeg 9.1 for source decoding and FFmpeg 8.0 for transformations.

```sh
python3 support/eval/robustness/geometry_study.py --transform-ffmpeg /usr/local/bin/ffmpeg > /tmp/geometry.csv
```

The [recorded counts](geometry_study.csv) cover 56 combinations. The script
first indexes recording 11266 alone, then adds the other nine. It reuses
the same mono 16 kHz PCM for each index. Queries use seconds 69–89 of that
recording, unchanged or transformed by playback speed, tempo or pitch at
0.9 and 1.1. The endpoint convention is reference time = 69 s + query
time multiplied by the tempo factor. The extraction settings use a 128-sample
hop, 100–4,000 Hz, reference frequency 440 Hz, a 9-bin by 24-frame
neighborhood, power threshold 0.00001 and the invariant triplet strategy.
The frequency neighborhood stays fixed in bins, so its physical bandwidth
narrows as resolution rises.

Exact retrieval uses the full geometry prefix with all possible context bits.
Nearby retrieval traces the production matcher range requests through a
test-only wrapper, including its parity pruning. The two paths issue one
and seven scans per fingerprint respectively. Both suppress ranges beyond
1,024 occurrences. The probe counts a query fingerprint as recovered once
if any unsuppressed hit has the correct recording and falls within four hops
(32 ms) of the expected reference anchor. This proxy includes coincidental
hits and excludes no-match fingerprints from the numerator only. It measures
retrieval before local context filtering, consensus and scoring.

## Resolution and index size

Recovery and hits per fingerprint pool counts across the seven variants.
Peak and fingerprint density divide index totals by indexed seconds.
Size is the logical LMDB data file length, excluding the lock file and CLI
metadata. The one-track and ten-track indexes contain 98.2 and 1,509.2
seconds respectively.

| Bands/octave | Tracks | Peaks/s | FP/s | MiB | Exact recovery | Exact hits/FP | Nearby recovery | Nearby hits/FP |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 12 | 1 | 25.0 | 67.0 | 0.34 | 17.02% | 0.64 | 35.59% | 11.91 |
| 12 | 10 | 27.7 | 89.8 | 13.11 | 17.02% | 10.08 | 35.59% | 233.47 |
| 24 | 1 | 43.7 | 199.5 | 0.81 | 14.68% | 0.48 | 38.75% | 8.84 |
| 24 | 10 | 47.0 | 215.6 | 30.80 | 14.68% | 5.66 | 38.75% | 136.69 |
| 36 | 1 | 56.2 | 270.6 | 1.03 | 15.22% | 0.36 | 40.78% | 5.53 |
| 36 | 10 | 64.3 | 307.0 | 44.09 | 15.22% | 3.92 | 40.78% | 89.18 |
| 48 | 1 | 67.6 | 327.3 | 1.16 | 12.26% | 0.27 | 37.00% | 3.93 |
| 48 | 10 | 73.4 | 351.4 | 50.55 | 12.26% | 2.47 | 37.00% | 58.70 |

No range exceeded the suppression limit and no candidate history overflowed.
The extra references increased retrieval cost without changing source-anchor
recovery. At ten tracks the highest recovery was at 36 bands per octave.
That index used 43% more space than the 24-band index. All four settings
exceeded the exploratory density target of 20 fingerprints per second.

## Transformation breakdown at 24 bands per octave

| Query | Exact recovery | Nearby recovery |
|---|---:|---:|
| Original | 75.44% | 91.43% |
| Speed ×0.9 | 3.01% | 30.70% |
| Speed ×1.1 | 4.71% | 34.94% |
| Tempo ×0.9 | 6.32% | 25.82% |
| Tempo ×1.1 | 7.64% | 31.60% |
| Pitch ×0.9 | 3.19% | 28.71% |
| Pitch ×1.1 | 2.76% | 28.63% |

The nearby search recovered more anchors in every condition. A subsequent
density study should vary the peak neighborhood in cents and the per-anchor
fanout independently, recording total candidate volume per second alongside
final identification and localization.

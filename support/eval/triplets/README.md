# FFT triplet screening

This is an offline experiment. Production presets and cache formats remain unchanged.
The seed-42 [screen](local.json) covers 131 configurations. The three CLI records
are the original release, sparse and adaptive builds, in that order. All use
the same 100 recordings, 195.215 indexed minutes and 1,000 queries.

| CLI | Generated | data.mdb bytes | MB/min | TP | TN | FP | FN | Right work /800 | Simulated acoustic /80 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Current 2/4 | 305589 | 32931840 | .1687 | 699 | 199 | 1 | 101 | 750 | 68 |
| Sparse 1/4 | 168979 | 18317312 | .0938 | 694 | 200 | 0 | 106 | 745 | 58 |
| Adaptive 1–2/6 | 235773 | 24870912 | .1274 | 704 | 199 | 1 | 96 | 753 | 66 |

The database measurements used one CLI store worker, isolated homes and explicit
work IDs in manifest order. They include free pages and metadata. Page allocation
varies between runs. Sparse uses ±2 frames and four votes. Adaptive requires
the second target magnitude product to reach half the first, then queries
with ±3 frames and five votes. Both clamp searches within the time field.

Adaptive saved 24.5% and visited 677883 entries in replay versus 1059715.
Query fingerprints grew from 406468 to 501306. Its false positive changed
identity. Paired 95% bootstrap intervals over 2,000 resamples of indexed
works span −0.375 to +1.5 percentage points for localization and −0.375 to
+1.25 for identification. These are development results on the tuning set.
Sparse met the one-point aggregate allowance but lost 10 simulated acoustic hits.
Keep the current default pending independent validation and scaling.

## Physical playback

[Paired replay](ota_results.json) used 49 original-speed captures across three
separate physical playback sessions. Sessions can share recordings.
Each row used 38 indexed and 11 withheld queries. The controlled precision
comparisons use the same 2/4 selector and six votes.

| Variant | Digital TP | Physical TP | Physical FP |
|---|---:|---:|---:|
| Default | 38 | 29 | 1 |
| Full integer anchor | 38 | 27 | 1 |
| Half-bin anchor | 38 | 27 | 1 |
| Quarter-bin anchor | 38 | 26 | 0 |
| Half-bin all | 37 | 24 | 1 |
| Quarter-bin all | 36 | 17 | 0 |
| Sparse | 38 | 27 | 1 |
| Adaptive | 38 | 29 | 1 |

Extra precision reduced acoustic repeatability. The all-peak variants also
tighten both frequency differences. The sample is too small to infer an
improvement in false-positive rate. Keep coarse frequency quantization.

## Reproduce

From the repository root with C, C++17, Python 3.10+, FFmpeg and the
[seeded audio cache](../README.md), choose a scratch directory outside Git.
Use the actual fixture subdirectory containing manifest.json.

```sh
lab=support/eval/triplets
work=$(mktemp -d)
sh "$lab/build.sh" "$work"
python3 -B "$lab/prepare.py" "$work" "$fixture"
python3 -B "$lab/sweep.py" "$work/100"
python3 -B "$lab/report.py" "$work/100" > "$work/screen.json"
python3 -B "$lab/ota.py" "$work" /path/to/session/captures.json > "$work/ota.json"
python3 -B "$lab/test_replay.py"
```

For CLI verification run trial.py with a fresh build directory, adding
--adaptive for the second selector. Use each resulting zig-out/bin/olaf
with fft_baseline.py --evaluate-only --binary and the original cache.
Pass the three baseline JSON files in table order after the cohort argument
to report.py. Trial binaries use incompatible extraction settings and must
only run against disposable indexes. The trial builder expects Zig dependencies
already fetched and uses the committed checkout at HEAD.

### Independent scale runs

Use the same native architecture format (little-endian int32 and float32)
for the 100 fixture directory. Build the helpers on the target machine.
Freeze the file list and run the following for n=5000 and n=25000 separately.

```sh
find "$music" -type f -print0 > "$work/paths"
python3 -B "$lab/prepare.py" "$work" "$work/100" --size "$n" --seed "$((42+n))" --paths "$work/paths" --jobs 2
python3 -B "$lab/sweep.py" "$work/$n" --shortlist "$lab/shortlist.json"
python3 -B "$lab/report.py" "$work/$n" > "$work/$n.json"
```

Each cohort retains the original 100 references and adds distinct four-minute
PCM excerpts as distractors. The original queries stay fixed. A first-300-peak
overlap check screens potential fixture duplicates. It cannot exclude all
alternative masters. Cohorts may overlap. Re-run with the same arguments
to resume from the last accepted recording. Keep paths, traces and raw
manifests private. Reuse the peak traces across selectors and hashes.
Regenerate them if changing peak detection, the FFT or the 33-frame batch
schedule. The shorter time windows only constrain candidate edges.

### Reading replay results

Policy arrays contain stored limit, query limit, target reuse cap (0 unlimited),
selection, hash, radius, maximum time and frequency distances, and search mode.
Selection 0 ranks by product, 1 avoids sharing a target with the top choice,
2 allows sharing at half strength, and 3–11 require a reference-side ratio of
(selection − 2)/10. Diversity and reuse screen the best eight candidates.
Hash 0 is the existing format, 1 retains the integer anchor, 2 and 3 use
two-bin and single-bin differences, 4 adds the intermediate time in five-hop
steps, 5–6 use interpolated half/quarter anchors, 7–8 apply these to all
frequencies and 9 expands duration to seven bits. Search 0 is unrestricted,
1 clamps, 2 skips overflowing ranges, 3 counts one vote per query frame
within each offset bucket. Thresholds 3–9 reuse the same vote totals.

Replay uses sorted unique postings in memory. Ties and timestamp rounding
can differ from the CLI (700 vs 699 baseline TP). Visits count candidate
occurrences. Pairs include within-work repeats. Milliseconds exclude FFT,
decoding and disk access. Index seconds include construction, one LMDB
transaction and sorting. Replay LMDB bytes exclude CLI metadata and repeated
commits. They cannot substitute for measured production database size.

The static prototype stores a directory every 256 postings, delta-coded keys
and five-byte postings (19-bit work, 21-bit frame). The benchmark maps the
file and checks every decoded posting. The default required 2024406 bytes and
adaptive 1571586 bytes on this fixture, excluding recording metadata. Range
latency, online updates, compaction and delta overlays remain unmeasured.

## Interim scale check

The [500-work replay](checkpoint500.json) adds the first 400 accepted
four-minute distractors from the 5k manifest (seed 5042) to the original
fixture. The reference and query files are identical across policies.

| Selector and vote threshold | Localized | Right work | Held-out accepts /200 | Postings visited |
|---|---:|---:|---:|---:|
| Current, 6 | 701 | 749 | 6 | 8994118 |
| Sparse, 4 | 694 | 744 | 12 | 2613126 |
| Adaptive, 5 | 702 | 753 | 12 | 5597100 |
| Adaptive, 6 | 692 | 738 | 3 | 5597100 |

Both leading candidates fail the false-positive criterion at their tuned
thresholds. Six votes costs adaptive 11 recording identifications relative
to the control, beyond the eight allowed. Inspect potential duplicate
material among new hits before drawing population-level conclusions.
These are screening counts and do not establish 300k capacity.

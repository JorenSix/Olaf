# FFT triplet screening

## Low-anchor precision and lookup

Run the current FFT triplet defaults from a prepared cohort directory with
`"$work/replay" 2 4 0 0 126 124 33 128 11 --pressure 2500`. Code 126
adds bit 11 for the first gap when the anchor is below bin 16. Radius
code 124 caps the 2/4 lookup at one hop for those anchors when both
gaps are below 32 bins. The optional argument after `--pressure` sets
the collision limit. Omitting it preserves the historical 2,000 cap for
earlier experiments.

## Votes split over two offset cells

The matcher groups offsets in cells of four hops. An alignment near a cell
boundary splits its votes. Compare rules for joining adjacent cells with
`"$work/replay" 2 4 0 0 126 124 33 128 11 --join 2500` in a prepared cohort.
Each output line has the rule, query, expected recording, expected offset in
samples, winner, winning offset in hops, votes and whether the winner is joined.

Localized queries out of 800 and false positives out of 200 held-out queries,
for three independent selections from a private library. Seeds 42 and 43 were
used to choose the rule. Seed 44 was only evaluated afterwards. The last two
columns add 9,000 FMA clips of 30 seconds to the seed 44 index.

| Rule | Seed 42 | FP | Seed 43 | FP | Seed 44 + FMA | FP |
|---|---:|---:|---:|---:|---:|---:|
| control, separate cells | 696 | 0 | 708 | 0 | 703 | 5 |
| whole, add the complete neighbor | 721 | 1 | 727 | 1 | 714 | 13 |
| window+0, best four hops | 714 | 1 | 718 | 1 | 709 | 9 |
| window+1, one extra vote | 710 | 0 | 717 | 1 | 709 | 5 |
| strengthen, the production rule | 704 | 0 | 715 | 0 | 707 | 5 |

The production rule only strengthens a cell that passes every threshold alone.
It cannot admit a recording that separate cells reject. The production CLI
localized 704, 716 and 711 queries for the three seeds, against 696, 708 and
706 before, without false positives. Nearly all gains are speed and tempo
changes. The offset comes from the earlier cell because such changes move
later votes. Recording recall does not change.

## Same-bin power and adaptive lookup

The [1,000 and 5,000 recording results](same_bin.json) use the seed-42
queries. Both cohorts use the first N references of the cached 5,000
recording cohort. Each row uses six votes and the same 2/4
triplet selection. To replay from a prepared cohort, run the following
with the cohort as the working directory.

```sh
"$work/replay" 2 4 0 0 0   5 33 128 11 --pressure   # original
"$work/replay" 2 4 0 0 0  24 33 128 11 --pressure   # adaptive radius only
"$work/replay" 2 4 0 0 127 24 33 128 11 --pressure  # previous 2/4 default
```

Hash code 127 compares first and last peak power in the same bin.
Radius code 24 selects ±2 hops for equal encoded gaps and ±4 otherwise.
At 5,000 recordings, unrelated hits per query second fell from 9,983 to
5,808 before truncation. Held-out false positives fell from 25 to 18.
Correct localizations fell from 701 to 697 of 800, correct recording IDs
rose from 744 to 745, and wrong-work matches rose from 2 to 6. The 49
physical OTA decisions were unchanged across three separate small indexes.
Replay and the production CLI can differ on ties. The [CLI baseline](../fft_baseline.json)
uses 100 references.

## Historical experiments

The following screens predate the change. To reproduce the disposable
CLI trials, fetch the history containing commit `0efd68d`.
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

## Voting and memory-constrained selection

[CLI and physical results](compact.json) and [28 replay variants per cohort](voting.jsonl)
use the same cached inputs as the preceding experiments. Both replay cohorts
ran locally in this comparison. Unordered vote ties can change across hosts.

The compact trial keeps the existing two best reference triplets and drops
the weaker if its target magnitude product is below 60% of the stronger.
The query retains four probes. Keep coarse frequency fields, clamp the
search to ±3 frames and require four votes spanning one second of reference
time. This uses the existing first and last timestamps. The extra score
comparison runs only when indexing. No additional persistent fields,
buffers, hash tables or query probes are required. The experimental CLI
changes only a disposable build. ESP32 uses pairs with a different hop
and already has the four-vote and one-second settings. The physical tests
use desktop triplet replay, not device measurements.

| Measurement | Default | Compact |
|---|---:|---:|
| CLI MB/min, one writer | .1687 | .1209 |
| Stored fingerprints generated | 305589 | 223748 |
| Query fingerprints | 406468 | 406468 |
| CLI localized /800 | 699 | 700 |
| CLI correct recording /800 | 750 | 746 |
| CLI held-out accepts /200 | 1 | 0 |
| Simulated acoustic /80 | 68 | 69 |
| Tempo /80 | 53 | 49 |
| Physical replay /38 | 29 | 30 |
| Physical held-out accepts /11 | 1 | 1 |
| Local 500 replay localized /800 | 699 | 699 |
| Local 500 replay correct recording /800 | 749 | 746 |
| Local 500 replay held-out accepts /200 | 6 | 6 |
| Local 500 replay visits | 8994118 | 4694163 |

The one-second threshold precludes matches spanning less than one second.
The shortest clean tests were 3 seconds. Keep the candidate experimental
pending larger cohorts and independent validation. Reduced visits measure
candidate pressure, not RAM or CPU savings on hardware.

Replay-only search modes 4 and 5 group query anchors by frame and frequency
bin and count each once per recording and offset. Mode 5 additionally
requires a 32-hop span. Mode 6 skips ranges over 32 postings. Mode 8 weights
each hit by 4, 3, 2 or 1 for ranges of at most 4, 16, 64 or more postings.
Mode 7 takes the strongest such weight per anchor. Modes 9 and 10 use
ordinary votes with minimum reference spans of 32 and 125 hops. Hash 10
adds the middle point's relative time in thirds. These screening modes
use desktop scratch. They do not enter the embedded build.

On 500 works with the earlier adaptive 1–2/6 selector, five distinct
anchors removed all six control false positives but lost ten recording
identifications. Skipping frequent ranges at five votes lost 25.
Weighted anchor support at ten quarter votes identified 757 with six
false positives but adds bookkeeping and requires more query probes.
The compact trial prioritizes the simpler existing time check.

After preparing the cohorts above, reproduce from the repository root.

```sh
python3 -B "$lab/voting.py" "$work" 100 500 > "$work/voting.jsonl"
python3 -B "$lab/ota.py" --voting "$work" /path/to/session/captures.json
python3 -B "$lab/trial.py" "$work/compact-cli" --compact
python3 -B "$lab/measure_store.py" "$work/compact-cli/zig-out/bin/olaf" "$fixture"
```

Use the same CLI with fft_baseline.py --evaluate-only as above. For the
500-work checkpoint take the first 400 accepted distractors from the
seed-5042 run. Pass --compact-only to voting.py for just the control and
compact policy. Read threshold 6 for the control and 4 for compact.

## Timing precision and collision pressure

[Timing results](timing_results.json) include 17 alternative timing codes
and two controls on 100 and 500 references, plus five 5k replays.
All comparisons use the same 9747.143 seconds of query audio. The diagnostic
counts occurrences from other recording IDs across the entire lookup range
before truncation. All hits count for held-out queries. Recognition still
uses the configured default 2000-result limit. The additional diagnostic
scan is offline only. Counts include repeated music across recordings.

| 5k replay | Unrelated hits/s | Truncated ranges | Identified /800 | Localized /800 | FP /200 | Physical TP /38 |
|---|---:|---:|---:|---:|---:|---:|
| Default | 9983 | 10110 | 746 | 698 | 38 | 29 |
| Compact | 5206 | 4241 | 745 | 698 | 29 | 30 |
| Compact + tail24 | 4413 | 3081 | 742 | 696 | 25 | 29 |
| Compact + thirds | 3241 | 1573 | 738 | 694 | 20 | 28 |
| Compact + imbalance4 | 954 | 83 | 700 | 664 | 5 | 24 |

Physical TP comes from separate paired playback sessions with small indexes.
All five had one false positive among 11 held-out captures. Default and
tail24 decisions agreed on every capture. Compact recovered one more.
The physical sample was used for screening and cannot establish equivalence.

The timing variants keep the compact selector and frequency fields. Modes
11–12 bucket the first gap in 8 or 4 hops starting at two. Modes 10, 13
and 14 quantize its share of total duration into thirds, quarters or
eighths. Modes 15–16 encode the absolute gap difference in four-hop
steps or the shorter gap in five-hop steps. Modes 17–22 replace gap
ordering with three categories centered on equal gaps. Modes 23–25
keep the order flag and set one spare bit when the absolute difference
reaches 16, 20 or 24 hops. At 8 ms per hop, tail24 tests 192 ms.
This needs only integer arithmetic and no additional storage fields.
Experimental keys require rebuilding indexes. Do not mix trial binaries
with production indexes or fingerprint caches.

To reproduce, rebuild the helpers and use the same fixture as above.
The optional --modes filter selects hash IDs including 0 for both controls.
The fixture file can be reduced to the fixture digest and each case's
file, kind, start and samples when moving between machines.

```sh
python3 -B "$lab/timing.py" "$work/replay" "$fixture/manifest.json" "$work/100" "$work/500"
python3 -B "$lab/timing.py" "$work/replay" "$fixture/manifest.json" "$work/5000" --modes 0 10 15 25
python3 -B "$lab/ota.py" --timing "$work" /path/to/session/captures.json
python3 -B "$lab/trial.py" "$work/tail-cli" --tail24
REPLAY="$work/replay" python3 -B "$lab/test_timing.py"
```

The isolated tail24 CLI on 100 references measured .1193 MB/minute
(23281664 bytes), 696 localized, 742 correctly identified, 69/80 simulated
acoustic hits and zero held-out accepts. The one-point recording recall
allowance is exhausted. At 5k, 25 of 200 negatives still matched. Keep
the default pending further validation.

## Temporal coverage and crowded lookup ranges

The [coverage experiment](coverage_results.json) replays the tail24 selector
with four votes spanning at least 125 reference hops (one second). It keeps
all candidate offset buckets with at least three votes so a lower-ranked
qualifying result can win after filtering. Ties follow replay iteration order.

Rebuild the helpers and run the following against prepared cohorts.

```sh
python3 -B "$lab/coverage_eval.py" --binary "$work/replay" "$work/100" "$work/500" "$work/5000" > "$work/coverage.json"
python3 -B "$lab/ota.py" --coverage "$work" /path/to/session/captures.json
REPLAY="$work/replay" python3 -B -m unittest discover -s "$lab"
```

Each cohort uses five range policies. Zero retains the existing replay limit
of 2000 hits. Positive values skip a complete lookup range above that size.
Negative values allow crowded ranges to update only existing candidates.
Candidate counts are distinct recording and offset buckets, summed over
queries or reported as the maximum for one query. Visits count postings
examined during voting. LMDB would also need to detect crowded ranges.
The offline sorted array can do this with a single look-ahead.

The additional rules use these quantities.

- span measures the distance in hops from the earliest to the latest
  reference timestamp. One hop is 8 ms.
- regions and fine count occupied bits in a 16-bit mask with 64-hop and
  32-hop query intervals respectively. The mask wraps after 16 intervals.
- frames counts successive changes of query frame, including the first
  frame. It is not a set of unique frames when repeated batches overlap.
- rare, medium and cool count votes from ranges containing at most
  64, 256 and 1024 postings respectively. The suffix specifies the minimum.
  These checks retain other votes for ranking.
- votes changes only the minimum total. In all cases a rejected candidate
  leaves the next eligible one available.

The diagnostic counters live only in desktop replay. The current matcher
already stores both span endpoints. Its six 32-bit fields and one 64-bit key
leave no spare alignment gap on the usual layouts. A new mask could therefore
increase the candidate allocation by more than its two-byte payload.

### 5000-recording replay

| Rule | Identified /800 | Localized /800 | FP /200 | Physical TP /38 | Peak candidates |
|---|---:|---:|---:|---:|---:|
| tail24 control | 742 | 696 | 25 | 29 | 191798 |
| Two-second span | 714 | 686 | 21 | 28 | 191798 |
| Three 512 ms regions | 735 | 691 | 19 | 28 | 191798 |
| Skip ranges above 256 | 713 | 675 | 4 | 29 | 39568 |
| Skip ranges above 1024 | 734 | 693 | 13 | 29 | 106791 |
| Update only above 1024 | 740 | 695 | 19 | 29 | 106791 |
| Update only above 1024 plus frames3 | 740 | 695 | 15 | 29 | 106791 |

Physical playback used separate small indexes with one false positive among
11 negatives for the control and last rule. The 1024 threshold has little
opportunity to fire there. This does not measure large-index OTA or ESP32 RAM.

Of 25 control false accepts, 22 had four or five votes. Twenty-one had no
support from a range of at most 64 postings. Three recording IDs each won
twice for the same held-out source, with inconsistent relative offsets across
those excerpts. These counts do not exclude duplicate musical material.

The last rule reduces total candidate entries from 38236663 to 24856997
but still visits 39792637 postings. Peak entries fall 44.3%. These are
candidate counts, not actual heap measurements. False positives remain
7.5% and the rule is experimental. Keep production defaults unchanged.

## Extra hash bits with production temporal coverage

The [refinement screen](refinement_results.json) compares relative magnitude,
frequency span and temporal asymmetry. This experiment uses the merged
FFT triplet policy. All variants store two and probe four triplets per anchor
at most. They search ±5, require six votes across three frame runs and only
update existing candidates for ranges returning more than 1024 postings.
In particular, the earlier compact timing experiments used different
selection and acceptance settings. Compare each variant to its own control.

Only high hash bits change. The original 34 low bits, including the duration
field, remain intact. Each triplet has an anchor A followed by targets B and C.

| Feature | Definition |
|---|---|
| mag6 | Bits 34–35 compare B and C power. Encode B dominant, C dominant or similar. Dominance requires strictly more than 4× power. |
| span16 | Bits 36–41 hold the difference between the highest and lowest of all three frequency bins, divided by 16 and rounded down. |
| tail24 | Bit 42 marks adjacent time gaps differing by at least 24 hops (192 ms). |

The first eight rows per cohort cover every subset of these features.
Sensitivity tests use power ratios 2, 4, 8 and 16 (roughly 3, 6, 9 and
12 dB), and span widths of 8 and 32. The within8, within16 and within32
variants encode a neutral magnitude relationship when the two targets are
more than 8, 16 or 32 bins apart. One bin is 15.625 Hz. The final combination
was selected after looking at OTA results and needs independent validation.

Each replay counts unrelated postings across the full range before the
2000-result limit. Reduction is relative to the control at the same index
size. One positive requires the indexed recording and a start within 64 ms.
Physical playback sessions use their own small reference sets. The same
captures are scored in the same order, so per-session decisions are paired.
These measurements do not represent physical playback against a 5k index.
No raw audio, paths or private peak traces are included.

Rebuild the helpers first. The fixture and scratch paths follow the earlier
examples. Pass all capture sessions as separate arguments.

```sh
sh "$lab/build.sh" "$work"
python3 -B "$lab/refinement.py" "$work/replay" "$fixture/manifest.json" "$work/100" "$work/500"
python3 -B "$lab/refinement.py" "$work/replay" "$fixture/manifest.json" "$work/5000" --primary --also within8-mag3 within32-mag3 within8-mag3+span8
python3 -B "$lab/ota.py" --refinement "$work" /path/to/session/captures.json
python3 -B "$lab/trial.py" "$work/near-cli" --near-span
REPLAY="$work/replay" python3 -B -m unittest discover -s "$lab"
```

The trial modifies an isolated copy for the within8-mag3+span8 CLI
comparison. Use a disposable HOME and a fresh index. Its hash keys are
incompatible with production even though they fit in the current key type.

### Results with 5,000 references

The same 800 positive and 200 negative queries run against each index.
The acoustic column is a subset of the positive queries. The last column
comes from 38 positive physical captures across three separate sessions.
Every variant below also triggered one false positive among the 11 physical
negative captures.

| Extra fields | Fewer unrelated hits | Localized /800 | Identified /800 | FP /200 | Acoustic /80 | Physical /38 |
|---|---:|---:|---:|---:|---:|---:|
| Control | — | 701 | 744 | 25 | 66 | 29 |
| Magnitude | 51.0% | 687 | 737 | 18 | 61 | 26 |
| Span | 1.8% | 702 | 744 | 24 | 67 | 29 |
| Asymmetry | 15.5% | 698 | 743 | 24 | 67 | 28 |
| Magnitude + span | 52.0% | 687 | 736 | 18 | 61 | 26 |
| Magnitude + asymmetry | 58.5% | 687 | 737 | 16 | 60 | 26 |
| Span + asymmetry | 17.1% | 699 | 742 | 24 | 67 | 28 |
| All three | 59.3% | 687 | 736 | 16 | 60 | 26 |
| within32-mag3 | 50.8% | 692 | 738 | 15 | 61 | 28 |
| within8-mag3 | 12.8% | 698 | 744 | 22 | 65 | 29 |
| within8-mag3+span8 | 15.6% | 698 | 743 | 21 | 65 | 29 |

Keep the current default. Unrestricted magnitude accounts for most of the
collision reduction and the entire physical recall loss of the three-field
combination. Span adds little given the existing frequency differences.
For a larger independent test, start with within8-mag3 alone. It uses two
bits, preserves all 49 physical decisions here and retains 744 recording
identifications. The small physical sample was used in candidate selection.

A separate 100-reference CLI check of within8-mag3+span8 reproduced all
49 production decisions on physical captures. It localized 696 of 800
queries versus 699 for production, with one false positive each. Replay
can differ slightly from the CLI in winner selection. The CLI generated
305,589 fingerprints in both cases. LMDB grew from 0.1687 to 0.1701 MB
per minute on this fixture. Fewer unrelated hits did not save storage.

# Olaf v4 fingerprinting algorithms

Olaf selects FFT triplets by default. Version 4 restores continuous FFT peak coverage. The desktop Zig CLI adds three constant-Q strategies. The C core uses a vendored copy of [gbr](../../src/vendored/gbr/UPSTREAM.md) and shares PFFFT with the FFT path. The Python wrapper, standard browser matcher and embedded sketches use FFT. The separate browser inspector lets you compare all five presets.

## Try Gabor in an isolated home

Build with Zig 0.17.1 after running `git submodule update --init --depth 1`. From the repository root, replace the example paths with a recording and an excerpt of it. Run the following in a subshell. It leaves the experiment in the printed temporary directory and keeps the normal Olaf index untouched.

```sh
zig build -Doptimize=fast
(
  export HOME="$(mktemp -d)"
  echo "$HOME"
  mkdir -p "$HOME/.olaf"
  echo '{"preset":"robust"}' > "$HOME/.olaf/olaf_config.json"
  zig-out/bin/olaf config
  zig-out/bin/olaf store /path/to/recording.mp3
  zig-out/bin/olaf query --format json /path/to/excerpt.mp3
  zig-out/bin/olaf print /path/to/excerpt.mp3 > "$HOME/features.jsonl"
)
```

Use a separate database and cache directory for each extraction profile. Change the preset before indexing. A mismatch requires a separate index or a rebuild from source audio. Rebuild earlier FFT indexes and caches from audio, including unmarked v3.4 data. The hash layout is unchanged, but the selected peaks and fingerprint combinations have changed. Avoid opening a new index with an older executable that ignores profiles.

| Preset | Spectrum | Fingerprint | Alignment | Initial support |
|---|---|---|---|---|
| olaf | FFT | Classic triplet | Offset | 6 matches across 3 query frame runs |
| olaf-lite | FFT | Classic pair | Offset | 6 matches |
| gabor-pair | Log | Ordered pair | Offset | 32 anchor frames |
| gabor-triplet | Log | Conventional triplet | Offset | 32 anchor frames |
| robust | Log | Normalized triplet | Affine | 6 anchor frames and score ≥0.05 |

Explicit settings override the preset. Start with the one-line file above because the full FFT example supplies explicit values. The supported combinations of `spectral_backend`, `fingerprint_strategy` and `matching_strategy` correspond to these five rows. Use `olaf config` to see the resolved settings. Legacy `number_of_eps_per_fp` still selects two or three peaks. For an FFT-only build use `zig build -Dgabor=false`.

## Choose a preset

- **olaf** is the default for large indexes and queries at their original speed and pitch. For each anchor Olaf ranks valid triplets by the product of the two target magnitudes. It stores up to two and probes up to four when querying. This gives queries more chances to find a stored combination without doubling the index. The matcher votes for a fixed time offset, so a tempo change can spread votes across offsets.
- **olaf-lite** uses the classic FFT pair hash. Two peaks give each key less geometric context, which can increase the number of candidate occurrences for common patterns.
- **gabor-pair** and **gabor-triplet** run fixed-offset matching on a constant-Q spectrum with 24 bands per octave. They help isolate the effect of using logarithmic frequency bands. The conventional hashes and offset matcher are sensitive to scale changes.
- **robust** uses a 36-band constant-Q spectrum, normalized triplets and affine verification. It allows tempo and pitch to vary independently. Searching neighboring hash cells and verifying anchors costs more work per query, especially for common geometries. Gabor analysis also buffers input before it emits frames.

### FFT triplet hash and lookup

When the first and last peaks occupy the same FFT bin, bits 9–10 record which has more than four times the power of the other (about 6 dB). Otherwise those bits stay zero. This uses the existing 34-bit key. Rebuild earlier FFT triplet indexes and caches from audio.

Olaf groups adjacent frequency gaps into four-bin intervals. In a 5,000-recording replay, anchors in bins 9–15 accounted for 16.6% of query fingerprints and 53.5% of unrelated hits. Discarding these anchors also lost useful matches. Instead, for anchors below bin 16, bit 11 distinguishes the two halves of the first four-bin interval. For example, gaps of 8 and 10 bins both encode as 2 in bits 22–27, but bit 11 separates them. Pairs and Gabor keys keep their previous encoding.

Lookup uses the two **coarse** gap codes, independently of bit 11. The table shows the default `search_range` of 4 hops.

| Triplet | Radius |
| --- | ---: |
| Anchor below bin 16 and both absolute gaps below 32 bins | ±1 hop |
| Other triplets with equal coarse gaps | ±2 hops |
| All other triplets | ±4 hops |

Equal coarse gaps halve the configured range, rounding down. The low-anchor rule then caps the result at one hop. Zero still requests an exact lookup. Changing the radius or collision limit alone does not require reindexing.

### FFT triplet coverage

For each recording and offset, consecutive hits from the same query anchor frame count as one run. A change of frame starts another run. Olaf requires three runs, or `min_match_count` runs if that setting is lower. All hits still contribute to the reported vote count. This check is independent of the minimum match duration.

The default `max_db_collisions` of 2,500 reserves 20,000 bytes for the classic matcher’s result buffer. The ESP32 preset keeps 50 entries (400 bytes). This buffer is allocated once per matcher.

A lookup returning more than 1,024 occurrences can update existing triplet candidates but cannot start new ones. The comparison uses the number of hits returned after applying `max_db_collisions`. Setting that limit to 1,024 or less disables the crowded-range check.

## Processing and diagnostics

```text
mono PCM → spectral frontend → power frames and original sample times
  FFT    → perceptual peaks   → classic hash     → offset votes
  gbr    → log-band peaks     → pair or triplet  → offset votes
                              → geometry prefix  → affine verification
```

Both Gabor paths use mono 16 kHz audio, an 8 ms hop (128 samples), a 440 Hz reference and a 100–4,000 Hz passband. The filter widths below are in bands and frames.

| Setting | Gabor pair and triplet | Robust |
|---|---:|---:|
| Bands per octave | 24 | 36 |
| Selected bands | 128 | 191 |
| Frequency filter | 9 | 13 |
| Time filter | 24 | 32 |
| Minimum peak power | 0.0001 | 0.00001 |

The [full robust configuration](../../support/eval/robustness/rc.json) stores up to two triplets per anchor and probes up to five at query time. Changing `robust_index_triplets`, resolution or peak filters requires a fresh database and cache. Adjust `robust_query_triplets`, `robust_lookup`, `min_match_count` or `min_score` without rebuilding.

The invariant key groups two relative frequency displacements and a normalized time ratio above the anchor band and span. Adaptive LMDB lookup first searches nearby time ratios and widens the search to adjacent frequency shapes when few occurrences return. The matcher checks all three points and refines an affine model from distinct anchor frames. A repeated passage can produce two plausible offsets. Check `ambiguous` and `alternative_reference_offset` when locating excerpts.

`olaf print` writes newline-delimited JSON with frequency metadata, profile, peaks and fingerprints. For Gabor, `native_step_samples` gives the coefficient interval of each band in the same order as `hz`. Low bands can repeat across several hops. Add `--verbose` for full spectra. Gabor JSON matches include time and pitch factors, pitch cents, reference offset in seconds, independent inliers, coverage and score. For a query position within the processed fragment, reference time equals `time_factor * query_time + reference_offset`. Faster playback increases both factors. Faster tempo increases only time factor. Higher pitch increases only pitch factor.

Robust score is a ranking statistic. Conventional strategies use counts. Enable `diagnostic_candidates` only in isolated evaluation runs because it relaxes acceptance filtering. Use homogeneous extraction profiles and scoring versions across REST backends.

## Measured retrieval

### Digital transformations

![Localized recognition by modification and duration](../v4-recognition.svg)

The 36-band `robust` profile identified and localized **2,398 of 2,700** queries within 64 ms on Hebe. Factors are applied to the query. A faster tempo shortens the output, while a positive duration change lengthens it at constant pitch. The pitch decrease and slower playback cases were the hardest in this run.

### Index size and false accepts

![Median and p95 query latency by index size, with counts of false accepts](../v4-query-scaling.svg)

At 5,000 references (333 hours of audio), the index used **1.84 GB** and processed **5.31 queries/s** with a **284 ms p95**. The matcher accepted **3 of 1,000** withheld queries (0.30%, one-sided 95% upper bound 0.77%). These results describe the separate four-minute benchmark. A reserved 40-second cohort was excluded during source-overlap screening before querying. See the [benchmark guide](../../support/eval/robustness/README.md) for reproduction.

### Physical playback

![Localized recognition counts for digital and microphone queries](../v4-physical-playback.svg)

The same 142 indexed takes included unchanged and digitally modified audio. `robust` localized **116/142** digital stimuli and **51/142** microphone recordings. The default `olaf` localized **25/142** and **18/142**, respectively, in this mixed set. The playback run used a MacBook microphone and mostly a quiet external speaker. Of 38 withheld acoustic takes, `robust` accepted zero and `olaf` accepted two. Several takes shared source material, so these counts describe the capture set. See the [capture guide](../../support/eval/robustness/OTA_MAC.md).

## Verification

```sh
zig build test --summary all
zig build -Doptimize=fast
python3 support/test/fft_baseline.py zig-out/bin/olaf
python3 support/test/run_v4_tests.py --sanitize
python3 -B support/test/diagnostics.py zig-out/bin/olaf
python3 support/test/olaf_v4_smoke.py zig-out/bin/olaf
python3 -B -m unittest discover -s support/eval/robustness/tests
```

The CLI smoke test uses the Olaf test dataset and requires FFmpeg with Rubber Band. Pass `--transform-ffmpeg /path/to/ffmpeg` if a separate build provides the filter.

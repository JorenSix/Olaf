# Olaf v4 fingerprinting algorithms

Olaf still selects the v3.4 FFT triplet algorithm by default. The desktop Zig CLI adds three constant-Q strategies. The C core uses a vendored copy of [gbr](../vendor/gbr/UPSTREAM.md) and shares PFFFT with the FFT path. The Python wrapper, browser and embedded integrations retain classic FFT behavior.

## Try Gabor in an isolated home

Build with Zig 0.17.1 and install FFmpeg on the executable search path. From the repository root, replace the example paths with a recording and an excerpt of it. Run the following in a subshell. It leaves the experiment in the printed temporary directory and keeps the normal Olaf index untouched.

```sh
zig build -Doptimize=ReleaseFast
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

Use a separate database and cache directory for each extraction profile. Change the preset before indexing. A mismatch requires a separate index or a rebuild from source audio. Unmarked v3.4 data remains accessible in FFT mode. Its historical parameters cannot be proven from its contents. Avoid opening a new index with an older executable that ignores profiles.

| Preset | Spectrum | Fingerprint | Alignment | Initial support |
|---|---|---|---|---|
| olaf | FFT | Classic triplet | Offset | 6 matches |
| olaf-lite | FFT | Classic pair | Offset | 6 matches |
| gabor-pair | Log | Ordered pair | Offset | 32 anchor frames |
| gabor-triplet | Log | Conventional triplet | Offset | 32 anchor frames |
| robust | Log | Normalized triplet | Affine | 6 anchor frames and score ≥0.05 |

Explicit settings override the preset. Start with the one-line file above because the full FFT example supplies explicit values. The supported combinations of `spectral_backend`, `fingerprint_strategy` and `matching_strategy` correspond to these five rows. Use `olaf config` to see the resolved settings. Legacy `number_of_eps_per_fp` still selects two or three peaks. For an FFT-only build use `zig build -Dgabor=false`.

## Choose a preset

- **olaf** is the default for large indexes and queries at their original speed and pitch. Three peaks provide more information per fingerprint than a pair. The matcher votes for a fixed time offset, so a tempo change can spread votes across offsets.
- **olaf-lite** uses the classic FFT pair hash. Two peaks give each key less geometric context, which can increase the number of candidate occurrences for common patterns.
- **gabor-pair** and **gabor-triplet** run fixed-offset matching on a constant-Q spectrum with 24 bands per octave. They help isolate the effect of using logarithmic frequency bands. The conventional hashes and offset matcher are sensitive to scale changes.
- **robust** uses a 36-band constant-Q spectrum, normalized triplets and affine verification. It allows tempo and pitch to vary independently. Searching neighboring hash cells and verifying anchors costs more work per query, especially for common geometries. Gabor analysis also buffers input before it emits frames.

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

The [full robust configuration](../eval/robustness/rc.json) stores up to two triplets per anchor and probes up to five at query time. Changing `robust_index_triplets`, resolution or peak filters requires a fresh database and cache. Adjust `robust_query_triplets`, `robust_lookup`, `min_match_count` or `min_score` without rebuilding.

The invariant key groups two relative frequency displacements and a normalized time ratio above the anchor band and span. Adaptive LMDB lookup first searches nearby time ratios and widens the search to adjacent frequency shapes when few occurrences return. The matcher checks all three points and refines an affine model from distinct anchor frames. A repeated passage can produce two plausible offsets. Check `ambiguous` and `alternative_reference_offset` when locating excerpts.

`olaf print` writes newline-delimited JSON with frequency metadata, profile, peaks and fingerprints. For Gabor, `native_step_samples` gives the coefficient interval of each band in the same order as `hz`. Low bands can repeat across several hops. Add `--verbose` for full spectra. Gabor JSON matches include time and pitch factors, pitch cents, reference offset in seconds, independent inliers, coverage and score. For a query position within the processed fragment, reference time equals `time_factor * query_time + reference_offset`. Faster playback increases both factors. Faster tempo increases only time factor. Higher pitch increases only pitch factor.

Robust score is a ranking statistic. Conventional strategies use counts. Enable `diagnostic_candidates` only in isolated evaluation runs because it relaxes acceptance filtering. Use homogeneous extraction profiles and scoring versions across REST backends.

## Measured retrieval

On Hebe, the 36-band profile identified and localized 2,398 of 2,700 queries against 5,000 four-minute music references. It accepted 3 of 1,000 withheld queries.

## Verification

```sh
python3 scripts/update_gbr.py --check
zig build test --summary all
zig build -Doptimize=ReleaseFast
python3 tests/fft_baseline.py zig-out/bin/olaf
python3 tests/run_v4_tests.py --sanitize
python3 -B tests/diagnostics.py zig-out/bin/olaf
python3 tests/olaf_v4_smoke.py zig-out/bin/olaf
python3 -B -m unittest discover -s eval/robustness/tests
```

The CLI smoke test uses the Olaf test dataset and requires FFmpeg with Rubber Band. Pass `--transform-ffmpeg /path/to/ffmpeg` if a separate build provides the filter.

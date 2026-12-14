# Olaf robustness experiments

Paths below use `$WORK` for scratch output outside the repository.

The [RC settings](rc.json) match the `robust` preset. The [validation lock](rc-lock.json) records digests for a separate, private evaluation of 3,700 query recipes at 5,000 and 7,500 indexed recordings. The lock fixes 2,700 positive queries from 100 recordings and 1,000 withheld queries. It contains neither audio nor results. Run the benchmark below with your own corpus for an independent comparison.

Build the intended binary first. Adding `--work-dir` to the existing recognition benchmark selects this standard-library runner. Keep scratch outside the corpus and repository.

```sh
python3 -B -m unittest discover -s support/eval/robustness/tests
python3 -B support/eval/olaf_recognition_benchmark.py dataset/ref \
  --work-dir $WORK/olaf-rc-dev --distortions endpoints \
  --durations 10,20,30 --strategies olaf,robust --seed 42
python3 -B support/eval/olaf_recognition_benchmark.py --work-dir $WORK/olaf-rc-dev --report-only
```

Add `--resume` to the original command to retry failed or missing rows. Each successful query is checkpointed in SQLite. Reuse a previous `--manifest PATH` and `--cache-dir DIR` with another work directory for a different binary or set of strategies. The default cache directory is WORK/cache. One writer per experiment and cache. Use `--binary` for the frozen v3.4 executable. The full preset list is `olaf-lite,olaf,gabor-pair,gabor-triplet,robust`. Each uses a private HOME. `--threads` controls indexing.

Keep the same source list, seed and `--max-recordings` across `--split dev` and `--split blind` in separate directories. Source SHA-256 identifies recordings. Duplicate bytes are removed before a 50/50 group split. Each half independently indexes 80% of groups by default. Choose `--corpus speech` for VoxCeleb speaker grouping. Check exclusions, variant recordings and group identities before using external results. Excerpts shorter than requested are omitted.

For trials with the `robust` strategy, use `--robust-lookup ratio_window` to select the three-range lookup. The robust preset defaults to `adaptive`, which widens sparse searches. The other options are `exact_geometry`, `anchor_window` and `broad`. Use a separate work directory per policy and share `--cache-dir` to reuse generated audio. The chosen policy is recorded in profiles.json.

Choose comma-separated distortion sets `original,endpoints,primary,combined,extended,acoustic,compound`. Primary includes both tempo and reciprocal duration factors. FFmpeg handles decoding, and `--transform-ffmpeg /usr/local/bin/ffmpeg` selects a build with Rubber Band. Calibration checks an independent signal before measuring. Query speed a means reference seconds per query second, pitch p means query Hz divided by reference Hz. The source cut starts at start / 16000 seconds. The acoustic simulation combines filtering, discrete echoes and seeded noise.

Use the [Mac over-the-air capture guide](OTA_MAC.md) to prepare a session, record speaker playback and check for signal suppression. The capture driver defaults to offline preparation.

`--physical-captures` takes a JSON array with entries like the following. Use an actual id from the manifest. Paths resolve relative to the JSON file. No devices are opened.

```json
[{"query":"capture.wav","reference_id":"SHA256","reference_start":35.0,"duration":20,"time_factor":1,"pitch_factor":1,"environment":"office"}]
```

Default query cache limit is 2 GiB. Keep indexes and checkpoints separately budgeted. `--generate-only` needs enough cache to retain all requested queries. `--evaluate-only` requires matching cached audio. For larger sets, run normally to evaluate each generated query across all strategies before eviction.

Use `--diagnostic-candidates` on supporting v4 binaries to request pre-threshold candidates. Pass fixed `--thresholds '{"robust":0.05}'` for operating points. Without a setting, every returned positive-count candidate qualifies. Earlier binaries censor low scores, so their curves only describe visible matches. DIR is localized top-1 recall within 64 ms. FPIR is accepted withheld queries divided by valid withheld queries. ROC counts detection separately from correct identification. Missing candidates tie below all returned scores for integration. See summary.json for 250 ms and 1 s results, pooled grouped bootstrap intervals and conditional scale errors. Error rows are excluded and listed in failures.csv. Latency includes process startup and decoding.

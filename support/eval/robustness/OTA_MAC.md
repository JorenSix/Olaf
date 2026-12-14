# Physical over-the-air queries on a Mac

Paths below use `$WORK` for scratch output outside the repository.

Use a development [benchmark manifest](README.md) to play the same excerpts and transformations through the Mac's speakers, record them through its microphone and import the results into Olaf. This optional driver uses Python 3, FFmpeg and, for physical recording, Apple's Swift compiler and AVFoundation. It leaves the source files and system sound settings unchanged.

## Prepare a trial without opening devices

Run these commands from the Olaf checkout. Use a private scratch directory outside both the checkout and all datasets. The first command makes a development manifest if you need one. An existing manifest also works.

```sh
WORK=$(mktemp -d "${TMPDIR:-/tmp}/olaf-ota.XXXXXX")
python3 -B support/eval/olaf_recognition_benchmark.py dataset/ref \
  --work-dir "$WORK/dev" --generate-only --durations 10 --distortions original
python3 -B -m support.eval.robustness.ota_capture \
  --manifest "$WORK/dev/manifest.json" --output "$WORK/take1" --dry-run
```

Preparation is the default. The script selects the first eligible indexed source for a single 10-second test. Inspect `take1/plan.json` for the expected source, start time, factors and playback duration. `stimuli/` holds checksummed digital clips. Dry runs use no microphone, speakers or native helper.

## Reduce suppression and check the route

- The helper selects built-in speakers and microphone independently, even when a headset or virtual device is the default. It pins the two local audio units to these endpoints, checks their device IDs before and after each take, and leaves global audio routing unchanged. It stops if either endpoint is unavailable.
- Close calls and applications that process microphone audio. If macOS offers [Mic Modes](https://support.apple.com/en-gb/guide/mac-help/mchle82b42f0/mac) during recording, use Wide Spectrum or Standard. Avoid Voice Isolation.
- Start at a low, audible speaker volume in a quiet room. Keep volume, mic gain, lid position and surroundings consistent. Use `--environment` on both preparation and recording commands to label the setup when comparing sessions.

The native helper explicitly [disables voice processing](https://developer.apple.com/documentation/avfaudio/avaudioionode/setvoiceprocessingenabled%28_%3A%29) on AVAudioEngine and checks that it is off. Playback and recording use separate engines. The player defaults to 0.0625 linear gain, 12 dB below the original 0.25. Set `--player-gain` to a positive value up to 0.25. A change affects pending takes only. Report levels separately when comparing a mixed session. The helper logs the microphone hardware sample rate, device names, gain and voice processing state. Only the player feeds the speakers. The microphone tap sends samples to a temporary file with no live monitoring. The Mac's hardware and operating system may still color or suppress the signal.

## Record only when ready

**This command plays two audible sweeps and the excerpt, and records the room.** Use it when everyone nearby consents. macOS may request microphone access for the terminal or helper. Stop with Control-C.

```sh
python3 -B -m support.eval.robustness.ota_capture \
  --manifest "$WORK/dev/manifest.json" --output "$WORK/take1" --capture
```

Each clip has a 100 ms rising sweep before playback and a falling sweep after it, with half-second silent gaps. The driver locates the strongest correlation peak for each marker, removes the markers and delay, and retains the original clip length in mono 16 kHz PCM. It rejects missing or weak markers and drift above one 8 ms hop. A strong reflection can bias the inferred start. Inspect the first recording and `captures.json` before expanding the test.

- `marker_correlation` and `marker_dbfs` describe the two synchronizing signals. A correlation below 0.20 or a level below −80 dBFS stops recording.
- `relative_gain_db` compares the change in query RMS to the change in marker RMS. A loss above 15 dB, query level below −65 dBFS, marker gain change over 10 dB or possible clipping produces a warning. A warning can also reflect source content or room acoustics. Quiet synchronized queries remain in the evaluation.
- `trim_samples` includes the leading silence and marker. `drift_ms` is the marker spacing error. No gain correction or time warping is applied to the microphone signal.

The driver stores each aligned WAV and checkpoints the JSON array after every clip. Intermediate microphone files are temporary. Keep the output private. Repeat the same command to resume, or use a new directory to repeat a completed take. For larger sets, add e.g. `--positives 4 --negatives 1 --durations 10,20,30 --distortions endpoints --transform-ffmpeg /usr/local/bin/ffmpeg` to both commands in a new directory. Check dry-run time and free space first. Independent pitch and tempo changes require FFmpeg with Rubber Band.

## Evaluate the recordings

```sh
python3 -B support/eval/olaf_recognition_benchmark.py \
  --work-dir "$WORK/results" --manifest "$WORK/dev/manifest.json" \
  --physical-captures "$WORK/take1/captures.json" \
  --strategies olaf,robust --durations 10 --distortions original
```

Select `kind=physical` in the results to separate real captures from digital controls. Record any capture failures alongside the results. Rows are grouped by environment, effect and factors. The importer rejects changed recordings with a stored checksum and inconsistent index membership.

## Seven-condition trial

Use the original ten-track benchmark manifest, with eight indexed recordings and two withheld. A new small development split can have fewer than ten tracks. The driver stops if the requested split is unavailable. Keep the seed and source IDs fixed to reproduce the original positions.

```sh
MANIFEST="$WORK/manifest.json"
python3 -B -m support.eval.robustness.ota_capture \
  --manifest "$MANIFEST" --output "$WORK/endpoints" \
  --positives 8 --negatives 2 --durations 20 --distortions ota-endpoints \
  --transform-ffmpeg /usr/local/bin/ffmpeg --dry-run
```

The `ota-endpoints` selection yields 70 takes. Each 20-second source excerpt is played unmodified and under speed, tempo and pitch factors of 0.9 and 1.1. Speed and tempo variants last about 22.22 and 18.18 seconds. The session contains approximately 26 minutes of playback including sweeps and gaps, plus device startup time. The selection excludes the two reciprocal-duration trials present in `endpoints`.

For an explicitly requested live session, repeat the preparation command with `--capture` in place of `--dry-run`. Use the same command to resume. Keep the stimuli, plan, aligned recordings and results in private scratch space.

Run the paired comparison after recording. Use the same FFmpeg tools and generator revision for both steps.

```sh
python3 -B support/eval/olaf_recognition_benchmark.py \
  --manifest "$MANIFEST" --work-dir "$WORK/paired" \
  --physical-captures "$WORK/endpoints/captures.json" \
  --strategies olaf,robust --durations 20 --distortions ota-endpoints \
  --transform-ffmpeg /usr/local/bin/ffmpeg
python3 -B -m support.eval.robustness.ota_compare "$WORK/paired" > "$WORK/paired/ota.csv"
```

The paired CSV joins each completed physical query to the matching digital result by strategy, source, start sample, duration, transformation, factors and stimulus SHA-256. It includes marker drift, clipping and suppression warnings, outcomes and estimation errors. Missing controls stop the comparison. A complete session yields 140 pairs across the two strategies. Keep partial sessions identifiable by their capture counts. The 14 withheld takes per strategy represent just two independent sources.

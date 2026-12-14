# Simulated playback and speech development checks

Paths below use `$DATASETS` for the local dataset root and `$WORK` for scratch output outside the repository.

Both experiments used the same ReleaseFast binary as [the music comparison](RESULTS.md), the robust preset, a minimum peak power of 0.00001 and a score cutoff of 0.05. A success requires an exact recording ID and a reference position within 100 ms. Median absolute offset errors include every correct identity, even when localization failed. Only development recordings were queried. Repeated excerpts and transformations from one recording provide correlated observations. Neither experiment establishes a population false-positive rate.

## Simulated playback on music

Four indexed files and one withheld file from the local development split supplied 10-, 20- and 30-second source excerpts. Each simulation applied a 100–5,500 Hz speaker filter, direct sound and echoes at 30, 64 and 123 ms, seeded Gaussian noise and a 160–4,500 Hz microphone filter. SNR is nominal at the noise injection step. No physical capture or microphone session took place.

| Condition | Localized positives | False accepts | Median error (ms) |
|---|---:|---:|---:|
| Original | 12/12 | 0/3 | 1.56 |
| Simulated playback at 5, 10 and 20 dB SNR | 36/36 | 0/9 | 6.75 |
| Speed ×0.90 and ×1.10 plus simulated playback at 10 dB | 24/24 | 0/6 | 4.86 |
| Speed ×0.90 and ×1.10 plus 96 kbps MP3 | 23/24 | 0/6 | 1.67 |
| Pitch ×0.90 and ×1.10 plus 10 dB noise | 24/24 | 0/6 | 5.50 |
| Tempo ×0.90 and ×1.10 plus a 250 ms echo | 24/24 | 0/6 | 5.22 |
| Tempo ×0.95 and pitch ×1.08 plus 96 kbps MP3 | 12/12 | 0/3 | 7.89 |

All 195 queries completed. The single miss identified the correct file, 1051039.mp3, but displaced its 20-second excerpt by 3.84 seconds at 1.10 speed plus MP3. In a separate check, generating each of the five simulated playback settings twice with seed 42 produced identical WAV digests and the expected lengths. Impulse peaks at source times 0.5 and 3.5 seconds moved by at most two samples relative to the speed-adjusted positions.

The stricter post-run timing check found all 60 simulated acoustic positives within 64 ms. The maximum absolute error was 23.33 ms.

## Speech recordings

The sample tests recognition of recordings. No speaker identities were inferred. We used the first 40 speaker directories in sorted order under VoxCeleb/speech-celebvox. For each, we selected the largest WAV by byte size, breaking ties by greatest path and excluding source videos selected earlier. All 40 segments were distinct and at least 10 seconds long. Sorting speakers by the benchmark digest of [42, speaker directory name] placed 20 in the development split. The first 16 were indexed and the other four withheld. The 544.9 seconds indexed yielded 35,117 fingerprints and a 3,833,856-byte LMDB file.

Segments too short for a given excerpt were skipped without padding. Each eligible excerpt supplied nine queries covering the original, both endpoints of speed, tempo and pitch, and both duration multipliers via reciprocal tempo. Factors were 0.90 and 1.10. Only one withheld recording was long enough for the two longer durations.

| Source duration | Indexed / withheld segments | Localized positives | False accepts | Median error (ms) |
|---|---:|---:|---:|---:|
| 10 seconds | 16 / 4 | 144/144 | 0/36 | 4.31 |
| 20 seconds | 14 / 1 | 126/126 | 0/9 | 4.02 |
| 30 seconds | 9 / 1 | 81/81 | 0/9 | 4.44 |

The first run produced 387 valid rows and 18 generation errors. For two excerpts the seek preceding the guard audio was one sample. FFmpeg rejected the scientific notation used for that time. After changing seek times to fixed-point decimals, we regenerated those 18 queries with the original seed, queried the same index and replaced only the failed rows in a separate report. All 405 rows were then valid. Each positive endpoint had 39/39 localized matches. Choosing the largest files favors long, uninterrupted segments. Results may differ on short speech clips or in a larger index.

## Reproduction

The scratch manifest for speech had SHA-256 `aa025a59321fa1fffa2093ab8920815ee0f18340697c5a17314af047aa8ffbca`. The selection below recreates it on the same read-only corpus. The experiments shared a 0.22 GiB cache and used separate index and report directories. Use fresh scratch paths for a new run.

```sh
PYTHONPATH=eval python3 -B - <<'PY'
from pathlib import Path
import os, wave
from robustness.corpus import checksum, digest, save
base = Path('$DATASETS/VoxCeleb/speech-celebvox')
rows, videos = [], set()
for speaker in sorted(base.glob('id*'))[:40]:
    files = [(f.stat().st_size, Path(f.path)) for video in sorted(speaker.iterdir())
             if video.is_dir() and video.name not in videos
             for f in os.scandir(video) if f.name.endswith('.wav') and not f.name.startswith('.')]
    if not files:
        continue
    path = max(files)[1]
    with wave.open(str(path)) as clip:
        assert clip.getframerate() == 16000
        samples = clip.getnframes()
    if samples >= 160000:
        rows.append(dict(path=str(path), samples=samples, group=speaker.name, id=checksum(path)))
        videos.add(path.parent.name)
assert len({r['id'] for r in rows}) == len(rows)
rows.sort(key=lambda r: digest([42, r['group']]))
dev = rows[:len(rows)//2]
for i,r in enumerate(dev):
    r['indexed'] = i < round(0.8*len(dev))
print(len(rows), len(dev), [r['samples']/16000 for r in dev])
save(Path('$WORK/v4-vox-dev.json'), dict(seed=42, split='dev', corpus='speech', records=dev, index_fraction=0.8, excluded=[]))
PY

python3 -B eval/olaf_recognition_benchmark.py \
  --binary /tmp/olaf4-release/bin/olaf \
  --robust-peak-power 0.00001 \
  --strategies robust \
  --cache-size-gb 0.22 \
  --cache-dir $WORK/olaf-v4-speech-acoustic-cache \
  dataset/ref --distortions original,acoustic,compound --durations 10,20,30 \
  --work-dir $WORK/olaf-v4-acoustic-dev

python3 -B eval/olaf_recognition_benchmark.py \
  --binary /tmp/olaf4-release/bin/olaf \
  --robust-peak-power 0.00001 \
  --strategies robust \
  --cache-size-gb 0.22 \
  --cache-dir $WORK/olaf-v4-speech-acoustic-cache \
  --manifest $WORK/v4-vox-dev.json \
  --corpus speech \
  --distortions endpoints \
  --durations 10,20,30 \
  --work-dir $WORK/olaf-v4-vox-dev
```

The music report is in `$WORK/olaf-v4-acoustic-dev/report.html`. The corrected speech report is in `$WORK/olaf-v4-vox-checked/report.html`. The original speech report in `$WORK/olaf-v4-vox-dev` retains the generation failures for inspection. Scratch paths are local and disposable.

## Physical playback on a MacBook Pro

One unmodified 20-second excerpt from each of the ten files in `dataset/ref` was played through the built-in speakers and recorded through the built-in microphone. The manifest combined both seed-42 halves using their 80/20 index assignments. Eight tracks were indexed and two were withheld. The accompanying digital controls used the same source positions.

The system defaults pointed to Bluetooth and a virtual equalizer. A session-local version of the [OTA helper](OTA_MAC.md) selected the two built-in devices directly on separate AVAudioEngine instances and used the microphone hardware sample rate for its tap. Voice processing was off. The player gain was 0.25. Output and input defaults were unchanged.

| Preset | Physical matches within 64 ms | False accepts | Median offset error | Maximum offset error |
|---|---:|---:|---:|---:|
| olaf | 8/8 | 0/2 | 4.69 ms | 18.94 ms |
| robust | 8/8 | 0/2 | 7.31 ms | 16.00 ms |

Each aligned file contains 320,000 mono 16-bit samples at 16 kHz. Maximum absolute marker drift was 1.625 ms. Three clips had possible clipping, with 68, 16 and 5 full-scale samples. All were retained. No suppression warning fired. These results cover one acoustic setup with unmodified playback and two negative examples.

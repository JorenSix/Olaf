"""Generate a bounded PCM excerpt in scratch space, then publish a checked cache entry."""

import math
import shutil
import tempfile
import wave
from pathlib import Path
import json

from .corpus import RATE, run, checksum, save, digest

FACTORS = (0.90, 0.925, 0.95, 0.97, 0.98, 0.99, 1.01, 1.02, 1.03, 1.05, 1.075, 1.10)
CODECS = {
    "mp3": ("libmp3lame", "mp3", [32, 64, 96, 128, 192]),
    "aac": ("aac", "m4a", [48, 96, 128]),
    "opus": ("libopus", "ogg", [16, 32, 64, 96]),
}


def variants(selection):
    result = {"original": 1}
    for mode in selection.split(","):
        if mode in ("primary", "endpoints", "ota-endpoints"):
            for kind in ("speed", "tempo", "pitch"):
                result[kind] = FACTORS if mode == "primary" else (0.9, 1.1)
            if mode != "ota-endpoints":
                result["duration"] = (0.9, 1.1)
        elif mode == "combined":
            result["combined"] = [
                (a, p) for a in (0.9, 0.95, 1.05, 1.1) for p in (0.9, 0.95, 1.05, 1.1)
            ]
        elif mode == "extended":
            result.update({k: v[2] for k, v in CODECS.items()})
            result.update(
                gain=(-30, -20, -10, 6),
                noise=(30, 20, 10, 5, 0),
                lowpass=(1000, 2000, 3000, 4000),
                highpass=(100, 300, 500),
                telephone=(1,),
                clip=(0.25, 0.5),
                reverb=(80, 250, 500),
                resample=(8000, 44100, 48000),
                reencode=(2, 3),
            )
        elif mode == "acoustic":
            result["acoustic"] = (5, 10, 20)
        elif mode == "compound":
            result.update(
                speed_mp3=(0.9, 1.1),
                pitch_noise=(0.9, 1.1),
                tempo_reverb=(0.9, 1.1),
                speed_acoustic=(0.9, 1.1),
                combined_reencode=[(0.95, 1.08)],
            )
        elif mode != "original":
            raise ValueError("unknown distortion " + mode)
    for k, values in result.items():
        for value in [1] if k == "original" else values:
            a = p = 1
            if k.startswith("speed"):
                a = p = value
            if k.startswith("tempo"):
                a = value
            if k.startswith("pitch"):
                p = value
            if k.startswith("combined"):
                a, p = value
            if k == "duration":
                a = 1 / value
            yield dict(kind=k, strength=value, a=a, p=p)


def frames(path):
    with wave.open(str(path), "rb") as stream:
        if (stream.getframerate(), stream.getnchannels(), stream.getsampwidth()) != (
            RATE,
            1,
            2,
        ):
            raise ValueError("invalid PCM format")
        n = stream.getnframes()
        if not n or len(stream.readframes(n)) != 2 * n:
            raise ValueError("empty or truncated PCM")
        return n


def mix_noise(pcm, db, seed):
    import random
    import array
    import sys

    with wave.open(str(pcm), "rb") as stream:
        samples = array.array("h", stream.readframes(stream.getnframes()))
    if sys.byteorder != "little":
        samples.byteswap()
    rms = math.sqrt(sum(x * x for x in samples) / len(samples))
    rng = random.Random(seed)
    sigma = rms * 10 ** (-db / 20)
    for i, x in enumerate(samples):
        samples[i] = min(32767, max(-32768, round(x + rng.gauss(0, sigma))))
    if sys.byteorder != "little":
        samples.byteswap()
    with wave.open(str(pcm), "wb") as stream:
        stream.setparams((1, 2, RATE, len(samples), "NONE", "not compressed"))
        stream.writeframes(samples.tobytes())


def generate(q, dest, ff, rb, seed):
    k, v, a, p = (q[i] for i in ("kind", "strength", "a", "p"))
    n = q["duration"] * RATE
    guard = q["guard"]
    with tempfile.TemporaryDirectory(dir=dest.parent) as temp:
        temp = Path(temp)

        def convert(
            tool,
            source,
            target,
            filters="anull",
            options=(),
            output=("-ar", "16000", "-c:a", "pcm_s16le"),
        ):
            run(
                tool,
                "-nostdin",
                "-v",
                "error",
                "-xerror",
                *options,
                "-i",
                source,
                "-vn",
                "-af",
                filters,
                "-ac",
                "1",
                *output,
                target,
            )

        src = temp / "source.wav"
        convert(
            ff,
            q["path"],
            src,
            f"aresample={RATE},atrim=end_sample={n + 2 * guard}",
            # FFmpeg rejects scientific notation for a one-sample seek.
            ("-ss", f"{(q['start'] - guard) / RATE:.7f}"),
        )
        if frames(src) < n + guard:
            raise ValueError("short decoded source")
        af = []
        if k.startswith("speed"):
            af.extend([f"asetrate={round(RATE * a)}", "aresample=16000"])
        elif (a, p) != (1, 1):
            af.append(f"rubberband=tempo={a}:pitch={p}")
        if k == "gain":
            af.append(f"volume={v}dB")
        if k in ("lowpass", "highpass"):
            af.append(f"{k}=f={v}")
        if k == "telephone":
            af.extend(["highpass=f=300", "lowpass=f=3400"])
        if k == "clip":
            af.append(f"asoftclip=type=hard:threshold={v}")
        if k == "resample":
            af.extend([f"aresample={v}", "aresample=16000"])
        if k.endswith("reverb"):
            af.append(f"aecho=0.8:0.9:{v if k == 'reverb' else 250}:0.4")
        if k.endswith("acoustic"):
            af.extend(
                [
                    "highpass=f=100",
                    "lowpass=f=5500",
                    "aecho=0.8:0.9:30|64|123:0.4|0.25|0.12",
                ]
            )
        target = round(n / a)
        start = round(guard / a)
        af.append(f"atrim=start_sample={start}:end_sample={start + target}")
        af.append("asetpts=PTS-STARTPTS")
        pcm = temp / "processed.wav"
        convert(rb if "rubberband" in af[0] else ff, src, pcm, ",".join(af))
        if k.endswith(("noise", "acoustic")):
            mix_noise(pcm, v if k in ("noise", "acoustic") else 10, seed)
        if k.endswith("acoustic"):
            colored = temp / "microphone.wav"
            convert(ff, pcm, colored, "highpass=f=160,lowpass=f=4500")
            pcm = colored
        if k in CODECS or k.endswith(("reencode", "mp3")):
            codec, ext, _ = CODECS.get(k, CODECS["mp3"])
            for i in range(v if k == "reencode" else 1):
                encoded = temp / f"g{i}.{ext}"
                convert(
                    ff,
                    pcm,
                    encoded,
                    output=(
                        "-ar",
                        "48000",
                        "-c:a",
                        codec,
                        "-b:a",
                        f"{v if k in CODECS else 96}k",
                    ),
                )
                pcm = temp / f"g{i}.wav"
                convert(ff, encoded, pcm, f"atrim=end_sample={target * 3}")
        length = frames(pcm)
        if abs(length - target) > RATE * 0.10:
            raise ValueError(f"wrong length {length} vs {target}")
        pcm.replace(dest)
        return length


def cached(q, folder, tools, seed, evaluate_only):
    key = digest([q, tools, seed])
    path = folder / (key + ".wav")
    meta = path.with_suffix(".json")
    try:
        info = json.loads(meta.read_text())
        if checksum(path) == info["sha256"] and frames(path) == info["samples"]:
            path.touch()
            return path, info
    except (OSError, ValueError, KeyError, wave.Error, EOFError):
        pass
    if evaluate_only:
        raise ValueError("cache entry missing or invalid " + key)
    if shutil.disk_usage(folder).free < 128 * 1024**2:
        raise OSError("low disk space")
    count = generate(q, path, tools["ffmpeg"], tools["transform"], seed)
    info = {"samples": count, "sha256": checksum(path)}
    save(meta, info)
    return path, info


def trim_cache(folder, budget):
    files = sorted(
        (
            f
            for f in folder.glob("*.wav")
            if len(f.stem) == 64 and f.with_suffix(".json").exists()
        ),
        key=lambda f: f.stat().st_mtime_ns,
    )
    size = sum(p.stat().st_size for p in files)
    for path in files:
        if size <= budget:
            break
        size -= path.stat().st_size
        path.unlink()
        path.with_suffix(".json").unlink()

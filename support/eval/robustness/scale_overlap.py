"""Audit accepted wrong IDs without changing the scores or the ground truth."""
import array
import json
import math
from pathlib import Path
import subprocess as sp
import tempfile
import wave

from scale_index import sha, save, RATE, FRAMES


def samples(path):
    with wave.open(str(path)) as clip:
        if (clip.getnchannels(), clip.getframerate(), clip.getsampwidth()) != (1, RATE, 2):
            raise ValueError("unexpected PCM format")
        return clip.readframes(clip.getnframes())


def correlation(x, y):
    """Absolute cosine similarity, allowing a polarity flip and ±16 ms lag."""
    def score(a, b):
        norm = math.sqrt(math.sumprod(a, a) * math.sumprod(b, b))
        return abs(math.sumprod(a, b)) / norm if norm else 0.0

    x, y = array.array("h", x), array.array("h", y)
    stop = min(len(x), len(y)) - 256
    if stop < RATE:
        raise ValueError("short comparison")
    probe = x[256:stop:37]
    _, shift = max((score(probe, y[256+i:stop+i:37]), i) for i in range(-256, 257))
    return score(x[256:stop], y[256+shift:stop+shift]), shift


def audit(row, ref, temp):
    import hashlib
    cached = Path("holdout") / row["path"]
    spec = json.loads(cached.with_suffix(".json").read_text())["spec"]
    if sha(cached) != row["sha256"] or spec["source"] != row["source"]:
        raise ValueError("cached query mismatch")
    if sp.check_output(["ffmpeg", "-version"], text=True).splitlines()[0] != spec["ffmpeg"]:
        raise ValueError("FFmpeg changed")
    raw, rendered = temp / "reference.wav", temp / "rendered.wav"
    command = ["ffmpeg", "-nostdin", "-v", "error", "-y", "-threads", "1"]
    sp.run([*command, "-i", ref["source"], "-t", "240", "-ac", "1", "-ar", str(RATE),
            "-c:a", "pcm_s16le", raw], check=True, timeout=100)
    pcm = samples(raw)
    if len(pcm) != 2 * FRAMES or hashlib.sha256(pcm).hexdigest() != ref["digest"]:
        raise ValueError("indexed PCM changed")
    values = []
    for start in [spec["start"] / RATE, row["hit"]["reference_offset"]]:
        if not 0 <= start <= 240 - row["duration"]:
            continue
        sp.run([*command, "-ss", f"{start:.8f}", "-t", str(row["duration"]), "-i", raw,
                "-af", spec["effect"], "-ar", str(RATE), "-ac", "1", rendered], check=True, timeout=100)
        similarity, shift = correlation(samples(cached), samples(rendered))
        values.append(dict(start=start, similarity=similarity, shift=shift))
    return dict(indexed=row["indexed"], kind=row["kind"], duration=row["duration"], checks=values)


def main():
    state = json.loads(Path("state.json").read_text())
    refs = {item["path"]: item for item in state["items"]}
    for summary in sorted(Path("holdout").glob("*/summary.json")):
        results = []
        output = Path("audit") / summary.parent.name
        output.mkdir(exist_ok=True, parents=True)
        for record in sorted(summary.parent.glob("*.json")):
            if record.name == "summary.json":
                continue
            row = json.loads(record.read_text())
            if not row["accepted"] or row["correct"]:
                continue
            dest = output / record.name
            if not dest.exists():
                with tempfile.TemporaryDirectory(dir=output) as temp:
                    save(dest, audit(row, refs[row["hit"]["path"]], Path(temp)))
            result = json.loads(dest.read_text())
            results.append(result)
        for indexed in (True, False):
            scores = [max(v["similarity"] for v in x["checks"])
                      for x in results if x["indexed"] == indexed]
            print(summary.parent.name[:12], "indexed" if indexed else "withheld",
                  len(scores), sorted(round(s, 4) for s in scores), flush=True)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Render the queries of the final test as WAV files with a manifest.

`segments` cuts one 45-second piece from every chosen track, where the audio cache is.
`render` makes the queries: tempo, pitch and speed changes from -11 to 11 percent, and
lengths from 2 to 20 seconds, clean and damaged by a room, noise and a microphone that
were not used in training.

The choice of tracks is a JSON object with the lists `indexed` and `withheld`, and `copies`:
other identifiers of the same recording, which count as correct.
"""

import argparse
import json
import random
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

RATE, PIECE = 8000, 45
PERCENT = [p for p in range(-11, 12) if p]
SECONDS = (2, 4, 6, 8, 10, 15, 20)


def segments(a):
    chosen = json.loads(a.chosen.read_text())
    out, index = [], []
    for i in chosen["indexed"] + chosen["withheld"]:
        path = a.audio / f"{i}.s16"
        if not path.exists():
            continue
        x = np.fromfile(path, np.int16)
        top = len(x) // RATE - PIECE - 5
        if top < 6:
            continue
        start = random.Random(f"segment {i}").randint(5, top)
        out.append(x[start * RATE : (start + PIECE) * RATE])
        index.append(dict(id=i, start=start, indexed=i in set(chosen["indexed"])))
    np.save(a.output / "segments.npy", np.stack(out))
    (a.output / "segments.json").write_text(json.dumps(index))
    print(len(index), "segments")


def plan(index, per_change, per_length):
    """Every condition draws its tracks from a different place in the same shuffled list."""
    inside = [n for n, t in enumerate(index) if t["indexed"]]
    outside = [n for n, t in enumerate(index) if not t["indexed"]]
    random.Random(1).shuffle(inside), random.Random(2).shuffle(outside)
    turn = {True: 0, False: 0}

    def take(indexed, count, **condition):
        pool = inside if indexed else outside
        for _ in range(count):
            n = pool[turn[indexed] % len(pool)]
            turn[indexed] += 1
            seed = f"{condition} {n} {turn[indexed]}"
            yield dict(condition, n=n, indexed=indexed, at=random.Random(seed).uniform(6, 14), seed=seed)

    for kind in ("tempo", "pitch", "speed"):
        for percent in PERCENT:
            yield from take(True, per_change, test="change", kind=kind, percent=percent, seconds=10, damaged=False)
    yield from take(True, 3 * per_change, test="change", kind="none", percent=0, seconds=10, damaged=False)
    for n in range(len(outside)):
        kind, percent = random.Random(n).choice(("tempo", "pitch", "speed")), random.Random(-n - 1).choice(PERCENT)
        yield from take(False, 1, test="change", kind=kind, percent=percent, seconds=10, damaged=False)
    for seconds in SECONDS:
        for damaged in (False, True):
            for indexed in (True, False):
                yield from take(indexed, per_length, test="length", kind="none", percent=0, seconds=seconds, damaged=damaged)


def render(a):
    import soundfile
    from scipy.signal import fftconvolve

    index = json.loads((a.output / "segments.json").read_text())
    audio = np.load(a.output / "segments.npy", mmap_mode="r")
    sounds = {k: sorted((a.degradation / k / "test").rglob("*.wav")) for k in ("room_ir", "microphone_ir", "bg_noise")}
    folder = a.output / "queries"
    folder.mkdir(exist_ok=True)

    def sound(kind, rng):
        x, rate = soundfile.read(rng.choice(sounds[kind]), dtype="float32", always_2d=True)
        x = x.mean(1)
        if rate != RATE:
            from scipy.signal import resample_poly
            x = resample_poly(x, RATE, rate)
        return x

    def damage(x, rng):
        rms = lambda y: np.sqrt(np.mean(y**2)) + 1e-9
        x = fftconvolve(x, sound("room_ir", rng))[: len(x)]
        noise = np.resize(np.roll(sound("bg_noise", rng), -rng.randrange(8000)), len(x))
        x = x / rms(x) + noise / rms(noise) * 10 ** (-rng.uniform(0, 15) / 20)
        return fftconvolve(x, sound("microphone_ir", rng))[: len(x)]

    def make(job):
        number, q = job
        rng = random.Random(q["seed"])
        f = 1 + q["percent"] / 100
        a_, p_ = (f if q["kind"] in ("tempo", "speed") else 1), (f if q["kind"] in ("pitch", "speed") else 1)
        # Cut a margin on both sides, so changes and echoes have settled when the query starts.
        first = int(q["at"] * RATE)
        length = int(q["seconds"] * a_ * RATE)
        x = audio[q["n"]][first - 2 * RATE : first + length + RATE].astype(np.float32) / 32768
        path = folder / f"q{number:05}.wav"
        if f != 1:
            source, changed = folder / f"t{number:05}a.wav", folder / f"t{number:05}b.wav"
            soundfile.write(source, x, RATE)
            subprocess.run(["rubberband", "-q", "-2", "-T", str(a_), "-f", str(p_), source, changed],
                           check=True, capture_output=True)
            x = soundfile.read(changed, dtype="float32")[0]
            source.unlink(), changed.unlink()
        if q["damaged"]:
            x = damage(x, rng)
        skip = int(2 * RATE / a_)
        x = x[skip : skip + q["seconds"] * RATE]
        soundfile.write(path, 0.5 * x / (np.abs(x).max() + 1e-9), RATE, subtype="PCM_16")
        t = index[q["n"]]
        q = {k: v for k, v in q.items() if k not in ("n", "seed", "at")}
        return dict(q, file=path.name, id=t["id"], start=t["start"] + first / RATE, a=a_, p=p_)

    jobs = list(enumerate(plan(index, a.per_change, a.per_length)))
    with ThreadPoolExecutor(8) as pool:
        cases = list(pool.map(make, jobs))
    (a.output / "manifest.json").write_text(json.dumps(cases))
    print(len(cases), "queries")


p = argparse.ArgumentParser(description=__doc__)
sub = p.add_subparsers(dest="command", required=True)
s = sub.add_parser("segments")
s.add_argument("chosen", type=Path), s.add_argument("audio", type=Path), s.add_argument("output", type=Path)
s = sub.add_parser("render")
s.add_argument("degradation", type=Path), s.add_argument("output", type=Path)
s.add_argument("--per-change", type=int, default=100)
s.add_argument("--per-length", type=int, default=300)
a = p.parse_args()
dict(segments=segments, render=render)[a.command](a)

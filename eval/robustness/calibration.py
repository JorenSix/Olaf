"""Measure transformed impulse positions and tone frequency independently of Olaf."""

import math
import struct
import tempfile
import wave
from pathlib import Path
from .corpus import RATE
from .transforms import generate


def calibrate(tools, distortions, root):
    # Burst markers occur 0.5 and 3.5 seconds after the excerpt starts.
    with tempfile.TemporaryDirectory(dir=root) as td:
        src = Path(td) / "test.wav"
        out = Path(td) / "output.wav"
        signal = [
            round(4000 * math.sin(2 * math.pi * 440 * i / RATE))
            for i in range(6 * RATE)
        ]
        for t in (1.5, 4.5):
            for i in range(64):
                signal[round(t * RATE) + i] = 24000 * (-1 if i % 4 < 2 else 1)
        with wave.open(str(src), "wb") as stream:
            stream.setparams((1, 2, RATE, len(signal), "NONE", "not compressed"))
            stream.writeframes(struct.pack(f"<{len(signal)}h", *signal))
        result = []
        for v in distortions:
            if v["kind"] not in (
                "original",
                "speed",
                "tempo",
                "pitch",
                "combined",
                "duration",
            ):
                continue
            n = generate(
                dict(v, path=str(src), duration=4, guard=RATE, start=RATE),
                out,
                tools["ffmpeg"],
                tools["transform"],
                0,
            )
            with wave.open(str(out), "rb") as stream:
                values = struct.unpack(f"<{n}h", stream.readframes(n))
            first = max(range(n // 2), key=lambda i: abs(values[i])) / RATE
            last = max(range(n // 2, n), key=lambda i: abs(values[i])) / RATE
            freq = sum(values[i - 1] < 0 <= values[i] for i in range(RATE, 2 * RATE))
            measured_a = 3 / (last - first)
            delay = first - 0.5 / measured_a
            row = dict(
                v, measured_a=measured_a, offset_s=delay, measured_hz=freq, samples=n
            )
            if (
                abs(freq - 440 * v["p"]) > 5
                or abs(measured_a - v["a"]) > 0.035
                or abs(delay) > 0.08
            ):
                raise ValueError(f"generator validation failed {row}")
            result.append(row)
        return result

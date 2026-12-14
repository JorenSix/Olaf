"""Peak-only experiment. Reuse the production detector and vary just coordinates."""
import argparse
import csv
import json
import math
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile

from repeatability import compare


def delta(left, center, right):
    """Vertex of a concave parabola through three log powers, in grid units."""
    if min(left, center, right) <= 0 or max(left, right) >= center:
        return 0.0
    left, center, right = map(math.log, (left, center, right))
    curvature = left - 2 * center + right
    if not curvature < -1e-8:
        return 0.0
    value = 0.5 * (left - right) / curvature
    return value if math.isfinite(value) and abs(value) <= 0.5 else 0.0


def extract(binary, home, path, bands):
    config = dict(preset="robust", bands_per_octave=bands,
                  filter_size_frequency=1 + bands // 3)
    (home / ".olaf/olaf_config.json").write_text(json.dumps(config))
    raw = sp.check_output([binary, "print", "--verbose", path],
                          env=dict(os.environ, HOME=str(home), TMPDIR=str(home)))
    frames, peaks = {}, []
    for line in raw.splitlines():
        obj = json.loads(line)
        if obj["type"] == "axis":
            axis = obj["hz"]
            # Use neighboring distinct coefficients when the grid oversamples
            # a band. For fast bands the grid already skips native samples.
            if "native_step_samples" not in obj:
                raise ValueError("rebuild Olaf with native band diagnostics for this study")
            strides = [max(1, n // obj["hop"]) for n in obj["native_step_samples"]]
            if any(n > obj["hop"] and n % obj["hop"] for n in obj["native_step_samples"]):
                raise ValueError("this study requires integer native strides in grid hops")
            step = obj["hop"] / obj["sample_rate"]
        elif obj["type"] == "spectrum":
            frames[obj["frame"]] = obj["values"]
        elif obj["type"] == "peak":
            peaks.append((obj["frame"], obj["bin"]))
        elif obj["type"] == "end":
            duration = obj["samples"] / 16000
    result = {k: ([], duration) for k in ("grid", "frequency", "time", "both", "native_time", "native_both")}
    for t, f in peaks:
        row = frames[t]
        df = delta(*row[f-1:f+2]) if 0 < f < len(row)-1 else 0
        dt = delta(frames[t-1][f], row[f], frames[t+1][f]) if 0 < t < len(frames)-1 else 0
        stride = strides[f]
        native = 0
        if t % stride == 0 and stride <= t < len(frames) - stride:
            native = stride * delta(frames[t-stride][f], row[f], frames[t+stride][f])
        for kind, (points, _) in result.items():
            time = t + (dt if kind in ("time", "both") else 0)
            if kind in ("native_time", "native_both"):
                time = t + native
            hz = axis[f] * 2 ** ((df if kind in ("frequency", "both", "native_both") else 0) / bands)
            points.append((time * step, hz, row[f]))
    for points, _ in result.values():
        points.sort()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", default="zig-out/bin/olaf")
    parser.add_argument("--transform-ffmpeg", default="ffmpeg")
    parser.add_argument("--references", type=Path, default=Path("dataset/ref"))
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["track", "bands", "effect", "factor", "variant", "queries", "loose", "tight", "median_ms", "median_cents"])
    with tempfile.TemporaryDirectory() as tmp:
        home = Path(tmp)
        (home / ".olaf").mkdir()
        ref = home / "ref.wav"
        q = home / "query.wav"
        for source in sorted(args.references.glob("*.mp3")):
            sp.run(["ffmpeg", "-v", "error", "-y", "-ss", "20", "-i", source,
                    "-t", "14", "-ac", "1", "-ar", "16000", ref], check=True)
            refs = {b: extract(args.binary, home, ref, b) for b in (24, 36, 48)}
            for factor in (0.9, 1.1):
                for effect in ("speed", "tempo", "pitch"):
                    speed = factor if effect != "pitch" else 1
                    pitch = factor if effect != "tempo" else 1
                    filt = (f"asetrate={round(16000*factor)},aresample=16000" if effect == "speed"
                            else f"rubberband=tempo={speed}:pitch={pitch}")
                    sp.run([args.transform_ffmpeg, "-v", "error", "-y", "-i", ref,
                            "-af", "atrim=start_sample=32048:end_sample=192048,asetpts=PTS-STARTPTS," + filt,
                            q], check=True)
                    for b, baseline in refs.items():
                        for kind, query in extract(args.binary, home, q, b).items():
                            options = dict(offset=2.003, time_factor=speed, pitch_factor=pitch)
                            loose = compare(baseline[kind], query, **options)
                            tight = compare(baseline[kind], query, time_ms=4, cents=12.5, **options)
                            writer.writerow([source.stem, b, effect, factor, kind, len(query[0]),
                                             loose["matched"], tight["matched"],
                                             loose["median_error_ms"], loose["median_error_cents"]])
            sys.stdout.flush()


if __name__ == "__main__":
    main()

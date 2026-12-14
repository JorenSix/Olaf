"""Compare extra evidence on identical triplets before candidate scoring."""
import argparse
from bisect import bisect_left, bisect_right
from collections import defaultdict
import csv
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile

from refinement import delta


def descriptor(mode, frames, offsets, times, points, t, f, d, e, r, span):
    middle = t + (r * span + 32) // 64
    second = f + (d + e) // 2
    if mode == "power":
        first_power, second_power = frames[t][f], frames[middle][second]
        return first_power > second_power, max(first_power, second_power) <= 2 * min(first_power, second_power)
    if mode == "direction":
        return f > second, abs(f - second) <= 1
    if mode == "gaps":
        return r > 32, abs(r - 32) <= 2
    if mode == "quad":
        # Choose the strongest additional interior peak at least four
        # hops away from all three selected times, within one octave.
        start = bisect_left(times, t + 4)
        end = bisect_right(times, t + span - 4)
        choices = [(frames[x][y], x, y) for x, y in points[start:end]
                   if abs(x - middle) >= 4 and abs(y - f) <= 24]
        if not choices:
            return None, True
        _, x, y = max(choices)
        return (y - f, (64 * (x - t) + span // 2) // span), False
    fraction = (offsets[t+span, f+d] - offsets[t, f]) % 1
    return round(2 * fraction) & 1, abs(abs(fraction - 0.5) - 0.25) <= 0.1


def fingerprints(binary, home, wav, mode):
    output = sp.check_output([binary, "print", "--verbose", wav],
                             env=dict(os.environ, HOME=str(home), TMPDIR=str(home)))
    frames = {}
    offsets = {}
    times, points = [], []
    for line in output.splitlines():
        obj = json.loads(line)
        if obj["type"] == "spectrum":
            frames[obj["frame"]] = obj["values"]
        elif obj["type"] == "peak":
            t, f = obj["frame"], obj["bin"]
            times.append(t)
            points.append((t, f))
            row = frames[t]
            offsets[t, f] = delta(*row[f-1:f+2]) if 0 < f < len(row)-1 else 0
        elif obj["type"] == "fingerprint":
            key, t = obj["hash"], obj["frame"]
            d = (key >> 37) - 512
            e = ((key >> 26) & 2047) - 1024
            r = (key >> 19) & 127
            f, span = (key >> 10) & 511, key & 1023
            value, uncertain = descriptor(mode, frames, offsets, times, points, t, f, d, e, r, span)
            yield (d, e, r), t, value, uncertain


def measure(index, track, prints, speed, mode):
    hits = kept = guarded = recovered = strict = soft = 0
    for (d, e, r), frame, bit, uncertain in prints:
        expected = 2.003 / 0.008 + speed * frame
        any_good = strict_good = soft_good = False
        for dd in (-1, 0, 1):
            for de in range(-2, 3):
                if (dd + de) % 2:
                    continue
                for dr in range(-2, 3):
                    for source, time, ref_bit in index.get((d+dd, e+de, r+dr), ()):
                        good = source == track and abs(time - expected) <= 4
                        same = ref_bit == bit
                        allow = same or uncertain
                        if mode == "quad":
                            same = (bit is not None and ref_bit is not None
                                    and abs(bit[0] - ref_bit[0]) <= 1
                                    and abs(bit[1] - ref_bit[1]) <= 2)
                            allow = same or uncertain or ref_bit is None
                        hits += 1
                        kept += same
                        guarded += allow
                        any_good |= good
                        strict_good |= good and same
                        soft_good |= good and allow
        recovered += any_good
        strict += strict_good
        soft += soft_good
    return hits, kept, guarded, recovered, strict, soft


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", default="zig-out/bin/olaf")
    parser.add_argument("--transform-ffmpeg", default="ffmpeg")
    parser.add_argument("--feature", choices=["frequency", "direction", "gaps", "power", "quad"],
                        default="frequency")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["source", "effect", "factor", "prints", "hits", "strict_hits",
                     "guarded_hits", "correct", "strict_correct", "guarded_correct"])
    with tempfile.TemporaryDirectory() as tmp:
        home = Path(tmp)
        (home / ".olaf").mkdir()
        (home / ".olaf/olaf_config.json").write_text('{"preset":"robust"}')
        index = defaultdict(list)
        refs = []
        for source in sorted(Path("dataset/ref").glob("*.mp3")):
            ref = home / (source.stem + ".wav")
            sp.run(["ffmpeg", "-v", "error", "-ss", "20", "-i", source,
                    "-t", "14", "-ac", "1", "-ar", "16000", ref], check=True)
            refs.append(ref)
            for cell, frame, bit, _ in fingerprints(args.binary, home, ref, args.feature):
                index[cell].append((ref.stem, frame, bit))
        if not refs:
            raise ValueError("no local references")
        for ref in refs:
            for factor in (0.9, 1.1):
                for effect in ("speed", "tempo", "pitch"):
                    speed = factor if effect != "pitch" else 1
                    pitch = factor if effect != "tempo" else 1
                    filt = (f"asetrate={round(16000*factor)},aresample=16000" if effect == "speed"
                            else f"rubberband=tempo={speed}:pitch={pitch}")
                    query = home / "query.wav"
                    sp.run([args.transform_ffmpeg, "-v", "error", "-y", "-i", ref,
                            "-af", "atrim=start_sample=32048:end_sample=192048,asetpts=PTS-STARTPTS," + filt,
                            query], check=True)
                    prints = list(fingerprints(args.binary, home, query, args.feature))
                    writer.writerow([ref.stem, effect, factor, len(prints),
                                     *measure(index, ref.stem, prints, speed, args.feature)])
            sys.stdout.flush()


if __name__ == "__main__":
    main()

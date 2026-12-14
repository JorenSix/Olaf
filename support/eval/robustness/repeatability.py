"""Measure one-to-one peak correspondence from two `olaf print` JSONL files.

Example for an excerpt beginning at 12 seconds and played 10 percent faster:
python3 support/eval/robustness/repeatability.py ref.jsonl query.jsonl --offset 12 --time-factor 1.1 --pitch-factor 1.1
"""
import argparse
import bisect
import json
import math
from pathlib import Path
from statistics import median


def load(path):
    points = []
    with path.open() as stream:
        axis = json.loads(next(stream))
        if axis["type"] != "axis":
            raise ValueError(f"{path}: missing axis")
        duration = None
        for line in stream:
            record = json.loads(line)
            if record["type"] == "peak":
                hz = axis["hz"][record["bin"]]
                if hz > 0:  # Zero frequency has no pitch coordinate.
                    seconds = record["frame"] * axis["hop"] / axis["sample_rate"]
                    points.append((seconds, hz, record["value"]))
            elif record["type"] == "end":
                duration = record["samples"] / axis["sample_rate"]
    if duration is None:
        raise ValueError(f"{path}: incomplete diagnostics")
    return sorted(points), duration


def rates(reference, query, matches):
    def ratio(count, total):
        return count / total if total else None
    return dict(reference=reference, query=query, matched=matches,
                recall=ratio(matches, reference), precision=ratio(matches, query))


def compare(ref, query, *, offset=0, time_factor=1, pitch_factor=1, time_ms=24, cents=60):
    """Match closest normalized distances first. Each peak contributes at most once."""
    if not all(math.isfinite(x) and x > 0 for x in (time_factor, pitch_factor, time_ms, cents)):
        raise ValueError("factors and tolerances must be finite and positive")
    if not math.isfinite(offset):
        raise ValueError("offset must be finite")
    points, ref_length = ref
    observed, query_length = query
    end = offset + time_factor * query_length
    refs = [(t, f, v) for t, f, v in points if offset <= t < end]
    queries = [(time_factor*t + offset, f/pitch_factor, v) for t, f, v in observed
               if 0 <= time_factor*t + offset < ref_length]
    times = [point[0] for point in refs]
    edges = []
    for j, (time, hz, _) in enumerate(queries):
        start = bisect.bisect_left(times, time - time_ms/1000)
        stop = bisect.bisect_right(times, time + time_ms/1000)
        for i in range(start, stop):
            dt = abs(refs[i][0] - time) * 1000
            df = abs(1200 * math.log2(refs[i][1] / hz))
            if df <= cents:
                edges.append(((dt/time_ms)**2 + (df/cents)**2, i, j, dt, df))
    used, paired = set(), set()
    time_errors, pitch_errors = [], []
    for _, i, j, dt, df in sorted(edges):
        if i not in used and j not in paired:
            used.add(i)
            paired.add(j)
            time_errors.append(dt)
            pitch_errors.append(df)
    result = rates(len(refs), len(queries), len(used))
    result["median_error_ms"] = median(time_errors) if used else None
    result["median_error_cents"] = median(pitch_errors) if used else None

    def breakdown(group):
        counts = {}
        for i, point in enumerate(refs):
            row = counts.setdefault(group(point), {"reference": 0, "matched": 0})
            row["reference"] += 1
            row["matched"] += i in used
            row["recall"] = row["matched"] / row["reference"]
        return counts

    result["by_octave_lower_hz"] = breakdown(lambda p: 100 * 2**math.floor(math.log2(p[1]/100)))
    strengths = sorted(p[2] for p in refs)
    result["by_strength_quartile"] = breakdown(
        lambda p: 1 + 4*bisect.bisect_left(strengths, p[2]) // len(strengths))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("query", type=Path)
    parser.add_argument("--offset", type=float, default=0, help="reference seconds at query time zero")
    parser.add_argument("--time-factor", type=float, default=1)
    parser.add_argument("--pitch-factor", type=float, default=1)
    parser.add_argument("--time-ms", type=float, default=24)
    parser.add_argument("--cents", type=float, default=60)
    args = vars(parser.parse_args())
    result = compare(load(args.pop("reference")), load(args.pop("query")), **args)
    print(json.dumps({"parameters": args, **result}, indent=2))

# SPDX-License-Identifier: AGPL-3.0-or-later
"""Run native peak replay. Scratch and result files live in the cohort."""

import argparse
import json
from pathlib import Path
import tempfile
import subprocess
from collections import Counter
import statistics
import hashlib

BASE = (2, 4, 0, 0, 0, 5, 33, 128, 0)
FIELDS = "references samples generated occurrences keys largest pairs entropy repeated shared max_reuse wrapped lmdb_bytes packed_bytes index_seconds".split()


def policies():
    for s, q in [
        (2, 4),
        (1, 1),
        (1, 4),
        (1, 6),
        (1, 8),
        (2, 2),
        (2, 6),
        (2, 8),
        (3, 3),
    ]:
        yield (s, q, *BASE[2:])
    for d in (3, 5, 7, 9, 11):
        for q in (4, 6):
            for radius in (3, 5):
                yield (2, q, 0, d, 0, radius, 33, 128, 1)
    for r in [2, 3, 4, 6]:
        yield (2, 4, r, *BASE[3:])
    for s, d in [(2, 0), (1, 0), (2, 1), (2, 2)]:
        for h in range(10):
            yield (s, 4, 0, d, h, 5, 33, 128, 0)
        for radius in [0, 1, 2, 3, 5]:
            yield (s, 4, 0, d, 0, radius, 33, 128, 1)
        for mode in [2, 3]:
            yield (s, 4, 0, d, 0, 5, 33, 128, mode)
        for t in (24, 30, 33):
            for f in (64, 96, 128):
                yield (s, 4, 0, d, 0, 5, t, f, 0)


def classify(row, minimum):
    work, start, winner, delta, votes, *_ = row
    if not work:
        return "fp" if votes >= minimum else "tn"
    if votes < minimum:
        return "miss"
    if work != winner:
        return "wrong"
    return "tp" if abs(delta * 128 - start) <= 1024 else "offset"


def metrics(rows, minimum):
    c = Counter(classify(row, minimum) for row in rows)
    return dict(
        tp=c["tp"],
        tn=c["tn"],
        fp=c["fp"],
        fn=c["miss"] + c["wrong"] + c["offset"],
        identified=c["tp"] + c["offset"],
        wrong=c["wrong"],
    )


def run(root, policy, measure, minima=range(3, 10), binary=None):
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        cmd = [binary or root.parent / "replay", *map(str, policy)]
        if measure:
            cmd.append(Path(tmp) / "db")
        lines = subprocess.check_output(cmd, cwd=root, text=True).splitlines()
    result = dict(zip(FIELDS, map(float, lines[0].split()), strict=True))
    rows = []
    for line in lines[1:]:
        name, *values, elapsed = line.split()
        rows.append([*map(int, values), float(elapsed)])
    if len(rows) != len((root / "queries").read_text().splitlines()) or result[
        "references"
    ] != int(root.name):
        raise ValueError("incomplete replay")
    times = sorted(r[-1] for r in rows)
    return dict(
        **result,
        policy=policy,
        mb_min=result["lmdb_bytes"] * 0.96 / result["samples"],
        median_ms=statistics.median(times),
        p95_ms=times[(95 * len(times) - 1) // 100],
        visits=sum(r[-3] for r in rows),
        truncated=sum(r[-2] for r in rows),
        probes=sum(r[-4] for r in rows),
        thresholds={n: metrics(rows, n) for n in minima},
        outcomes=[classify(row, 6) for row in rows],
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("cohort", type=Path)
    p.add_argument("--shortlist", type=Path)
    args = p.parse_args()
    root = args.cohort.resolve()
    variants = (
        json.loads(args.shortlist.read_text())
        if args.shortlist
        else dict.fromkeys(policies())
    )
    version = hashlib.sha256(
        (root.parent / "replay").read_bytes()
        + (root / "refs").read_bytes()
        + (root / "run.json").read_bytes()
    ).hexdigest()
    for policy in variants:
        key = "-".join(map(str, policy))
        dest = root / (key + ".json")
        if dest.exists() and json.loads(dest.read_text())["version"] == version:
            continue
        row = run(root, policy, True)
        row["version"] = version
        temp = dest.with_suffix(".tmp")
        temp.write_text(json.dumps(row))
        temp.replace(dest)
        print(key, row["thresholds"][6], round(row["mb_min"], 5), flush=True)

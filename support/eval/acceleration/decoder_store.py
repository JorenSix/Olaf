# SPDX-License-Identifier: AGPL-3.0-or-later
"""Measure whole-file store in fresh isolated indexes with alternating order."""

import argparse
import json
import os
from pathlib import Path
from statistics import median
import subprocess
import tempfile
import time


def measure(binary, files, workers):
    with tempfile.TemporaryDirectory() as home:
        env = dict(os.environ, HOME=home, TMPDIR=home, TEMP=home, TMP=home)
        start = time.perf_counter()
        proc = subprocess.run(
            [binary, "store", "--threads", str(workers), "--format", "json", *files],
            env=env,
            capture_output=True,
            text=True,
            check=True,
        )
        wall = time.perf_counter() - start
        rows = [json.loads(s) for s in proc.stderr.splitlines() if s.startswith("{")]
        if len(rows) != len(files):
            raise ValueError(f"Incomplete store: {proc.stderr[-500:]}")
        counts = sorted(
            (r["file_index"], r["fingerprints"], r["audio_seconds"]) for r in rows
        )
        return wall, counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--workers", type=int, default=5)
    args = parser.parse_args()
    times = {"control": [], "native": []}
    baseline = None
    for i in range(5):
        for key in list(times)[:: 1 if i % 2 == 0 else -1]:
            wall, counts = measure(
                args.work / key / "bin/olaf", args.files, args.workers
            )
            if baseline is None:
                baseline = counts
            if counts != baseline:
                raise ValueError(
                    f"Different print count or duration for {key} round {i}"
                )
            times[key].append(wall)
    ratios = [a / b for a, b in zip(times["control"], times["native"], strict=True)]
    print(
        json.dumps(
            dict(
                files=len(args.files),
                workers=args.workers,
                wall=times,
                median_paired_speedup=median(ratios),
            ),
            indent=2,
        )
    )


if __name__ == "__main__":
    main()

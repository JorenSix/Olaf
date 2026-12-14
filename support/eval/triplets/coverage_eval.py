# SPDX-License-Identifier: AGPL-3.0-or-later
"""Summarize tail24 candidates with optional temporal support checks."""

import argparse
import json
from pathlib import Path
import subprocess
from typing import NamedTuple
from sweep import metrics


class Candidate(NamedTuple):
    work: int
    delta: int
    votes: int
    span: int
    regions: int
    fine: int
    frames: int
    rare: int
    medium: int
    cool: int


def policies():
    yield "control", 4, 125, None, 0
    for span in (188, 250, 375):
        yield f"span{span}", 4, span, None, 0
    for votes in (3, 5, 6, 7, 8):
        yield f"votes{votes}", votes, 125, None, 0
    for field in ("regions", "fine", "frames", "rare", "medium", "cool"):
        for n in range(1 if field in ("rare", "medium", "cool") else 3, 5):
            yield f"{field}{n}", 4, 125, field, n


def parse(lines):
    for line in lines:
        file, work, offset, visits, entries, *hits = line.split()
        candidates = [Candidate(*map(int, h.split(","))) for h in hits]
        candidates.sort(key=lambda c: -c.votes)
        yield file, int(work), int(offset), candidates


def summarize(queries):
    results = {}
    negatives = []
    for name, votes, span, field, n in policies():
        rows = []
        for file, work, offset, candidates in queries:
            best = next(
                (
                    c
                    for c in candidates
                    if c.votes >= votes
                    and c.span >= span
                    and (not field or getattr(c, field) >= n)
                ),
                None,
            )
            if name == "control" and best and not work:
                negatives.append(dict(case=Path(file).stem, **best._asdict()))
            rows.append(
                [
                    work,
                    offset,
                    best.work if best else 0,
                    best.delta if best else 0,
                    best.votes if best else 0,
                ]
            )
        results[name] = metrics(rows, votes)
    return dict(results=results, negatives=negatives)


def replay(binary, root, bound=0):
    lines = subprocess.check_output(
        [
            binary,
            "2",
            "4",
            "0",
            "8",
            "25",
            "3",
            "33",
            "128",
            "10",
            "--coverage",
            str(bound),
        ],
        cwd=root,
        text=True,
    ).splitlines()
    if len(lines) != 1 + len((root / "queries").read_text().splitlines()):
        raise ValueError("incomplete replay")
    return lines


BOUNDS = (0, 256, 1024, -256, -1024)


def evaluate(lines, skip=0):
    data = lines[1 + skip :]
    entries = [int(row.split()[4]) for row in data]
    return dict(
        **summarize(list(parse(data))),
        visits=sum(int(row.split()[3]) for row in data),
        entries=sum(entries),
        max_entries=max(entries),
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("inputs", nargs="+", type=Path)
    p.add_argument(
        "--binary",
        type=Path,
        help="read cohort directories instead of saved cov<bound>.out traces",
    )
    args = p.parse_args()
    reports = {}
    for path in args.inputs:
        for bound in BOUNDS:
            lines = (
                replay(args.binary.resolve(), path, bound)
                if args.binary
                else (path / f"cov{bound}.out").read_text().splitlines()
            )
            count = lines[0].split()[0]
            if len(lines) != 1001:
                raise ValueError("expected 1000 queries")
            reports.setdefault(count, {})[bound] = evaluate(lines)
    print(json.dumps(reports, indent=2))

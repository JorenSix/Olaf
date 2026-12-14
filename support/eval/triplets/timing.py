# SPDX-License-Identifier: AGPL-3.0-or-later
"""Measure timing hashes on identical compact triplets and query audio."""

import argparse
import json
from pathlib import Path
import subprocess
from sweep import BASE, FIELDS, metrics

MODES = {
    0: "compact",
    10: "thirds",
    13: "quarters",
    14: "eighths",
    11: "first8",
    4: "first5",
    12: "first4",
    15: "imbalance4",
    16: "shorter5",
    17: "center2",
    18: "center4",
    19: "center8",
    20: "centerThird",
    21: "centerFifth",
    22: "centerHalf",
    23: "tail16",
    24: "tail20",
    25: "tail24",
}


def variants():
    yield BASE, 6
    for mode in MODES:
        yield (2, 4, 0, 8, mode, 3, 33, 128, 10), 4


def measure(binary, root, fixture, policy, threshold, name=None):
    cases = fixture["cases"]
    if json.loads((root / "run.json").read_text())["fixture"] != fixture["fixture"]:
        raise ValueError("fixture mismatch")
    lines = subprocess.check_output(
        [binary, *map(str, policy), "--pressure"], cwd=root, text=True
    ).splitlines()
    info = dict(zip(FIELDS, map(float, lines[0].split()), strict=True))
    if int(root.name) != info["references"]:
        raise ValueError("incomplete index")
    rows = []
    unrelated = 0
    for q, line in zip(cases, lines[1:], strict=True):
        count, filename, *values, _ = line.split()
        if Path(q["file"]).stem != Path(filename).stem or int(values[1]) != q["start"]:
            raise ValueError("query mismatch")
        unrelated += int(count)
        rows.append(list(map(int, values)))
    seconds = sum(q["samples"] for q in cases) / 16000
    return dict(
        references=int(root.name),
        name=name or ("default" if policy == BASE else MODES[policy[4]]),
        policy=policy,
        minimum=threshold,
        seconds=seconds,
        generated=int(info["generated"]),
        occurrences=int(info["occurrences"]),
        unrelated=unrelated,
        unrelated_per_second=round(unrelated / seconds, 2),
        truncated=sum(r[-1] for r in rows),
        probes=sum(r[-3] for r in rows),
        summary=metrics(rows, threshold),
        acoustic=metrics(
            [r for r, q in zip(rows, cases) if q["kind"] == "acoustic"], threshold
        ),
        thresholds={t: metrics(rows, t) for t in (3, 4, 5, 6)},
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("binary", type=Path)
    p.add_argument("fixture", type=Path)
    p.add_argument("cohorts", type=Path, nargs="+")
    p.add_argument("--modes", type=int, nargs="+")
    args = p.parse_args()
    fixture = json.loads(args.fixture.read_text())
    for root in args.cohorts:
        for policy, t in variants():
            if args.modes and policy[4] not in args.modes:
                continue
            print(
                json.dumps(measure(args.binary.resolve(), root, fixture, policy, t)),
                flush=True,
            )

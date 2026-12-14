# SPDX-License-Identifier: AGPL-3.0-or-later
"""Screen additional bits with the merged FFT selector and coverage rule."""

import argparse
import json
from pathlib import Path
from itertools import product
from timing import measure


def variants():
    # A full 2x2x2 ablation, then sensitivity checks for each new parameter.
    primary = list(product((0, 2), (0, 2), (0, 1)))
    extra = [(m, 0, 0) for m in range(1, 9) if m != 2] + [(0, s, 0) for s in (1, 3)]
    for magnitude, span, asymmetry in primary + extra:
        mode = 128 + magnitude + 16 * span + 64 * asymmetry
        labels = []
        if magnitude:
            labels.append(
                ("within32-mag" if magnitude > 4 else "mag")
                + str(3 * ((magnitude - 1) % 4 + 1))
            )
        if span:
            labels.append(f"span{1 << (span + 2)}")
        if asymmetry:
            labels.append("tail24")
        yield "+".join(labels) or "control", (2, 4, 0, 0, mode, 5, 33, 128, 11)

    for limit, flag in ((16, 256), (8, 512)):
        for m in range(1, 5):
            mode = 128 + flag + 4 + m
            yield f"within{limit}-mag{3 * m}", (2, 4, 0, 0, mode, 5, 33, 128, 11)

    # Follow-up to the distance sweep. Combine the two individually
    # OTA-neutral candidates without changing the search radius.
    yield "within8-mag3+span8", (2, 4, 0, 0, 128 + 512 + 5 + 16, 5, 33, 128, 11)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("binary", type=Path)
    p.add_argument("fixture", type=Path)
    p.add_argument("cohorts", type=Path, nargs="+")
    p.add_argument("--primary", action="store_true")
    p.add_argument(
        "--also",
        nargs="+",
        default=[],
        choices=[name for name, _ in variants()],
        help="additional named variants alongside --primary",
    )
    args = p.parse_args()
    fixture = json.loads(args.fixture.read_text())
    for root in args.cohorts:
        for i, (name, policy) in enumerate(variants()):
            if args.primary and i >= 8 and name not in args.also:
                continue
            row = measure(args.binary.resolve(), root, fixture, policy, 6, name)
            if i == 0:
                control = row
            if (
                row["generated"] != control["generated"]
                or row["probes"] != control["probes"]
            ):
                raise ValueError("different triplets")
            row["fixture"] = fixture["fixture"]
            row["reduction"] = (
                round(1 - row["unrelated"] / control["unrelated"], 6)
                if control["unrelated"]
                else None
            )
            print(json.dumps(row), flush=True)

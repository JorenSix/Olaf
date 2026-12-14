# SPDX-License-Identifier: AGPL-3.0-or-later
"""Compare voting rules on cached cohorts without rebuilding LMDB."""

import argparse
from pathlib import Path
import json
from sweep import BASE, run


def variants():
    yield BASE
    for d in (7, 8, 9):
        for mode in (9, 10):
            yield (2, 4, 0, d, 0, 3, 33, 128, mode)
    for d, q in [(7, 6), (9, 4)]:
        for mode in [1, 4, 5, 6, 7, 8, 9]:
            if mode != 9 or q != 4:
                yield (2, q, 0, d, 0, 3, 33, 128, mode)
        for radius in [1, 2]:
            yield (2, q, 0, d, 0, radius, 33, 128, 1)
        for mode in [1, 4]:
            yield (2, q, 0, d, 10, 3, 33, 128, mode)


def thresholds(policy):
    return range(8, 29) if policy[-1] in (7, 8) else range(2, 9)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("sizes", nargs="+", type=int)
    p.add_argument("--compact-only", action="store_true")
    p.add_argument("--binary", type=Path)
    args = p.parse_args()
    for size in args.sizes:
        root = args.root.resolve() / str(size)
        for policy in variants():
            if args.compact_only and policy not in (
                BASE,
                (2, 4, 0, 8, 0, 3, 33, 128, 10),
            ):
                continue
            d = run(
                root,
                policy,
                False,
                thresholds(policy),
                args.binary.resolve() if args.binary else None,
            )
            print(
                json.dumps(
                    {
                        k: d[k]
                        for k in (
                            "references",
                            "policy",
                            "generated",
                            "occurrences",
                            "visits",
                            "truncated",
                            "probes",
                            "median_ms",
                            "p95_ms",
                            "thresholds",
                        )
                    }
                ),
                flush=True,
            )

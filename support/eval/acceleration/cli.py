# SPDX-License-Identifier: AGPL-3.0-or-later
"""Production CLI wall time including decoding and LMDB."""

import argparse
import json
import statistics
from pathlib import Path
from collections import Counter
from ..preset_comparison.desktop import PRESETS, cohorts, measure
from ..robustness.corpus import checksum


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("binary", "cache", "out"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--queries", type=int, default=1000)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    _, refs, cases = next(cohorts(args.cache.resolve(), []))
    result = []
    for preset, workers in [("olaf", n) for n in (1, 3, 5, 8, 11)] + [
        (p, 5) for p in PRESETS[1:]
    ]:
        d = measure(
            args.binary.resolve(),
            preset,
            refs,
            cases[: args.queries],
            args.out,
            workers,
        )
        rows = d.pop("rows")
        d.update(
            preset=preset,
            threads=workers,
            binary=checksum(args.binary),
            cases=len(rows),
            decisions=Counter(x[1] for x in rows),
            store_x=d["audio_seconds"] / d["store_wall"],
            query_x=sum(x[2] for x in rows) / d["query_wall"],
            p95_search=statistics.quantiles(
                [x[3] for x in rows], n=100, method="inclusive"
            )[94],
        )
        print(
            preset,
            workers,
            round(d["store_x"]),
            round(d["query_x"]),
            d["decisions"],
            flush=True,
        )
        result.append(d)
        (args.out / "cli.json").write_text(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()

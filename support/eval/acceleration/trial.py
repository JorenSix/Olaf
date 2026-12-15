# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build a disposable desktop-only filter trial, then alternate control/trial runs."""

import argparse
from pathlib import Path
import tempfile
import json
import shutil
import subprocess
from ..preset_comparison.desktop import measure, cohorts


def build(root, trial):
    src = root / "src"
    if trial:
        # Keep the stock spectrum producer and the entire matcher and LMDB path.
        # The trial links the two separate filter sources only into the scratch CLI.
        here = Path(__file__).parent
        for file in ("wide.c", "early.c"):
            shutil.copy(here / file, src / file)
        p = root / "build.zig"
        marker = '"src/olaf_features.c",'
        s = p.read_text()
        assert marker in s
        p.write_text(s.replace(marker, marker + ' "src/early.c", "src/wide.c",'))
        p = src / "olaf_features.c"
        s = p.read_text()
        assert s.count("olaf_ep_extractor_extract_power(") == 1
        p.write_text(
            s.replace("olaf_ep_extractor_extract_power(", "bench_early_power(")
        )
        p = src / "olaf_ep_extractor.h"
        p.write_text(
            p.read_text()
            + "\nstruct extracted_event_points *bench_early_power(Olaf_EP_Extractor *, const float *, int);\n"
        )
        p = src / "early.c"
        p.write_text(
            p.read_text().replace("olaf_max_filter(power,", "bench_wide_max(power,")
        )
        p = src / "olaf_max_filter.h"
        p.write_text(
            p.read_text() + "\nvoid bench_wide_max(const float *,size_t,float *);\n"
        )
    prefix = root / ("trial" if trial else "control")
    subprocess.run(
        ["zig", "build", "-Doptimize=ReleaseFast", "--prefix", prefix],
        cwd=root,
        check=True,
    )
    return prefix / "bin/olaf"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("cache", type=Path)
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--binaries", type=Path, nargs=2, metavar=("CONTROL", "TRIAL"))
    parser.add_argument("--workers", type=int, default=5)
    parser.add_argument("--queries", type=int, default=1000)
    a = parser.parse_args()
    a.out.mkdir(exist_ok=True, parents=True)
    _, refs, cases = next(cohorts(a.cache.resolve(), []))
    result = []
    with tempfile.TemporaryDirectory(dir=a.out.resolve()) as tmp:
        root = Path(tmp)
        if a.binaries:
            binaries = [p.resolve() for p in a.binaries]
        else:
            for f in ("build.zig", "build.zig.zon"):
                shutil.copy(f, root / f)
            for folder in ("src", "targets/cli"):
                shutil.copytree(folder, root / folder)
            binaries = [build(root, False), build(root, True)]
        baseline = None
        for i in range(a.repeats):
            subset = cases[: a.queries] if i == 0 else cases[: min(100, a.queries)]
            for k in (i % 2, 1 - i % 2):
                d = measure(binaries[k], "olaf", refs, subset, root, a.workers)
                rows = d.pop("rows")
                outcomes = [(r[1], r[4]) for r in rows]
                if baseline is None:
                    baseline = outcomes
                d.update(
                    trial=bool(k),
                    workers=a.workers,
                    repeat=i,
                    queries=len(rows),
                    differences=sum(
                        u != v
                        for u, v in zip(outcomes, baseline[: len(rows)], strict=True)
                    ),
                    query_seconds=sum(r[2] for r in rows),
                )
                print(i, k, d, flush=True)
                result.append(d)
                (a.out / "trial.json").write_text(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()

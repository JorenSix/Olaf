# SPDX-License-Identifier: AGPL-3.0-or-later
"""Profile the stock detector separately to keep timer overhead out of comparisons."""

import argparse
import json
from pathlib import Path
import subprocess
from run import samples, run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("cache", type=Path)
    args = parser.parse_args()
    w = args.work.resolve()
    here = Path(__file__).parent
    objects = [
        w / (f + ".o")
        for f in [
            "stock",
            "olaf_spectral_frontend",
            "olaf_config",
            "olaf_fp_extractor",
            "olaf_max_filter_perceptual_van_herk",
            "pffft",
        ]
    ]
    for src, defs in [
        (here / "bench.c", ["olaf_fp_extractor_hash=timed_hash"]),
        (
            Path("src/olaf_features.c"),
            [
                "olaf_fp_extractor_extract=timed_combine",
                "olaf_ep_extractor_extract_power=timed_detect",
            ],
        ),
        (Path("src/olaf_ep_extractor.c"), ["olaf_max_filter=timed_max"]),
        (here / "profile.c", []),
    ]:
        objects.append(w / ("timed_" + src.stem + ".o"))
        subprocess.run(
            [
                "cc",
                "-std=gnu11",
                "-O3",
                "-Isrc",
                "-Isrc/vendored/pffft",
                *["-D" + d for d in defs],
                "-c",
                src,
                "-o",
                objects[-1],
            ],
            check=True,
        )
    subprocess.run(["cc", *objects, "-lm", "-o", w / "timed"], check=True)
    rows = []
    for pair in (False, True):
        for query in (False, True):
            with subprocess.Popen(
                [w / "timed"],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
            ) as p:
                times, _ = run(p, samples(args.cache / "s00000.wav"), 1, query, pair, 6)
                p.stdin.close()
                if p.wait(timeout=10):
                    raise RuntimeError("profiling failed")
                frequency, peaks, combination, hashing = map(
                    float, p.stderr.read().split()
                )
                rows.append(
                    dict(
                        pair=pair,
                        query=query,
                        wall=sum(times[:, 2]),
                        spectral=sum(times[:, 1]),
                        frequency=frequency,
                        peaks=peaks,
                        combination=combination,
                        hashing=hashing,
                    )
                )
    (w / "profile.json").write_text(json.dumps(rows, indent=2))


if __name__ == "__main__":
    main()

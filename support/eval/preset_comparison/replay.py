# SPDX-License-Identifier: AGPL-3.0-or-later
"""Run the streaming pair matcher on real microphone captures."""

import argparse
import json
import subprocess
from pathlib import Path
from functools import lru_cache
from .desktop import sessions


def compile_host(src, target):
    files = [
        "features",
        "ep_extractor",
        "config",
        "fp_extractor",
        "max_filter_perceptual_van_herk",
        "fp_matcher",
    ]
    subprocess.run(
        [
            "cc",
            "-O3",
            "-std=gnu11",
            "-I",
            src,
            "-I",
            src / "vendored/pffft",
            "-I",
            src / "vendored/c-algorithms",
            Path(__file__).with_name("embedded.c"),
            *(src / f"olaf_{f}.c" for f in files),
            src / "vendored/c-algorithms/hash-table.c",
            src / "vendored/pffft/pffft.c",
            "-lm",
            "-o",
            target,
        ],
        check=True,
    )


@lru_cache(maxsize=3)
def pcm(path):
    return subprocess.check_output(
        [
            "ffmpeg",
            "-v",
            "error",
            "-i",
            path,
            "-ac",
            "1",
            "-ar",
            "16000",
            "-f",
            "f32le",
            "-",
        ]
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--before", type=Path, required=True)
    parser.add_argument("--after", type=Path, default=Path("src"))
    parser.add_argument("--captures", type=Path, nargs="+", required=True)
    parser.add_argument("--work", type=Path, required=True)
    a = parser.parse_args()
    a.work.mkdir(parents=True, exist_ok=True)
    for version in ("before", "after"):
        compile_host(getattr(a, version), a.work / version)
    rows = {}
    for name, refs, cases in sessions([x.resolve() for x in a.captures]):
        songs = {r["id"]: r["path"] for r in refs if r["indexed"]}
        for i, q in enumerate(cases):
            song = q["id"] if q["indexed"] else sorted(songs)[i % len(songs)]
            ref = pcm(songs[song])
            query = pcm(q["path"])
            expected = q["start"] / 16000
            for version in ("before", "after"):
                result = subprocess.check_output(
                    [
                        a.work / version,
                        str(len(ref) // 4),
                        str(len(query) // 4),
                        str(expected),
                        str(int(version == "after")),
                    ],
                    input=ref + query,
                )
                lines = result.decode().splitlines()
                if len(lines) != (112 if version == "after" else 1):
                    raise RuntimeError(lines)
                for line in lines:
                    values = line.split()
                    key = version + "-" + "-".join(values[:7])
                    (
                        first,
                        offset,
                        correct,
                        n,
                        prints,
                        peaks,
                        overflows,
                        extract,
                        match,
                        storage,
                        serial,
                    ) = map(float, values[7:])
                    if not n:
                        raise ValueError("empty reference")
                    if not q["indexed"]:
                        outcome = "fp" if first else "tn"
                        correct = 0
                    elif not first:
                        outcome = "fn"
                    else:
                        outcome = (
                            "tp"
                            if abs(offset - expected) <= 0.064001
                            else "mislocalized"
                        )
                    rows.setdefault(key, []).append(
                        dict(
                            session=name,
                            effect=q["effect"],
                            outcome=outcome,
                            led=first,
                            correct=correct,
                            serial=serial,
                            ref=song,
                            seconds=len(ref) / 64000,
                            duration=len(query) / 64000,
                            fps=n,
                            prints=prints,
                            peaks=peaks,
                            overflows=overflows,
                            extract=extract,
                            match=match,
                            storage=storage,
                        )
                    )
            if i % 20 == 0:
                print(name, i, flush=True)
    (a.work / "embedded.json").write_text(json.dumps(rows))


if __name__ == "__main__":
    main()

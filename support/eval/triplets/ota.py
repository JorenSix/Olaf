# SPDX-License-Identifier: AGPL-3.0-or-later
"""Evaluate paired original stimuli and physical captures in separate indexes."""

import argparse
import json
from pathlib import Path
import tempfile
import subprocess
from concurrent.futures import ThreadPoolExecutor
from sweep import BASE, metrics, classify


def session(root, source, voting=False, timing=False, coverage=False, refinement=False):
    captures = [q for q in json.loads(source.read_text()) if q["effect"] == "original"]
    refs = [
        r
        for r in json.loads((source.parents[1] / "manifest.json").read_text())[
            "records"
        ]
        if r["indexed"]
    ]
    ids = {r["id"]: i + 1 for i, r in enumerate(refs)}
    if not captures or any(
        (q["reference_id"] in ids) != q["indexed"] for q in captures
    ):
        raise ValueError(source)
    policies = [
        (BASE, 6),
        *[((*BASE[:4], h, *BASE[5:]), 6) for h in (1, 2, 3, 5, 6, 7, 8)],
        ((1, 4, 0, 0, 0, 2, 33, 128, 1), 4),
        ((2, 6, 0, 7, 0, 3, 33, 128, 1), 5),
    ]
    if voting:
        from voting import variants

        policies = [
            (policy, 6 if policy == BASE else 4 if policy[-1] == 10 else 5)
            for policy in variants()
            if policy[-1] in (0, 9, 10)
        ]
    if timing:
        from timing import variants

        policies = list(variants())
    if refinement:
        from refinement import variants

        policies = [(policy, 6) for _, policy in variants()]
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        out = Path(tmp)

        def convert(item):
            i, path = item
            pcm = subprocess.check_output(
                [
                    "ffmpeg",
                    "-v",
                    "error",
                    "-nostdin",
                    "-i",
                    path,
                    "-ar",
                    "16000",
                    "-ac",
                    "1",
                    "-f",
                    "f32le",
                    "-",
                ]
            )
            (out / f"{i}.ep").write_bytes(
                subprocess.check_output([root / "peaks"], input=pcm)
            )
            return len(pcm) // 4

        files = [r["path"] for r in refs] + [
            source.parent / q[k] for k in ("stimulus", "query") for q in captures
        ]
        with ThreadPoolExecutor(4) as pool:
            sizes = list(pool.map(convert, enumerate(files)))
        (out / "refs").write_text(
            "\n".join(f"{i}.ep {sizes[i]}" for i in range(len(refs)))
        )
        (out / "queries").write_text(
            "\n".join(
                f"{i}.ep {ids.get(q['reference_id'], 0)} {round(q['reference_start'] * 16000)}"
                for i, q in enumerate(captures * 2, len(refs))
            )
        )
        if coverage:
            from coverage_eval import replay, evaluate, BOUNDS

            return {
                bound: evaluate(replay(root / "replay", out, bound), len(captures))
                for bound in BOUNDS
            }
        result = []
        for policy, votes in policies:
            lines = subprocess.check_output(
                [root / "replay", *map(str, policy)], cwd=out, text=True
            ).splitlines()
            rows = [list(map(int, line.split()[1:6])) for line in lines[1:]]
            if len(rows) != 2 * len(captures):
                raise ValueError("incomplete replay")
            result.append(
                dict(
                    policy=policy,
                    minimum=votes,
                    stimulus=metrics(rows[: len(captures)], votes),
                    ota=metrics(rows[len(captures) :], votes),
                )
            )
            if timing or refinement:
                result[-1]["decisions"] = [
                    classify(row, votes) for row in rows[len(captures) :]
                ]
        return dict(references=len(refs), captures=len(captures), results=result)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("captures", nargs="+", type=Path)
    group = p.add_mutually_exclusive_group()
    group.add_argument("--voting", action="store_true")
    group.add_argument("--timing", action="store_true")
    group.add_argument("--coverage", action="store_true")
    group.add_argument("--refinement", action="store_true")
    args = p.parse_args()
    print(
        json.dumps(
            [
                session(
                    args.root.resolve(),
                    f.resolve(),
                    args.voting,
                    args.timing,
                    args.coverage,
                    args.refinement,
                )
                for f in args.captures
            ],
            indent=2,
        )
    )

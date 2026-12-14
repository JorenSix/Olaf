# SPDX-License-Identifier: AGPL-3.0-or-later
"""Summarize private scratch without publishing source names or traces."""

from pathlib import Path
import argparse
from collections import defaultdict
import random
import json


def compare(base, trial):
    if base["fixture"] != trial["fixture"]:
        raise ValueError("fixture changed")
    by_work = defaultdict(list)
    for a, b in zip(base["results"], trial["results"], strict=True):
        if a["case"] != b["case"]:
            raise ValueError("query order")
        if a["indexed"]:
            by_work[a["work"]].append(
                (
                    (b["reason"] == "tp") - (a["reason"] == "tp"),
                    (b["reason"] in ("tp", "mislocalized"))
                    - (a["reason"] in ("tp", "mislocalized")),
                )
            )
    rng = random.Random(base["seed"])
    samples = []
    groups = list(by_work.values())
    for _ in range(2000):
        rows = [r for g in rng.choices(groups, k=len(groups)) for r in g]
        samples.append([round(100 * sum(c) / len(rows), 3) for c in zip(*rows)])
    return [[sorted(c)[i] for i in (50, 1949)] for c in zip(*samples)]


def report(root, cli):
    rows = []
    for file in sorted(root.glob("[0-9]*-*.json")):
        d = json.loads(file.read_text())
        d.pop("outcomes")
        d["packed_mb_min"] = 0.96 * d["packed_bytes"] / d["samples"]
        rows.append(d)
    if len({r["version"] for r in rows}) != 1:
        raise ValueError("incomplete or mixed versions")
    result = dict(run=json.loads((root / "run.json").read_text()), screen=rows)
    if cli:
        docs = [json.loads(path.read_text()) for path in cli]
        result["cli"] = [
            dict(
                binary=d["binary_sha256"],
                generated=d["indexed_fingerprints"],
                summary=d["summary"],
                conditions=d["conditions"],
                delta_pp_95=compare(docs[0], d),
            )
            for d in docs
        ]
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("cli", nargs="*", type=Path)
    args = p.parse_args()
    report(args.root, args.cli)

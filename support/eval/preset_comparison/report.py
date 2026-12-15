# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build a self-contained comparison and aggregate JSON without audio paths."""

import argparse
import json
from collections import Counter
from pathlib import Path
from statistics import median
from .desktop import PRESETS


def subsets(rows):
    yield "All", rows
    if any(x["effect"] == "original" for x in rows):
        yield "Transformed", [x for x in rows if x["effect"] != "original"]
    for effect in sorted({x["effect"] for x in rows}):
        yield effect, [x for x in rows if x["effect"] == effect]


def score(rows):
    c = Counter(x["outcome"] for x in rows)
    fn = c["wrong"] + c["mislocalized"] + c["fn"]
    assert c.total() == c["tp"] + c["tn"] + c["fp"] + fn
    return dict(
        tp=c["tp"],
        tn=c["tn"],
        fp=c["fp"],
        fn=fn,
        wrong=c["wrong"],
        offset=c["mislocalized"],
        no_hit=c["fn"],
    )


def desktop(work, groups):
    summary = []
    for p in PRESETS:
        for version in ("before", "after"):
            runs = [
                json.loads((work / f"{g}-{version}-{p}.json").read_text())
                for g in groups
            ]
            rows = [
                dict(effect=e, outcome=o, duration=d)
                for run in runs
                for e, o, d, *_ in run["rows"]
            ]
            seconds = sum(run["audio_seconds"] for run in runs)
            summary.append(
                dict(
                    preset=p,
                    version=version,
                    references=sum(run["indexed"] for run in runs),
                    MB_min=round(
                        sum(run["bytes"] for run in runs) * 60 / seconds / 1e6, 4
                    ),
                    prints_s=round(
                        sum(run["fingerprints"] for run in runs) / seconds, 2
                    ),
                    store_x=round(seconds / sum(run["store_wall"] for run in runs), 1),
                    query_x=round(
                        sum(r["duration"] for r in rows)
                        / sum(run["query_wall"] for run in runs),
                        1,
                    ),
                    scores={e: score(b) for e, b in subsets(rows)},
                )
            )
    return summary


def streaming(rows):
    correct = [x["correct"] for x in rows if x["correct"]]
    return dict(
        **score(rows),
        ever=len(correct),
        median_s=round(median(correct), 3) if correct else None,
        serial_fp=sum(x["serial"] > 0 and x["outcome"] in ("tn", "fp") for x in rows),
        serial_positive=sum(
            x["serial"] > 0 and x["outcome"] not in ("tn", "fp") for x in rows
        ),
    )


def embedded(data):
    summary = []
    for key, rows in data.items():
        version, *settings = key.split("-")
        hop, bin_max, reuse, batch, votes, cap, radius = map(int, settings)
        refs = {(x["session"], x["ref"]): x for x in rows}.values()
        density = sum(x["fps"] for x in refs) / sum(x["seconds"] for x in refs)
        summary.append(
            dict(
                version=version,
                hop=hop,
                bin_max=bin_max,
                reuse=reuse,
                batch=batch,
                votes=votes,
                cap=cap,
                radius=radius,
                buffer_bytes=8 * cap,
                host_workspace=rows[0]["storage"],
                prints_s=round(density, 2),
                KB_min=round(density * 8 * 60 / 1000, 2),
                query_x=round(
                    sum(x["duration"] for x in rows)
                    / sum(x["extract"] + x["match"] for x in rows),
                    1,
                ),
                batch_hits=int(sum(x["overflows"] for x in rows)),
                peak_hits=int(sum(x["peaks"] for x in rows)),
                scores={e: streaming(b) for e, b in subsets(rows)},
            )
        )
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("out", type=Path)
    a = parser.parse_args()
    data = json.loads((a.work / "embedded.json").read_text())
    key = next(k for k in data if k.startswith("before-"))
    baseline = data[key]
    groups = sorted({x["session"] for x in baseline})
    if len(data) != 113:
        raise ValueError("incomplete sweep")
    for rows in data.values():
        for b, r in zip(baseline, rows, strict=True):
            if any(b[f] != r[f] for f in ("ref", "effect", "session", "duration")):
                raise ValueError("unpaired replay")
    fields = ["outcome", "led", "correct", "serial", "prints", "fps"]
    changes = sum(
        any(b[f] != r[f] for f in fields)
        for b, r in zip(baseline, data[key.replace("before", "after")], strict=True)
    )
    result = dict(
        digital=desktop(a.work, ["digital"]),
        ota=desktop(a.work, groups),
        embedded=embedded(data),
        changed_replays=changes,
    )
    for run in result["ota"]:
        for effect, scorecard in result["embedded"][0]["scores"].items():
            s = run["scores"][effect]
            if (s["tp"] + s["fn"], s["fp"] + s["tn"]) != (
                scorecard["tp"] + scorecard["fn"],
                scorecard["fp"] + scorecard["tn"],
            ):
                raise ValueError("inconsistent cohorts")
    a.out.mkdir(parents=True, exist_ok=True)
    raw = json.dumps(result, allow_nan=False)
    (a.out / "comparison.json").write_text(raw + "\n")
    (a.out / "index.html").write_text(
        Path(__file__)
        .with_name("template.html")
        .read_text()
        .replace("__DATA__", raw.replace("<", "\\u003c"))
    )


if __name__ == "__main__":
    main()

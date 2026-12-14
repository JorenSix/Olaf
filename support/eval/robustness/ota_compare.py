"""Pair physical captures with the exact digital controls from a benchmark."""

import argparse
import csv
import json
from pathlib import Path
import sqlite3
import sys


def pairs(rows):
    controls = {}
    captures = []
    for row in rows:
        key = tuple(row[k] for k in ("strategy", "id", "start", "duration", "a", "p"))
        if row["kind"] == "physical":
            captures.append((key, row))
        elif "sha256" in row:
            controls[key + (row["kind"], row["sha256"])] = row
    if not captures:
        raise ValueError("no physical captures in benchmark")
    for key, row in captures:
        capture = row["capture"]
        control = controls.get(key + (capture["effect"], capture["stimulus_sha256"]))
        if control is None:
            raise ValueError(f"missing checksummed digital control for {row['query_id']}")
        quality = capture["quality"]
        pair = {k: row[k] for k in ("strategy", "id", "indexed", "start", "duration", "a", "p")}
        pair.update(
            effect=capture["effect"], environment=capture["environment"],
            player_gain=capture.get("player_gain"),
            drift_ms=quality["drift_ms"], warnings=" | ".join(quality["warnings"]),
        )
        for name, result in (("digital", control), ("physical", row)):
            pair[name + "_query"] = result["query_id"]
            pair[name + "_outcome"] = result.get("outcome", "error")
            hits = result.get("candidates", [])
            hit = hits[0] if hits and hits[0]["correct"] else {}
            for metric in ("offset_error", "time_error_pct", "pitch_error_cents"):
                pair[name + "_" + metric] = hit.get(metric)
        yield pair


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work_dir", type=Path)
    args = parser.parse_args()
    path = (args.work_dir / "results.sqlite").resolve()
    with sqlite3.connect(path.as_uri() + "?mode=ro", uri=True) as db:
        records = db.execute("SELECT payload FROM results ORDER BY key")
        try:
            rows = list(pairs(json.loads(payload) for payload, in records))
        except (KeyError, ValueError) as exc:
            parser.error(str(exc))
    writer = csv.DictWriter(sys.stdout, fieldnames=list(rows[0]))
    writer.writeheader()
    writer.writerows(rows)


if __name__ == "__main__":
    main()

"""Join every historical holdout error to its waveform evidence without rescoring."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path


def summarize(run):
    root = run.parent.parent
    evidence = root / "audit" / run.name
    summary = json.loads((run / "summary.json").read_text())
    rows, outcomes = [], Counter()
    for path in sorted(run.glob("*.json")):
        if path.name == "summary.json":
            continue
        row = json.loads(path.read_text())
        if row["correct"]:
            outcome = "localized" if row["error"] <= .064 else "mislocalized"
        elif row["indexed"]:
            outcome = "wrong_id" if row["accepted"] else "miss"
        else:
            outcome = "false_accept" if row["accepted"] else "true_negative"
        outcomes[outcome] += 1
        if outcome in ("true_negative", "localized"):
            continue
        hit = row["hit"]
        case = dict(source=row["source"], query=row["sha256"], outcome=outcome,
                    duration=row["duration"], kind=row["kind"],
                    matched=hit.get("match_identifier"), score=hit.get("score"),
                    offset=hit.get("reference_offset"))
        if outcome in ("wrong_id", "false_accept"):
            audit = json.loads((evidence / path.name).read_text())
            if any(row[k] != audit[k] for k in ("indexed", "duration", "kind")):
                raise ValueError(f"mismatched evidence for {path.name}")
            checks = audit["checks"]
            if not checks or any(not 0 <= v["similarity"] <= 1+1e-12
                                 or not math.isfinite(v["shift"]) for v in checks):
                raise ValueError(f"invalid waveform evidence for {path.name}")
            case.update(checks=checks, best_similarity=max(v["similarity"] for v in checks))
        rows.append(case)
    totals = summary["all"]
    if (outcomes.total() != totals["count"]
            or outcomes["localized"] != totals["within_window"]
            or outcomes["false_accept"] != totals["false_accepts"]
            or outcomes["true_negative"] + outcomes["false_accept"]
               != totals["count"] - totals["positive"]):
        raise ValueError("holdout totals disagree with the original report")
    return dict(binary=summary["binary"], lookup=summary["lookup"], outcomes=outcomes,
                high_similarity={k: sum(c["outcome"] == k and c["best_similarity"] > .90
                                        for c in rows) for k in ("wrong_id", "false_accept")},
                cases=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path, help="holdout/<build or lookup-build>")
    args = parser.parse_args()
    print(json.dumps(summarize(args.run), indent=2, allow_nan=False, sort_keys=True))

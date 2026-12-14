"""Re-query checksummed clips against a verified historical benchmark index."""
import argparse
import json
import os
from pathlib import Path
import subprocess as sp
import time
import shutil
import tempfile
from scale_index import sha, save
from scale_query import metrics


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("goal", type=int)
    parser.add_argument("--lookup", choices=["broad", "anchor_window", "exact_geometry", "ratio_window", "adaptive"], default="exact_geometry")
    parser.add_argument("--temporary-snapshot", action="store_true",
                        help="Remove only the newly created temporary copy after this run")
    args = parser.parse_args()
    if args.temporary_snapshot:
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            compare(args, Path(scratch))
    else:
        compare(args, Path.cwd())


def compare(args, directory):
    state = json.loads(Path("state.json").read_text())
    goal = args.goal
    if goal not in state["completed"]:
        raise ValueError("incomplete stage")
    stage = json.loads(Path(f"stage-{goal}.json").read_text())
    snapshot = (directory / f"snapshot-{goal}").absolute()
    if goal == len(state["items"]) == 5000:
        snapshot = Path("trial/.olaf/db").absolute()
    elif not snapshot.exists():
        # A sorted snapshot can be much smaller than the original LMDB
        # high-water mark. Cap the helper itself and reserve 2 GiB for growth.
        available = shutil.disk_usage(directory).free - 2 * 1024**3
        if available < stage["buckets"]["occurrences"] * 16:
            raise RuntimeError("insufficient scratch space for checkpoint copy")
        limit = None
        if available < stage["bytes"]:
            import resource  # Linux scratch host only

            def limit():
                soft, hard = resource.getrlimit(resource.RLIMIT_FSIZE)
                cap = available if soft == resource.RLIM_INFINITY else min(soft, available)
                resource.setrlimit(resource.RLIMIT_FSIZE, (cap, hard))

        ids = [str(x["store"]["internal_id"]) for x in state["items"][:goal]]
        sp.run(["./snapshot", "trial/.olaf/db", snapshot], check=True,
               input="\n".join([str(goal), *ids]), text=True, preexec_fn=limit)
    actual = json.loads(sp.check_output(["./buckets", snapshot]))
    if actual != stage["buckets"]:
        raise ValueError("checkpoint occupancy mismatch")
    home = Path(f"comparison-{goal}-{args.lookup}-{sha(args.binary)[:16]}").absolute()
    (home / ".olaf").mkdir(parents=True, exist_ok=True)
    save(home / ".olaf/olaf_config.json", dict(preset="robust", robust_lookup=args.lookup,
                                               db_folder=str(snapshot) + "/"))
    rows = []
    for path in sorted(Path(".").glob(f"stage-{goal}-*.json")):
        wav = Path("queries") / (path.stem.split("-")[-1] + ".wav")
        if sha(wav) != json.loads(wav.with_suffix(".json").read_text())["sha256"]:
            raise ValueError("cached query changed")
        record = home / path.name
        if record.exists():
            rows.append(json.loads(record.read_text()))
            continue
        row = json.loads(path.read_text())
        expected = next((x["path"] for x in state["items"][:goal] if x["digest"] == row["source"]), None)
        if bool(expected) != row["indexed"]:
            raise ValueError("ground truth mismatch")
        start = time.monotonic()
        result = json.loads(sp.check_output([args.binary.resolve(), "query", "--format", "json", wav],
                                           env=dict(os.environ, HOME=str(home), TMPDIR=str(home)), timeout=180))
        wall = time.monotonic() - start
        hit = next((x for x in result["matches"] if x["match_count"]), {})
        row.update(wall=wall, search=result["search_time_seconds"], accepted=bool(hit),
                   correct=bool(expected and hit.get("path") == expected),
                   error=abs(hit["reference_offset"] - 55) if hit else None, hit=hit)
        save(record, row)
        rows.append(row)
    if len(rows) != stage["all"]["count"]:
        raise ValueError("missing records")
    summary = dict(n=goal, lookup=args.lookup, binary=sha(args.binary), all=metrics(rows))
    for group in ("kind", "duration", "indexed"):
        summary[group] = {str(v): metrics([r for r in rows if r[group] == v])
                          for v in set(r[group] for r in rows)}
    save(home / "summary.json", summary)
    print(goal, args.lookup, summary["all"], flush=True)


if __name__ == "__main__":
    main()

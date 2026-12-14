"""Measure pressure for the same positive and negative 20-second queries."""
from pathlib import Path
import json
import os
import subprocess as sp
import argparse
from scale_index import save, sha

state = json.loads(Path("state.json").read_text())
os.environ["HOME"] = str(Path("trial").absolute())
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("binary", type=Path)
parser.add_argument("--helper", type=Path, default=Path("pressure"))
group = parser.add_mutually_exclusive_group()
for name in ("anchor-window", "exact-geometry", "ratio-window", "adaptive"):
    group.add_argument("--" + name, dest="policy", action="store_const", const=name)
args = parser.parse_args()
binary = args.binary.resolve()
if sha(binary) != state["identity"]["binary"]:
    raise ValueError("use the same Olaf executable")
mode = {"anchor-window": "window", None: "broad"}.get(args.policy, args.policy)
helper = args.helper.resolve(strict=True)
expected = {item["digest"]: item["store"]["internal_id"] for item in state["items"]}
for goal in state["completed"]:
    out = Path(f"pressure-{mode}-{goal}.json")
    if out.exists():
        continue
    ids = [str(x["store"]["internal_id"]) for x in state["items"][:goal]]
    rows = []
    for path in sorted(Path(".").glob(f"stage-{goal}-*.json")):
        row = json.loads(path.read_text())
        if row["duration"] != 20 or row["kind"] != "original":
            continue
        wav = Path("queries") / (path.stem.split("-")[-1] + ".wav")
        if sha(wav) != json.loads(wav.with_suffix(".json").read_text())["sha256"]:
            raise ValueError("cached query changed")
        lines = sp.check_output([binary, "print", wav], text=True).splitlines()
        data = [str(goal), *ids]
        for line in lines:
            item = json.loads(line)
            if item["type"] == "fingerprint":
                data.append(f"{item['hash']} {item['frame']}")
        command = [helper, "trial/.olaf/db"]
        if args.policy:
            command.append("--" + args.policy)
        values = sp.check_output(command, text=True, input="\n".join(data)).split()
        accepted = len(values) == 7
        correct = accepted and int(values[5]) == expected.get(row["source"])
        localized = correct and abs(float(values[6]) - 55) <= 0.064
        keys = ["fingerprints", "scans", "suppressed", "hits", "dropped"]
        rows.append(dict(source=row["source"], indexed=row["indexed"],
                         localized=int(localized), false_accept=int(accepted and not row["indexed"]),
                         **dict(zip(keys, map(int, values[:5]), strict=True))))
    if len(rows) != 8:
        raise ValueError("incomplete cohort")
    totals = {k: sum(row[k] for row in rows) for k in keys + ["localized", "false_accept"]}
    save(out, dict(rows=rows, totals=totals, helper_sha256=sha(helper)))
    print(goal, totals, flush=True)

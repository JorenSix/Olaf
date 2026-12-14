"""One new query per source for the completed scaling index. Run in benchmark scratch."""
import argparse
import json
import os
from pathlib import Path
import random
import shutil
import subprocess as sp
import time
import wave

from scale_index import decode, sha, save, SEED, RATE
from scale_query import query, metrics


def schedule():
    effects = {"original": "anull"}
    for factor in (0.9, 1.1):
        effects[f"speed-{factor}"] = f"asetrate={round(RATE * factor)},aresample={RATE}"
        for kind in ("pitch", "tempo"):
            effects[f"{kind}-{factor}"] = f"rubberband={kind}={factor}"
    return [(duration, kind, effect) for duration in (10, 20, 30) for kind, effect in effects.items()]


def prepare(root, state):
    if 3000 not in state["completed"]:
        raise ValueError("need the first 3000 indexed recordings")
    identity = state["identity"]
    manifest = root / "sources.jsonl"
    if sha(manifest) != identity["sources"]:
        raise ValueError("source list changed")
    sources = [json.loads(line)[0] for line in manifest.read_text().splitlines()]
    random.Random(SEED).shuffle(sources)
    positives = random.Random(43).sample(state["items"][4:3000], 84)
    spec = dict(identity=identity, positives=[x["digest"] for x in positives],
                cases=schedule(), seed=43, negatives=320)
    checkpoint = Path("plan.json")
    plan = dict(spec=spec, rows=[], tried=0, excluded=0)
    if checkpoint.exists():
        plan = json.loads(checkpoint.read_text())
        if plan["spec"] != json.loads(json.dumps(spec)):
            raise ValueError("holdout plan changed")
    seen = {x["digest"] for x in state["items"] + state["withheld"]}
    seen.update(row["source"] for row in plan["rows"])
    while len(plan["rows"]) < 404:
        if shutil.disk_usage(".").free < 2 * 1024**3:
            raise RuntimeError("low scratch space")
        i = len(plan["rows"])
        if i < 84:
            source = positives[i]["source"]
        else:
            if len(sources) - plan["tried"] <= state["cursor"]:
                raise ValueError("negative pool exhausted")
            source = sources[-1 - plan["tried"]]
            plan["tried"] += 1
        item = decode(source)
        if i < 84 and item.get("digest") != positives[i]["digest"]:
            raise ValueError("indexed PCM changed")
        if "error" in item or (i >= 84 and item["digest"] in seen):
            if "path" in item:
                Path(item["path"]).unlink()
            plan["excluded"] += 1
            save(checkpoint, plan)
            continue
        duration, kind, effect = spec["cases"][i % 21]
        path = query(item, duration, effect, identity["ffmpeg"])
        with wave.open(str(path)) as clip:
            seconds = clip.getnframes() / RATE
        plan["rows"].append(dict(indexed=i < 84, source=item["digest"], kind=kind,
                                 duration=duration, seconds=seconds, path=str(path), sha256=sha(path)))
        seen.add(item["digest"])
        save(checkpoint, plan)
        Path(item["path"]).unlink()
        if (i + 1) % 25 == 0:
            print("prepared", i + 1, flush=True)
    return plan


def evaluate(root, state, plan, binary, lookup):
    if 5000 not in state["completed"] or len(state["items"]) != 5000:
        raise ValueError("finish the scaling index before recognition")
    indexed = {x["digest"]: x["path"] for x in state["items"]}
    if len(indexed) != 5000 or len({x["source"] for x in plan["rows"]}) != 404:
        raise ValueError("duplicate recording")
    for row in plan["rows"]:
        if row["indexed"] != (row["source"] in indexed) or sha(Path(row["path"])) != row["sha256"]:
            raise ValueError("holdout overlap or query changed")
    build = sha(binary)
    # Keep the original preregistered checkpoint path and isolate any replays.
    home = Path(build if lookup == "ratio_window" else f"{lookup}-{build}").absolute()
    (home / ".olaf").mkdir(parents=True, exist_ok=True)
    config = dict(preset="robust", robust_lookup=lookup,
                  db_folder=str(root / "trial/.olaf/db") + "/")
    save(home / ".olaf/olaf_config.json", config)
    results = []
    for row in plan["rows"]:
        record = home / (row["sha256"] + ".json")
        if not record.exists():
            start = time.monotonic()
            data = json.loads(sp.check_output([binary, "query", "--format", "json", row["path"]],
                                              env=dict(os.environ, HOME=str(home), TMPDIR=str(home)), timeout=180))
            elapsed = time.monotonic() - start
            hit = next((h for h in data["matches"] if h["match_count"]), {})
            save(record, dict(row, wall=elapsed, search=data["search_time_seconds"], accepted=bool(hit),
                              correct=bool(row["indexed"] and hit.get("path") == indexed[row["source"]]),
                              error=abs(hit["reference_offset"] - 55) if hit else None, hit=hit))
        results.append(json.loads(record.read_text()))
    summary = dict(binary=build, lookup=lookup, n=5000, all=metrics(results))
    for k in ("kind", "duration", "indexed"):
        summary[k] = {str(v): metrics([r for r in results if r[k] == v]) for v in set(r[k] for r in results)}
    save(home / "summary.json", summary)
    print(summary["all"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, help="also evaluate after the 5000-source checkpoint")
    parser.add_argument("--lookup", choices=["ratio_window", "adaptive"], default="ratio_window",
                        help="Use adaptive only for a separate follow-up to the fixed trial")
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True) if args.binary else None
    root = Path.cwd()
    state = json.loads(Path("state.json").read_text())
    if sp.check_output(["ffmpeg", "-version"], text=True).splitlines()[0] != state["identity"]["ffmpeg"]:
        raise ValueError("FFmpeg changed")
    (root / "holdout").mkdir(exist_ok=True)
    os.chdir(root / "holdout")
    Path("queries").mkdir(exist_ok=True)
    Path("clips").mkdir(exist_ok=True)
    os.environ["TMPDIR"] = str(Path.cwd())
    plan = prepare(root, state)
    print(len(plan["rows"]), "cached queries", plan["excluded"], "excluded sources")
    if binary:
        evaluate(root, state, plan, binary, args.lookup)

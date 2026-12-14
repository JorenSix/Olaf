"""Fixed cohort, no audio written outside benchmark scratch."""
import collections
import hashlib
import json
import math
from pathlib import Path
import subprocess as sp
import sys
import time
import wave
from scale_index import RATE, SEED, save, sha


def query(item, seconds, effect, ffmpeg):
    spec = dict(source=item["digest"], start=RATE * 55, samples=RATE * seconds,
                rate=RATE, effect=effect, ffmpeg=ffmpeg, seed=SEED, generator=1)
    key = hashlib.sha256(json.dumps(spec, sort_keys=True).encode()).hexdigest()
    dest = Path("queries") / (key + ".wav")
    meta = dest.with_suffix(".json")
    if meta.exists() and dest.exists() and sha(dest) == json.loads(meta.read_text())["sha256"]:
        return dest
    tmp = dest.with_suffix(".tmp.wav")
    sp.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-ss", "55", "-t",
            str(seconds), "-i", item["path"], "-af", effect, "-ar", str(RATE),
            "-ac", "1", str(tmp)], check=True)
    with wave.open(str(tmp)) as f:
        if f.getframerate() != RATE or f.getnframes() < RATE * seconds * 0.85:
            raise ValueError("invalid query")
    tmp.replace(dest)
    save(meta, dict(spec=spec, sha256=sha(dest)))
    return dest


def metrics(rows):
    latency = sorted(r["wall"] for r in rows)
    n = len(rows)
    total = sum(latency)
    return dict(count=n, qps=n / total, realtime=sum(r["seconds"] for r in rows) / total,
                positive=sum(r["indexed"] for r in rows),
                correct=sum(r["correct"] for r in rows),
                within_window=sum(r["correct"] and r["error"] <= 0.064 for r in rows),
                false_accepts=sum(not r["indexed"] and r["accepted"] for r in rows),
                mean_search_ms=1000 * sum(r["search"] for r in rows) / n,
                **{f"p{x}_ms": 1000 * latency[math.ceil(x * n / 100) - 1] for x in (50, 95, 99)})


def main():
    binary, goal = sys.argv[1:]
    state = json.loads(Path("state.json").read_text())
    assert len(state["items"]) == int(goal)
    checkpoint = Path(f"stage-{goal}.json")
    summary = json.loads(checkpoint.read_text())
    Path("queries").mkdir(exist_ok=True)
    ffmpeg = state["identity"]["ffmpeg"]
    rows = []
    effects = {"original": "anull"}
    for factor in (0.9, 1.1):
        effects[f"speed-{factor}"] = f"asetrate={round(RATE * factor)},aresample={RATE}"
        for kind in ("pitch", "tempo"):
            effects[f"{kind}-{factor}"] = f"rubberband={kind}={factor}"
    for indexed, group in [(True, state["items"][:4]), (False, state["withheld"])]:
        for i, item in enumerate(group):
            for seconds in (10, 20, 30):
                for kind, effect in effects.items():
                    if not indexed and kind != "original" and i != 0:
                        continue
                    path = query(item, seconds, effect, ffmpeg)
                    record = Path(f"stage-{goal}-{path.stem}.json")
                    if record.exists():
                        rows.append(json.loads(record.read_text()))
                        continue
                    start = time.monotonic()
                    result = json.loads(sp.check_output([binary, "query", "--format", "json", str(path)], timeout=180))
                    wall = time.monotonic() - start
                    hit = next((h for h in result["matches"] if h["match_count"]), {})
                    row = dict(indexed=indexed, source=item["digest"], kind=kind, duration=seconds,
                               wall=wall, search=result["search_time_seconds"],
                               seconds=result["query_duration_seconds"], accepted=bool(hit),
                               correct=indexed and hit.get("path") == item["path"],
                               error=abs(hit["reference_offset"] - 55) if hit else None, hit=hit)
                    save(record, row)
                    rows.append(row)
    summary["all"] = metrics(rows)
    for field in ("kind", "duration", "indexed"):
        groups = collections.defaultdict(list)
        for row in rows:
            groups[str(row[field])].append(row)
        summary[field] = {k: metrics(group) for k, group in groups.items()}
    summary["buckets"] = json.loads(sp.check_output(["./buckets", "trial/.olaf/db"]))
    save(checkpoint, summary)
    print(goal, summary["all"], summary["buckets"], flush=True)


if __name__ == "__main__":
    main()

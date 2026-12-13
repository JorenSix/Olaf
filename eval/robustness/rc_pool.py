"""Form a conservative candidate pool from complete 40 s screening sketches."""
import argparse
import json
from pathlib import Path

from . import source_groups as groups
from .corpus import checksum, save


def pool(root, ffmpeg):
    prior = set(groups.paths(root / "prior.jsonl"))
    new = set(groups.paths(root / "unseen.jsonl"))
    if prior & new:
        raise ValueError("prior and candidate paths overlap")
    allowed = prior | new
    cache = root / "screening/sketches"
    records = {}
    for meta in cache.glob("*.json"):
        row = json.loads(meta.read_text())
        if (row["key"] != meta.stem or row["samples"] != 640000 or
                row["path"] not in allowed or row["path"] in records or
                row["sketch"] != checksum(meta.with_suffix(".bin"))):
            raise ValueError("unexpected screening record")
        records[row["path"]] = row
    if not prior <= records.keys():
        raise ValueError("missing prior sketches")
    unique = {}
    for path in sorted(records):
        row = records[path]
        unique.setdefault(row["id"], row)
    candidates = list(unique.values())
    blocked = {records[p]["id"] for p in prior}
    links = 0
    # Quarantine both ends of every candidate edge, even if waveform
    # verification might have recovered one representative of a family.
    for i, j, *_ in groups.candidates(candidates, cache):
        blocked.update((candidates[i]["id"], candidates[j]["id"]))
        links += 1
    safe = [dict(id=r["id"], group=r["id"], path=r["path"], samples=r["samples"])
            for r in candidates if r["id"] not in blocked]
    return dict(records=safe, prior=checksum(root/"prior.jsonl"), sources=checksum(root/"unseen.jsonl"),
                identity=dict(version=groups.VERSION, seconds=40, ffmpeg=ffmpeg,
                              sketch=checksum(Path(groups.__file__).with_name("source_sketch.c"))),
                policy="exclude-all-candidate-edges", links=links, unique=len(unique),
                screened=len(records), missing=len(new)+len(prior)-len(records))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work_dir", type=Path)
    parser.add_argument("--ffmpeg-version", required=True, help="first line of screening ffmpeg -version")
    a = parser.parse_args()
    result = pool(a.work_dir, a.ffmpeg_version)
    save(a.work_dir/"isolated.json", result)
    print("Isolated",len(result["records"]),{k:result[k] for k in ("links","unique","screened","missing")})

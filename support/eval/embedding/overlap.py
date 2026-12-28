#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Find distractors that share audio with a fixture's source recordings.

Clean source audio is searched two ways: 10-second runs of Sven codes and Olaf votes
over the whole source. A distractor is dropped when either finds strong evidence, and
both scores are listed so the rule can be checked.
"""

import argparse
import json
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
import torch

import bake_off as b
import scale
from nmfp import Nmfp

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("large", type=Path)
p.add_argument("fixtures", type=Path, nargs="+")
p.add_argument("--count", type=int)
p.add_argument("--weights", required=True)
p.add_argument("--binary", required=True)
p.add_argument("--similarity", type=float, default=0.6)
p.add_argument("--votes", type=int, default=40)
a = p.parse_args()

lines = [json.loads(x) for x in (a.large / "shards.jsonl").read_text().splitlines()]
rows, _ = scale.distractors(a.large, a.count or sum(len(s["tracks"]) for s in lines))
tracks = [(t["id"], torch.tensor(e.astype(np.float32), device="mps"))
          for t, e in scale.shards(a.large, rows, "codes", "codes")]
index, model = b.Codes(tracks, "mps"), Nmfp(a.weights)
env = dict(os.environ, HOME=str(a.large / "olaf-home"))
known = {i for i, _ in tracks}


def votes(path):
    out = subprocess.run([a.binary, "query", "--format", "json", path], env=env, capture_output=True, text=True, check=True)
    best = {}
    for m in json.loads(out.stdout)["matches"]:
        best[m["path"]] = max(best.get(m["path"], 0), m["match_count"])
    return best


found, strongest = {}, []
for fixture in a.fixtures:
    refs, _ = b.load(fixture)
    with ThreadPoolExecutor(3) as pool:
        olaf = list(pool.map(votes, [r["path"] for r in refs]))
    for r, v in zip(refs, olaf):
        # Quarter-second codes keep the grid within 125 ms of the distractor's codes.
        e = model.embed(b.audio8k(r["path"]), 2000)
        best = torch.full((len(tracks),), -1.0, device="mps")
        for start in range(0, len(e) - 40, 20):
            sim = e[start : start + 40 : 2] @ index.x.T
            n = sim.shape[1] - 20
            run = sum(sim[k, k : k + n] for k in range(20)) / 20
            best.scatter_reduce_(0, index.lead[:n].clamp_min(0), torch.where(index.lead[:n] >= 0, run, -1.0), "amax")
        top = {index.ids[i]: round(best[i].item(), 3) for i in best.argsort(descending=True)[:5].tolist()}
        strongest.append(max(top.values()))
        for d in {*top, *v} & known:
            s, n = top.get(d, 0), v.get(d, 0)
            if s >= a.similarity or n >= a.votes:
                found.setdefault(d, []).append([fixture.name[:9], r["id"], "indexed" if r["indexed"] else "withheld", s, n])
for d, hits in sorted(found.items()):
    print(d, hits)
print(f"{len(found)} of {len(tracks)} distractors overlap. Similarity of the best run per source, sorted:",
      sorted(strongest, reverse=True)[:40])
(a.large / "drop.json").write_text(json.dumps(sorted(found)))

#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Choose recordings for the final test from tracks that never took part in training.

Every reserved track is searched in an index of all tracks, with clean excerpts of its own
NMFP codes. Copies of a recording under other names are found that way. A track with a copy
elsewhere cannot be withheld, and a match with a copy counts as correct.
"""

import argparse
import json
import random
import subprocess
from pathlib import Path

import numpy as np

import scale
from search_c import load_model

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("tool")
p.add_argument("model", type=Path)
p.add_argument("index", type=Path, help="index of all tracks")
p.add_argument("exclude", type=Path)
p.add_argument("output", type=Path)
p.add_argument("folders", type=Path, nargs="+")
p.add_argument("--reserve", type=int, default=12)
p.add_argument("--each", type=int, default=1000)
p.add_argument("--same", type=float, default=0.55, help="similarity of two copies")
a = p.parse_args()
rotation, _ = load_model(a.model)
names = json.loads((a.index / "names.json").read_text())
skip = set(json.loads(a.exclude.read_text()))
seconds, jobs = {}, []
for folder in a.folders:
    count = sum(len(json.loads(s)["tracks"]) for s in (folder / "shards.jsonl").read_text().splitlines())
    rows, _ = scale.distractors(folder, count)
    for t, e in scale.shards(folder, rows, "codes", "codes"):
        if int(t["id"][1:]) % a.reserve or t["id"] in skip or t["seconds"] < 200:
            continue
        seconds[t["id"]] = t["seconds"]
        for at in (40, 180, 320):
            v = np.repeat(e[at : at + 20].astype(np.float32) @ rotation, 4, axis=0)
            jobs.append((t["id"], v))
data = b"".join(np.array([1, len(v)], np.uint32).tobytes() + v.tobytes() for _, v in jobs)
lines = subprocess.run([a.tool, "query", a.index, a.model / "centers.bin"], input=data, capture_output=True, check=True).stdout.splitlines()
copies = {i: set() for i in seconds}
alone = 0
for (own, _), line in zip(jobs, lines):
    hits = [h.split(b",") for h in line.split()[1:]]
    alone += names[int(hits[0][0])] == own
    copies[own] |= {names[int(h[0])] for h in hits if float(h[1]) > a.same} - {own}
order = sorted(seconds)
random.Random(12).shuffle(order)
withheld = [i for i in order if not copies[i]][: a.each]
rest = [i for i in order if i not in set(withheld)]
# Withheld tracks must not appear as copies of indexed ones either.
indexed = [i for i in rest if not copies[i] & set(withheld)][: a.each]
a.output.write_text(json.dumps(dict(
    withheld=withheld, indexed=indexed, seconds=seconds, copies={i: sorted(c) for i, c in copies.items() if c})))
print(len(seconds), "reserved tracks,", sum(map(bool, copies.values())), "have copies,", len(withheld), "withheld,",
      len(indexed), "indexed, own track first in", alone, "of", len(jobs))

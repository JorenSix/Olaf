#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Load the output of `encode.py tracks` into an index for the olaf program."""

import argparse
import json
import subprocess
from pathlib import Path

import numpy as np

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("tool")
p.add_argument("model", type=Path)
p.add_argument("index", type=Path)
p.add_argument("folders", type=Path, nargs="+")
p.add_argument("--exclude", type=Path, nargs="*", default=[], help="JSON lists of tracks to leave out, or the choice for final_queries.py")
p.add_argument("--first", type=int, default=1, help="identifier of the first recording")
a = p.parse_args()
skip = set()
for path in a.exclude:
    data = json.loads(path.read_text())
    skip |= set(data["withheld"] if isinstance(data, dict) else data)
a.index.mkdir(parents=True, exist_ok=True)
number, left = a.first, 0
with subprocess.Popen([a.tool, a.index, a.model], stdin=subprocess.PIPE) as tool:
    for folder in a.folders:
        with open(folder / "codes.bin", "rb") as codes, open(folder / "tracks.jsonl") as tracks:
            for line in tracks:
                t = json.loads(line)
                data = codes.read(34 * t["codes"])
                # Filler made from a withheld or excluded track goes too.
                if t["id"].split("-")[-1] in skip:
                    left += 1
                    continue
                name = t["id"].encode()
                head = np.array([number, t["codes"], len(name), round(1000 * t["seconds"])], np.uint32)
                tool.stdin.write(head.tobytes() + name + data)
                number += 1
    tool.stdin.close()
    if tool.wait():
        raise SystemExit("loading failed")
print(number - a.first, "loaded,", left, "left out")

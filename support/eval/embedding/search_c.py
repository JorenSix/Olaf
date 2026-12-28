#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Evaluate the Sven C index and search on prepared codes.

`cells` fits cell centers and a random rotation on distractors. `store` builds an index
of a fixture's references and all distractors. `query` searches it and writes results
for bake_off.py.
"""

import argparse
import json
import subprocess
from pathlib import Path

import numpy as np
import torch

import bake_off as b
import scale

CELLS = 65536


def load_model(folder):
    centers = np.fromfile(folder / "centers.bin", np.int8).reshape(CELLS, 128)
    return np.fromfile(folder / "rotation.bin", np.float32).reshape(128, 128), centers


def cells(a):
    torch.manual_seed(1)
    rotation = torch.linalg.qr(torch.randn(128, 128))[0]
    rows, _ = scale.distractors(a.large, a.count)
    x = np.concatenate([e for _, e in scale.shards(a.large, rows, "codes", "codes")]).astype(np.float32)
    x = torch.tensor(x[np.random.default_rng(1).permutation(len(x))[: 20 * CELLS]]).to("mps") @ rotation.to("mps")
    c = x[:CELLS].clone()
    for _ in range(8):
        near = torch.cat([(p @ c.T).argmax(1) for p in x.split(16384)])
        c = torch.nn.functional.normalize(torch.zeros_like(c).index_add_(0, near, x) + 1e-6 * c, dim=1)
    a.model.mkdir(parents=True, exist_ok=True)
    rotation.numpy().astype(np.float32).tofile(a.model / "rotation.bin")
    c = c.cpu().numpy()
    (c * 127 / np.abs(c).max()).round().astype(np.int8).tofile(a.model / "centers.bin")
    print(len(x), "codes, scale", 127 / np.abs(c).max())


def tracks(a):
    for name, e in torch.load(a.scratch / "nmfp-refs.pt", map_location="cpu"):
        yield name, e.numpy()
    for large in a.large:
        lines = [json.loads(s) for s in (large / "shards.jsonl").read_text().splitlines()]
        rows, drop = scale.distractors(large, a.count or sum(len(s["tracks"]) for s in lines))
        for t, e in scale.shards(large, rows, "codes", "codes"):
            if t["id"] not in drop:
                yield t["id"], e.astype(np.float32)


def store(a):
    rotation, centers = load_model(a.model)
    center = torch.tensor(centers, dtype=torch.float32, device="mps")
    a.index.mkdir(parents=True)
    names = []
    with subprocess.Popen([a.tool, "store", a.index, a.model / "centers.bin"], stdin=subprocess.PIPE) as tool:
        for name, e in tracks(a):
            v = e @ rotation
            v /= np.linalg.norm(v, axis=1, keepdims=True)
            near = (torch.tensor(v, device="mps") @ center.T).argmax(1).cpu().numpy().astype(np.uint16)
            tool.stdin.write(np.array([len(names), len(v), 1], np.uint32).tobytes())
            tool.stdin.write(v.astype(np.float32).tobytes() + near.tobytes())
            names.append(name)
        tool.stdin.close()
        if tool.wait():
            raise SystemExit("storing failed")
    (a.index / "names.json").write_text(json.dumps(names))


def query(a):
    rotation, _ = load_model(a.model)
    names = json.loads((a.index / "names.json").read_text())
    _, cases = b.load(a.fixture)
    cached = np.load(a.queries)
    with subprocess.Popen([a.tool, "query", a.index, a.model / "centers.bin"], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, text=False) as tool:
        rows = []
        for i, q in enumerate(cases):
            v = cached[str(i)].astype(np.float32) @ rotation
            tool.stdin.write(np.array(v.shape[:2], np.uint32).tobytes() + v.astype(np.float32).tobytes())
            tool.stdin.flush()
            if i >= 8:  # Keep the pipe filled without waiting for every answer.
                rows.append(tool.stdout.readline())
        tool.stdin.close()
        rows += tool.stdout.read().splitlines()
    keep = ("id", "indexed", "kind", "strength", "start", "duration", "a", "p", "file")
    out = []
    for q, line in zip(cases, rows):
        ms, *hits = line.split()
        found = []
        for h in hits:
            i, similarity, score, offset, factor, pitch = h.split(b",")
            found.append(dict(path=names[int(i)], similarity=float(similarity), score=float(score), match_count=1,
                              reference_offset=float(offset), time_factor=float(factor),
                              pitch_factor=float(cached["warps"][int(pitch)])))
        out.append(dict(query={k: q[k] for k in keep}, candidates=found, ms=float(ms)))
    if len(out) != len(cases):
        raise SystemExit(f"{len(out)} answers for {len(cases)} queries")
    times = sorted(r["ms"] for r in out)
    info = dict(recordings=len(names), median_ms=times[len(times) // 2], p95_ms=times[int(0.95 * len(times))])
    b.save(a.output, dict(info=info, rows=out))
    print(a.output.name, info)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="command", required=True)
    s = sub.add_parser("cells")
    s.add_argument("model", type=Path)
    s.add_argument("large", type=Path)
    s.add_argument("--count", type=int, default=5000)
    s = sub.add_parser("store")
    s.add_argument("tool"), s.add_argument("model", type=Path), s.add_argument("index", type=Path)
    s.add_argument("scratch", type=Path, help="holds the fixture's reference codes")
    s.add_argument("large", type=Path, nargs="+")
    s.add_argument("--count", type=int, help="distractors per folder, default all")
    s = sub.add_parser("query")
    s.add_argument("tool"), s.add_argument("model", type=Path), s.add_argument("index", type=Path)
    s.add_argument("fixture", type=Path), s.add_argument("queries", type=Path), s.add_argument("output", type=Path)
    a = p.parse_args()
    dict(cells=cells, store=store, query=query)[a.command](a)


if __name__ == "__main__":
    main()

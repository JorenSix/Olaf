#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Compare compact storage formats for Sven codes on shortened development queries.

Only the stored codes are compressed. Query codes keep full precision, so each result is
what a lookup-table search over that format would give. Quantizers are fitted on
distractors, never on the references or queries.
"""

import argparse
import json
import time
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import torch
import torch.nn.functional as F

import bake_off as b
import scale

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("fixture", type=Path)
p.add_argument("scratch", type=Path)
p.add_argument("large", type=Path)
p.add_argument("queries", type=Path)
p.add_argument("output", type=Path)
p.add_argument("--count", type=int, default=5000)
p.add_argument("--positives", type=int, default=20, help="indexed queries per condition")
p.add_argument("--negatives", type=int, default=20, help="withheld queries per condition")
p.add_argument("--seconds", type=float, nargs="+", default=[2, 4])
p.add_argument("--formats", nargs="+")
a = p.parse_args()
dev = "mps"

rows, drop = scale.distractors(a.large, a.count)
names, parts = [], []
for name, e in torch.load(a.scratch / "nmfp-refs.pt", map_location="cpu"):
    names.append(name), parts.append(e.float())
first = sum(map(len, parts))
for t, e in scale.shards(a.large, rows, "codes", "codes"):
    if t["id"] not in drop:
        names.append(t["id"]), parts.append(torch.tensor(e.astype(np.float32)))
sizes = [len(e) for e in parts]
x = torch.cat(parts).to(dev)
torch.manual_seed(1)
sample = x[first + torch.randperm(len(x) - first)[:100000].to(dev)]
rotation = torch.linalg.qr(torch.randn(128, 128))[0].to(dev)


def scalar(bits):
    """Rotate, then give every dimension the same number of bits with fitted levels."""
    r = (sample @ rotation).flatten()
    r = r[torch.randperm(len(r))[:200000].to(dev)]
    n = 2**bits
    levels = torch.quantile(r, (torch.arange(n, device=dev) + 0.5) / n)
    for _ in range(30):
        near = (r[:, None] - levels).abs().argmin(1)
        levels = torch.stack([r[near == i].mean() for i in range(n)])
    cut = (levels[1:] + levels[:-1]) / 2
    return lambda y: levels[torch.bucketize((y @ rotation).contiguous(), cut)] @ rotation.T


def product(m):
    """m bytes: one of 256 fitted centroids for each group of 128 / m dimensions."""
    d = 128 // m
    s = sample.view(-1, m, d)
    c = s[torch.randperm(len(s))[:256].to(dev)].clone()
    nearest = lambda y: torch.stack([torch.cdist(y[:, i], c[:, i]).argmin(1) for i in range(m)], 1)
    for _ in range(12):
        near = nearest(s)
        for i in range(m):
            count = torch.zeros(256, device=dev).index_add_(0, near[:, i], torch.ones(len(s), device=dev))
            total = torch.zeros(256, d, device=dev).index_add_(0, near[:, i], s[:, i])
            c[:, i] = torch.where(count[:, None] > 0, total / count.clamp_min(1)[:, None], c[:, i])
    index = torch.arange(m, device=dev)
    return lambda y: c[nearest(y.view(-1, m, d)), index].reshape(-1, 128)


formats = {
    "full": (512, lambda: lambda y: y),
    "product-64": (64, lambda: product(64)),
    "scalar-64": (64, lambda: scalar(4)),
    "product-32": (32, lambda: product(32)),
    "scalar-32": (32, lambda: scalar(2)),
    "product-16": (16, lambda: product(16)),
    "scalar-16": (16, lambda: scalar(1)),
    "product-8": (8, lambda: product(8)),
}
_, cases = b.load(a.fixture)
cached, seen, chosen = np.load(a.queries), {}, []
for i, q in enumerate(cases):
    key = (q["kind"], q["indexed"])
    if seen.get(key, 0) < (a.positives if q["indexed"] else a.negatives):
        seen[key] = seen.get(key, 0) + 1
        chosen.append((i, q))
results = json.loads(a.output.read_text()) if a.output.exists() else {}
for name, (size, build) in formats.items():
    if name in results or (a.formats and name not in a.formats):
        continue
    began = time.time()
    encode = build()
    y = torch.cat([F.normalize(encode(part), dim=1) for part in x.split(20000)])
    cosine = (y * x).sum(1).mean().item()
    tracks = list(zip(names, y.split(sizes)))
    entry = dict(bytes=size, cosine=round(cosine, 4))
    for seconds in a.seconds:
        steps = int((seconds - 1) * 8) + 1
        part = {str(k): cached[str(i)][:, :steps] for k, (i, _) in enumerate(chosen)}
        part["warps"] = cached["warps"]
        settings = SimpleNamespace(device=dev, neighbors=200, shortlist=50)
        found, info = scale.sven(settings, tracks, [q for _, q in chosen], part)
        judged = [dict(query=q, candidates=h) for (_, q), (h, _) in zip(chosen, found)]
        b.rescore(judged, "margin-length")
        neg = sorted((r["candidates"][0]["score"] for r in judged if not r["query"]["indexed"]), reverse=True)
        pos = [r for r in judged if r["query"]["indexed"]]
        right = [r["candidates"][0]["path"] == r["query"]["id"] for r in pos]
        cut = neg[int(0.01 * len(neg))]
        entry[f"{seconds:g}s"] = dict(
            first=round(100 * sum(right) / len(pos), 1), shortlist=round(100 * info["shortlist_recall"], 1),
            accepted=round(100 * sum(o and r["candidates"][0]["score"] > cut for o, r in zip(right, pos)) / len(pos), 1))
    results[name] = entry
    a.output.write_text(json.dumps(results, indent=1))
    print(name, entry, f"{time.time() - began:.0f} s", flush=True)
    del y, tracks

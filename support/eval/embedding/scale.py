#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Search a fixture's references together with thousands of prepared distractors.

`queries` caches Sven query embeddings for every pitch warp. `phone` renders SD-RR
phone recordings with tempo and speed changes. `run` searches with N distractors.
"""

import argparse
import json
import math
import os
import subprocess
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path

import numpy as np

import bake_off as b

STEP = 0.015
RATIOS = [round(0.94 + 0.01 * i, 2) for i in range(13)]


def warps(limit, step=STEP):
    n = max(0, math.ceil((math.log1p(limit) - step / 2) / step))
    return [math.exp(i * step) for i in range(-n, n + 1)]


def phone(a):
    data = json.loads((a.sdrr / "manifest.json").read_text())
    a.out.mkdir(exist_ok=True)
    kinds = [("tempo", 0.95), ("tempo", 1.05), ("speed", 0.95), ("speed", 1.05)]
    cases = []
    for i, q in enumerate(q for q in data["cases"] if q["kind"] == "take1"):
        kind, f = kinds[i % 4]
        dest = a.out / f"{q['id']}.wav"
        pitch = f if kind == "speed" else 1
        subprocess.run(["rubberband", "-q", "-2", "-T", str(f), "-f", str(pitch),
                        str(a.sdrr / q["file"]), str(dest)], check=True, capture_output=True)
        cases.append(dict(q, file=dest.name, kind=f"{kind}{f}", strength=f, a=f, p=pitch))
    b.save(a.out / "manifest.json", dict(source_root=str(a.sdrr), sources=data["sources"], cases=cases,
                                         fixture=b.digest(data["sources"] + cases)))


def queries(a):
    from nmfp import Nmfp

    model, w = Nmfp(a.weights, a.device), warps(a.warp, a.step)
    _, cases = b.load(a.fixture)
    out = {}
    for i, q in enumerate(cases):
        audio = b.audio8k(q["path"])
        out[str(i)] = np.stack([model.embed(audio, 1000, pitch=p).cpu().numpy() for p in w]).astype(np.float16)
    np.savez(a.out, warps=np.array(w), **out)


def distractors(folder, count):
    rows = [(s["at"], t) for s in map(json.loads, (folder / "shards.jsonl").read_text().splitlines())
            for t in s["tracks"]]
    if len(rows) < count:
        raise SystemExit(f"only {len(rows)} distractors prepared")
    drop = set(json.loads((folder / "drop.json").read_text())) if (folder / "drop.json").exists() else set()
    return rows[:count], drop


def shards(folder, rows, field, size):
    """Yield (track, array slice) without loading more than one shard."""
    at, data, pos = None, None, 0
    for shard, t in rows:
        if shard != at:
            at, data, pos = shard, np.load(folder / f"shard{shard:06}.npz")[field], 0
        yield t, data[pos : pos + t[size]]
        pos += t[size]


# POLARIS: the published hashes, scoring and tie breaks over sorted arrays.


def polaris_index(scratch, folder, rows, drop, dest):
    base = scratch / "polaris-index"
    ids, names = [], []
    for line in (base / "songs.csv").read_text().splitlines():
        n, rest = line.split(",", 1)
        ids.append(int(n)), names.append(rest.rsplit(",", 1)[0])
    remap = np.zeros(max(ids) + 1, np.uint16)
    remap[ids] = np.arange(len(ids))
    starts = np.load(base / "polaris_posting_starts.npy")
    keys = [np.repeat(np.load(base / "polaris_keys.npy"), np.diff(starts.astype(np.int64)))]
    track = [remap[np.load(base / "polaris_song_ids.npy")]]
    offset = [np.load(base / "polaris_offsets.npy").astype(np.uint16)]
    for (t, k), (_, o) in zip(shards(folder, rows, "keys", "hashes"), shards(folder, rows, "times", "hashes")) if rows else ():
        if t["id"] not in drop:
            keys.append(k), offset.append(o), track.append(np.full(len(k), len(names), np.uint16))
            names.append(t["id"])
    keys, track, offset = map(np.concatenate, (keys, track, offset))
    order = np.lexsort((track, keys))
    dest.mkdir(parents=True, exist_ok=True)
    for name, x in (("keys", keys), ("track", track), ("offset", offset)):
        np.save(dest / f"{name}.npy", x[order])
    (dest / "names.json").write_text(json.dumps(names))
    return len(keys)


def polaris_rank(index, items, topn):
    keys, track, offset, names = index
    q = np.array(sorted(items), np.int64).reshape(-1, 2)
    qk = q[:, 0].astype(np.uint64)
    lo, hi = np.searchsorted(keys, qk, "left"), np.searchsorted(keys, qk, "right")
    n = hi - lo
    if not n.sum():
        return []
    row = np.repeat(np.arange(len(q)), n)
    at = np.arange(n.sum()) - np.repeat(np.cumsum(n) - n, n) + np.repeat(lo, n)
    t = track[at].astype(np.int64)
    fresh = np.ones(len(at), bool)
    fresh[1:] = (t[1:] != t[:-1]) | (row[1:] != row[:-1])
    df = np.bincount(row, fresh, len(q))
    idf = 1 + np.log((max(len(names), 1) + 1) / (df + 1))
    cell, inverse = np.unique((t << 24) + (offset[at].astype(np.int64) - q[row, 1] + (1 << 23)), return_inverse=True)
    count, weight = np.bincount(inverse), np.bincount(inverse, idf[row])
    total, score = count.copy(), weight.copy()
    near = np.flatnonzero(cell[1:] == cell[:-1] + 1)
    np.add.at(total, near, count[near + 1]), np.add.at(total, near + 1, count[near])
    np.add.at(score, near, 0.5 * weight[near + 1]), np.add.at(score, near + 1, 0.5 * weight[near])
    owner, shift = cell >> 24, (cell & ((1 << 24) - 1)) - (1 << 23)
    order = np.lexsort((shift, -total, -score, owner))
    best = order[np.unique(owner[order], return_index=True)[1]]
    best = best[np.argsort(-score[best], kind="stable")][: topn * 3]
    ranked = sorted(best, key=lambda i: (-score[i], -total[i], names[owner[i]]))[:topn]
    return [dict(path=names[owner[i]], score=round(float(score[i]), 5), match_count=int(total[i]),
                 reference_offset=float(shift[i]) * 0.032) for i in ranked]


def polaris_query(job):
    from polaris.config import DEFAULT_CONFIG as config
    from polaris.engine import read_audio
    from polaris.fingerprint import prepare_query

    folder, path, speeds = job
    if getattr(polaris_query, "folder", None) != folder:
        polaris_query.index = [np.load(folder / f"{n}.npy", mmap_mode="r") for n in ("keys", "track", "offset")]
        polaris_query.index.append(json.loads((folder / "names.json").read_text()))
        polaris_query.folder = folder
    raw = read_audio(path, sample_rate=40000)
    began, best = time.perf_counter(), {}
    for f in speeds:
        x = raw if f == 1 else np.interp(np.arange(0, len(raw) - 1, 1 / f), np.arange(len(raw)), raw).astype(np.int16)
        prepared = prepare_query(x, 40000, config=config, packed=True)
        hits = polaris_rank(polaris_query.index, prepared.hashes("original"), 10)
        s1 = hits[0]["score"] if hits else 0
        s2 = hits[1]["score"] if len(hits) > 1 else 0
        if not hits or hits[0]["match_count"] < 8 or (s1 - s2) / s1 < 0.4:
            hits = polaris_rank(polaris_query.index, prepared.hashes("two_hop"), 10)
        for h in hits:
            if h["path"] not in best or h["score"] > best[h["path"]]["score"]:
                best[h["path"]] = dict(h, time_factor=f)
    return sorted(best.values(), key=lambda h: -h["score"])[:20], (time.perf_counter() - began) * 1000


# Sven: look up single codes, vote on track and offset, align the shortlist.


def sven(a, tracks, cases, cache):
    import torch

    index = b.Codes(tracks, a.device)
    x, lead = index.x, index.lead
    starts = torch.tensor(index.starts, device=a.device)
    embedded = np.load(cache) if isinstance(cache, Path) else cache
    rows, reached = [], 0
    b.PHASES = 4
    for i, q in enumerate(cases):
        began = time.perf_counter()
        e = torch.tensor(embedded[str(i)].astype(np.float32), device=a.device)
        votes = []
        for v in e:  # One pitch warp at a time.
            sim, at = (v[::4] @ x.T).topk(a.neighbors, dim=1)
            t = lead[at]
            ok = t >= 0
            when = (at - starts[t.clamp_min(0)]) * 0.5 - torch.arange(len(at), device=a.device)[:, None] * 0.5
            for shift in (0, 0.5):  # Overlapping one-second cells absorb tempo drift.
                cell = t * 4096 + (when + shift).floor().long() + 1024
                votes.append((cell[ok], sim[ok]))
        cell = torch.cat([c + k * (1 << 34) for k, (c, _) in enumerate(votes)])
        unique, inverse = cell.unique(return_inverse=True)
        score = torch.zeros(len(unique), device=a.device).index_add_(0, inverse, torch.cat([s for _, s in votes]))
        order = score.argsort(descending=True)[:2000]
        owner = ((unique[order] & ((1 << 34) - 1)) // 4096).tolist()
        short = list(dict.fromkeys(owner))[: a.shortlist]
        reached += any(index.ids[t] == q["id"] for t in short)
        small = b.Codes([(index.ids[t], x[index.starts[t] : index.starts[t] + len(tracks[t][1])]) for t in short], a.device)
        best = {}
        for p, v in zip(embedded["warps"], e):
            for h in b.align(v, small, RATIOS):
                if h["path"] not in best or h["mean"] > best[h["path"]]["mean"]:
                    best[h["path"]] = dict(h, pitch_factor=float(p))
        rows.append((sorted(best.values(), key=lambda h: -h["mean"])[:20], (time.perf_counter() - began) * 1000))
    positives = sum(q["indexed"] for q in cases)
    return rows, dict(codes=sum(len(e) for _, e in tracks), shortlist_recall=round(reached / positives, 4))


def olaf_query(job):
    """Best vote count per recording over the fixture index and the distractor index."""
    binary, homes, path, allowed = job
    best, ms = {}, 0
    for home in homes:
        out = json.loads(subprocess.run([binary, "query", "--format", "json", path], capture_output=True, text=True,
                                        check=True, env=dict(os.environ, HOME=str(home))).stdout)
        ms += out["search_time_seconds"] * 1000
        for m in out["matches"]:
            if allowed and m["path"].startswith("d") and m["path"] not in allowed:
                continue
            if m["path"] not in best or m["match_count"] > best[m["path"]]["match_count"]:
                best[m["path"]] = dict(m, score=m["match_count"])
    return sorted(best.values(), key=lambda h: -h["score"])[:20], ms


def execute(a):
    refs, cases = b.load(a.fixture)
    if a.limit:
        cases = cases[: a.limit]
    rows, drop = distractors(a.large, a.count) if a.count else ([], set())
    began = time.time()
    if a.system == "olaf":
        homes = [a.scratch / "index-olaf/indexes/olaf"] + ([a.large / "olaf-home"] if rows else [])
        allowed = {t["id"] for _, t in rows} - drop
        with ThreadPoolExecutor(a.workers) as pool:
            out = list(pool.map(olaf_query, [(a.binary, homes, q["path"], allowed) for q in cases]))
        info = {}
    elif a.system == "polaris":
        with tempfile.TemporaryDirectory(dir=a.scratch) as temp:
            temp = Path(temp)
            info = dict(postings=polaris_index(a.scratch, a.large, rows, drop, temp))
            with ProcessPoolExecutor(a.workers) as pool:
                out = list(pool.map(polaris_query, [(temp, q["path"], a.speeds) for q in cases], chunksize=4))
    else:
        import torch

        tracks = torch.load(a.scratch / "nmfp-refs.pt", map_location=a.device)
        tracks += [(t["id"], torch.tensor(e.astype(np.float32), device=a.device))
                   for t, e in (shards(a.large, rows, "codes", "codes") if rows else ()) if t["id"] not in drop]
        out, info = sven(a, tracks, cases, a.queries)
    info.update(distractors=len([1 for _, t in rows if t["id"] not in drop]), seconds=round(time.time() - began, 1),
                median_ms=round(sorted(ms for _, ms in out)[len(out) // 2], 1))
    keep = ("id", "indexed", "kind", "strength", "start", "duration", "a", "p", "file")
    b.save(a.output, dict(info=info, rows=[dict(query={k: q[k] for k in keep}, candidates=h, ms=round(ms, 1))
                                          for q, (h, ms) in zip(cases, out)]))
    print(a.output.name, info, flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="command", required=True)
    s = sub.add_parser("phone")
    s.add_argument("sdrr", type=Path)
    s.add_argument("out", type=Path)
    s = sub.add_parser("queries")
    s.add_argument("fixture", type=Path)
    s.add_argument("out", type=Path)
    s.add_argument("--weights", required=True)
    s.add_argument("--warp", type=float, default=0.05)
    s.add_argument("--step", type=float, default=STEP)
    s.add_argument("--device", default="mps")
    s = sub.add_parser("run")
    s.add_argument("system", choices=("olaf", "polaris", "sven"))
    s.add_argument("fixture", type=Path)
    s.add_argument("--scratch", type=Path, required=True)
    s.add_argument("--large", type=Path)
    s.add_argument("--count", type=int, default=0)
    s.add_argument("--output", type=Path, required=True)
    s.add_argument("--queries", type=Path)
    s.add_argument("--binary")
    s.add_argument("--speeds", type=float, nargs="+", default=[1.0])
    s.add_argument("--neighbors", type=int, default=200)
    s.add_argument("--shortlist", type=int, default=50)
    s.add_argument("--workers", type=int, default=4)
    s.add_argument("--limit", type=int)
    s.add_argument("--device", default="mps")
    a = p.parse_args()
    dict(phone=phone, queries=queries, run=execute)[a.command](a)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Score Olaf presets, NMFP embeddings and POLARIS on the same cached queries.

Each system writes RESULTS/NAME.json with ranked candidates per query. The report
applies one open-set scorer (robustness/metrics.py) to all of them. A fixture is a
directory with a manifest.json as written by fft_baseline.py. `wide` renders an extra
query set with larger speed, tempo and pitch changes from an existing fixture.
"""

import argparse
import json
import math
import os
import random
import shutil
import sys
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent), str(HERE)]

from robustness import metrics  # noqa: E402
from robustness.corpus import digest, run, save  # noqa: E402

RATIOS = [round(0.84 + 0.02 * i, 2) for i in range(17)]
WARP_STEP = 0.015  # The network tolerates about 0.75% frequency error.
PHASES = 8  # Query embeddings per 0.5 s reference hop.


def load(fixture):
    data = json.loads((fixture / "manifest.json").read_text())
    root = Path(data.get("source_root", fixture))
    refs = [dict(r, path=str(root / r["file"])) for r in data["sources"]]
    cases = [dict(q, path=str(fixture / q["file"])) for q in data["cases"]]
    return refs, cases


def wide(args):
    """Render speed, tempo and pitch changes at the requested factors."""
    import fft_baseline as fb

    data = json.loads((args.fixture / "manifest.json").read_text())
    args.out.mkdir(parents=True, exist_ok=True)
    recipes = []
    for i, (kind, factor) in enumerate(
        (k, f) for k in ("speed", "tempo", "pitch") for f in args.factors
    ):
        for indexed, count in ((True, args.positives), (False, args.negatives)):
            pool = [s for s in data["sources"] if s["indexed"] == indexed]
            for j in range(count):
                source = pool[(i * count + j) % len(pool)]
                key = digest(["wide", source["sha256"], kind, factor, j])
                rng = random.Random(key)
                duration = rng.choice((6, 8, 10, 12, 16))
                duration = min(duration, source["samples"] // fb.RATE - 2)
                start = rng.randint(fb.RATE, source["samples"] - (duration + 1) * fb.RATE)
                recipes.append(dict(
                    id=source["id"], indexed=indexed, kind=f"{kind}{abs(factor - 1):.0%}",
                    strength=factor, start=start, duration=duration, seed=key,
                    a=factor if kind != "pitch" else 1, p=factor if kind != "tempo" else 1,
                    render=kind, source=source["file"]))
    tools = {name: shutil.which(name) for name in ("ffmpeg", "rubberband")}

    def make(pair):
        i, q = pair
        done = fb.render(dict(q, kind=q["render"]), args.fixture / q["source"],
                         args.out / f"w{i:05}.wav", tools)
        return dict(done, kind=q["kind"])

    with ThreadPoolExecutor(8) as pool:
        cases = list(pool.map(make, enumerate(recipes)))
    save(args.out / "manifest.json", dict(
        source_root=str(args.fixture), sources=data["sources"], cases=cases,
        fixture=digest(data["sources"] + cases)))


def sdrr(args):
    """Fixture from the SD-RR phone re-recordings, with every fifth reference withheld."""
    import csv

    refs = list(csv.DictReader(open(args.folder / "reference_manifest.csv")))
    held = {r["reference_id"] for r in refs[::5]}
    sources = [dict(id=r["reference_id"], file=f"references/{r['reference_file_name']}",
                    indexed=r["reference_id"] not in held) for r in refs]
    cases = [dict(id=q["reference_id"], file=q["query_path"], indexed=q["reference_id"] not in held,
                  kind=f"take{q['query_number']}", strength=1, a=1, p=1, duration=10,
                  start=float(q["reference_begin_seconds"]) * 16000)
             for q in csv.DictReader(open(args.folder / "manifest.csv"))]
    save(args.folder / "manifest.json", dict(sources=sources, cases=cases, fixture=digest(sources + cases)))
    print(len(sources), "references", len(held), "withheld", len(cases), "queries")


def olaf(args, refs, cases):
    from robustness.runner import index

    work = args.scratch / f"index-{args.preset}"
    settings = SimpleNamespace(work_dir=work, binary=args.binary, threads=args.workers,
                               diagnostic_candidates=True, robust_peak_power=None,
                               robust_lookup=None)
    env, stats = index(settings, {"records": refs}, args.preset)

    def query(q):
        t = time.perf_counter()
        out = json.loads(run(args.binary, "query", "--format", "json", q["path"], env=env).stdout)
        return out["matches"][:10], (time.perf_counter() - t) * 1000

    with ThreadPoolExecutor(args.workers) as pool:
        rows = list(pool.map(query, cases))
    size = sum(f.stat().st_size for f in work.rglob("data.mdb"))
    return rows, dict(index_bytes=size, audio_seconds=stats["audio_seconds"])


def polaris_query(job):
    from polaris.engine import Polaris

    index, path, mode = job
    if not hasattr(polaris_query, "engine"):
        polaris_query.engine = Polaris(index)
    out = polaris_query.engine.recognize_file(path, mode=mode, topn=10)
    hits = [dict(path=r["song_name"], score=r["ranking_score"], match_count=r["hashes_matched_in_input"],
                 reference_offset=r["offset_seconds"]) for r in out["results"]]
    return hits, out["total_time"] * 1000


def polaris(args, refs, cases):
    from polaris.engine import build_reference_index
    from polaris.index import PackedIndex, build_packed_index, has_packed_index

    index = args.scratch / "polaris-index"
    if not has_packed_index(index):
        # The upstream indexer names tracks after the resolved file, so use hard links.
        named = []
        for r in refs:
            if r["indexed"]:
                dest = args.scratch / "polaris-refs" / f"{r['id']}{Path(r['path']).suffix}"
                dest.parent.mkdir(exist_ok=True)
                if not dest.exists():
                    os.link(r["path"], dest)
                named.append(dest)
        build_reference_index(named, index, workers=args.workers)
        build_packed_index(index)
    postings = len(PackedIndex(index).offsets)
    with ProcessPoolExecutor(args.workers) as pool:
        rows = list(pool.map(polaris_query, [(index, q["path"], args.mode) for q in cases], chunksize=4))
    return rows, dict(postings=postings)


def audio8k(path):
    import soundfile
    from scipy.signal import resample_poly

    x, rate = soundfile.read(path, dtype="float32", always_2d=True)
    return resample_poly(x.mean(1), 8000, rate).astype("float32") if rate != 8000 else x.mean(1)


class Codes:
    """Reference embeddings laid out in track order with zero gaps between tracks."""

    GAP = 40

    def __init__(self, tracks, device):
        import torch

        self.ids, self.starts, parts, owner = [], [], [], []
        gap = torch.zeros(self.GAP, 128, device=device)
        at = self.GAP
        parts.append(gap)
        owner.append(torch.full((self.GAP,), -1))
        for i, (name, e) in enumerate(tracks):
            self.ids.append(name)
            self.starts.append(at)
            parts += [e, gap]
            owner += [torch.full((len(e),), i), torch.full((self.GAP,), -1)]
            at += len(e) + self.GAP
        self.x = torch.cat(parts)
        self.lead = torch.cat(owner).to(device)


def align(q, refs, ratios=RATIOS, top=10):
    """Exhaustive search over offsets, eight sub-hop phases and tempo ratios.

    q holds query embeddings every 62.5 ms. The k-th reference code after an offset
    lies at query time (phase + 0.5 k) / ratio, so each hypothesis compares every
    covered reference code with its nearest query embedding.
    """
    import torch

    sim = q @ refs.x.T  # query fine steps by reference codes
    width = sim.shape[1]
    span = (len(q) - 1) / (2 * PHASES)  # seconds between first and last query embedding
    shapes = [(phase / (2 * PHASES), ratio) for ratio in ratios for phase in range(PHASES)]
    counts = [int((span * r - first) / 0.5 + 1e-6) + 1 for first, r in shapes]
    shapes = [s for s, c in zip(shapes, counts) if c > 0]
    counts = torch.tensor([c for c in counts if c > 0], device=q.device)
    first, ratio = torch.tensor(shapes, device=q.device).T
    total = torch.zeros((len(shapes), width), device=q.device)
    for k in range(int(counts.max())):
        rows = ((first + 0.5 * k) / ratio * 2 * PHASES).round().long().clamp_max(len(q) - 1)
        total[:, : width - k] += sim[rows, k:] * (counts > k)[:, None]
    score, shape = (total / counts[:, None]).max(0)
    usable = refs.lead >= 0
    score = torch.where(usable, score, -9.0)
    best = torch.full((len(refs.ids),), -9.0, device=q.device)
    best.scatter_reduce_(0, refs.lead.clamp_min(0), score, "amax")
    peak = (usable & (score == best[refs.lead.clamp_min(0)])).nonzero()[:, 0]
    where = torch.zeros(len(refs.ids), dtype=torch.long, device=q.device)
    where[refs.lead[peak]] = peak
    info = torch.stack([where.float(), first[shape[where]], ratio[shape[where]]], 1)
    order = best.argsort(descending=True)[: max(top, 64)]
    values, info = best[order].cpu().tolist(), info[order].cpu().tolist()
    out = []
    for t, v, (j, first, ratio) in zip(order.cpu().tolist(), values, info):
        offset = 0.5 * (j - refs.starts[t]) - first
        out.append(dict(path=refs.ids[t], mean=v, count=len(q), match_count=1,
                        reference_offset=offset, time_factor=ratio))
    return out


def embedding(args, refs, cases):
    import torch
    from nmfp import Nmfp

    model = Nmfp(args.weights, args.device)
    store = args.scratch / "nmfp-refs.pt"
    if store.exists():
        tracks = torch.load(store, map_location=args.device)
    else:
        tracks = [(r["id"], model.embed(audio8k(r["path"]), 4000)) for r in refs if r["indexed"]]
        torch.save(tracks, store)
    codes = Codes(tracks, args.device)
    rows = []
    for q in cases:
        t = time.perf_counter()
        audio = audio8k(q["path"])
        best = {}

        def merge(pitch, step):
            # The first pass over all warps computes every other embedding.
            e = model.embed(audio, 500 * step, pitch=pitch).repeat_interleave(step, 0)
            for hit in align(e, codes):
                if hit["path"] not in best or hit["mean"] > best[hit["path"]]["mean"]:
                    best[hit["path"]] = dict(hit, pitch_factor=pitch)

        if len(args.pitches) > 1:
            for pitch in args.pitches:
                merge(pitch, 2)
        merge(max(best.values(), key=lambda h: h["mean"])["pitch_factor"] if best else args.pitches[0], 1)
        hits = sorted(best.values(), key=lambda h: -h["mean"])[:64]
        rows.append((hits, (time.perf_counter() - t) * 1000))
    n = sum(len(e) for _, e in tracks)
    return rows, dict(codes=n)


def rescore(rows, rule):
    """Turn mean similarities into a ranking score. Rank order within a query is unchanged."""
    for r in rows:
        c = r["candidates"]
        if not c or "mean" not in c[0]:
            continue
        others = sorted((x["mean"] for x in c[1:21]), reverse=True)
        base = sum(others) / len(others) if others else 0
        for x in c:
            seconds = 1 + (x["count"] - 1) / (2 * PHASES)
            x["score"] = {
                "mean": x["mean"],
                "length": x["mean"] * seconds**0.5,
                "margin": x["mean"] - base,
                "margin-length": (x["mean"] - base) * seconds**0.5,
            }[rule]


def report(args):
    lines = []
    for path in args.results:
        data = json.loads(path.read_text())
        rules = args.rules if "mean" in str(data["rows"][0]["candidates"][:1]) else ["native"]
        for rule in rules:
            rows = data["rows"]
            if rule != "native":
                rescore(rows, rule)
            judged = []
            for r in rows:
                q = r["query"]
                d = metrics.classify(q, r["candidates"], -1e9)
                best = next(iter(d["candidates"]), {})
                judged.append(dict(d, indexed=q["indexed"], kind=q["kind"], id=q["id"],
                                   identified=bool(best.get("correct"))))
            _, stats = metrics.roc(judged)
            neg = sorted((r["score"] for r in judged if not r["indexed"] and r["score"] is not None), reverse=True)
            total = sum(not r["indexed"] for r in judged)
            allowed = int(args.fpir * total)
            cut = neg[allowed] if len(neg) > allowed else -1e9
            name = path.stem + ("" if rule == "native" else ":" + rule)
            row = dict(system=name, auc=round(stats["auc"], 4), false_accepts=f"{allowed}/{total}", threshold=round(cut, 4))
            for label in ("identified", "localized"):
                pos = [r for r in judged if r["indexed"]]
                good = lambda r: r[label] and r["score"] is not None and r["score"] > cut
                row[label] = round(100 * sum(map(good, pos)) / len(pos), 1)
                if label == "identified":
                    row["kinds"] = {k: round(100 * sum(good(r) for r in pos if r["kind"] == k)
                                             / sum(r["kind"] == k for r in pos), 1)
                                    for k in dict.fromkeys(r["kind"] for r in pos)}
            lines.append(row)
            if args.json is None:
                print(f"{name:28} AUC {row['auc']:.4f}  at {row['false_accepts']} false accepts:"
                      f" identified {row['identified']:5}%  within 64 ms {row['localized']:5}%")
                print("   ", "  ".join(f"{k} {v}" for k, v in sorted(row["kinds"].items())))
    if args.json:
        save(args.json, lines)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="command", required=True)
    w = sub.add_parser("wide")
    w.add_argument("fixture", type=Path)
    w.add_argument("out", type=Path)
    w.add_argument("--factors", type=float, nargs="+", default=[0.84, 0.9, 1.1, 1.16])
    w.add_argument("--positives", type=int, default=40)
    w.add_argument("--negatives", type=int, default=10)
    d = sub.add_parser("sdrr")
    d.add_argument("folder", type=Path)
    r = sub.add_parser("run")
    r.add_argument("system", choices=("olaf", "polaris", "embedding"))
    r.add_argument("fixture", type=Path)
    r.add_argument("--scratch", type=Path, required=True, help="indexes, reused between query sets")
    r.add_argument("--output", type=Path, required=True)
    r.add_argument("--binary", type=Path)
    r.add_argument("--preset", default="olaf")
    r.add_argument("--mode", default="a", help="POLARIS mode: o, a or f")
    r.add_argument("--weights")
    r.add_argument("--device", default="mps")
    r.add_argument("--warp", type=float, default=0, help="search pitch up to this fraction")
    r.add_argument("--kinds", nargs="+", help="restrict to these conditions")
    r.add_argument("--workers", type=int, default=4)
    s = sub.add_parser("report")
    s.add_argument("results", type=Path, nargs="+")
    s.add_argument("--fpir", type=float, default=0.01)
    s.add_argument("--rules", nargs="+", default=["mean", "length", "margin", "margin-length"])
    s.add_argument("--json", type=Path)
    args = p.parse_args()
    if args.command == "wide":
        return wide(args)
    if args.command == "sdrr":
        return sdrr(args)
    if args.command == "report":
        return report(args)
    refs, cases = load(args.fixture)
    steps = math.ceil(math.log1p(args.warp) / WARP_STEP - 0.01) if args.warp else 0
    args.pitches = [math.exp(i * WARP_STEP) for i in range(-steps, steps + 1)]
    if args.kinds:
        cases = [q for q in cases if q["kind"] in args.kinds]
    args.scratch.mkdir(parents=True, exist_ok=True)
    started = time.time()
    rows, info = dict(olaf=olaf, polaris=polaris, embedding=embedding)[args.system](args, refs, cases)
    info.update(seconds=round(time.time() - started, 1),
                median_ms=round(sorted(ms for _, ms in rows)[len(rows) // 2], 1))
    keep = ("id", "indexed", "kind", "strength", "start", "duration", "a", "p", "file")
    save(args.output, dict(info=info, rows=[
        dict(query={k: q[k] for k in keep}, candidates=hits, ms=round(ms, 1))
        for q, (hits, ms) in zip(cases, rows)]))
    print(args.output.name, info)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build a seeded music fixture once and measure Olaf against a fresh index."""

import argparse
import json
import os
import random
import shutil
import sys
import tempfile
import wave
from collections import Counter, deque
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from types import SimpleNamespace

from robustness.corpus import EXTENSIONS, RATE, checksum, digest, run, save
from robustness.metrics import WINDOW_SECONDS, classify
from robustness.runner import index
from robustness.transforms import frames, generate

VERSION = 1
MAX_SECONDS = 120
FORMATS = EXTENSIONS | {".aac", ".aiff", ".aif", ".opus", ".mka", ".alac"}
FACTORS = (0.97, 0.99, 0.995, 1.005, 1.01, 1.03)
CONDITIONS = {
    "clean": (1,),
    "short": (1,),
    "mp3": (32, 64, 96),
    "noise": (0, 5, 10, 20),
    "acoustic": (5, 10, 20),
    "lowpass": (1500, 3000, 4500),
    "highpass": (200, 500, 1000),
    "speed": FACTORS,
    "tempo": FACTORS,
    "pitch": FACTORS,
}


def candidates(folder, seed, depth=0):
    """Interleave folders without walking an entire NAS before the first track."""
    with os.scandir(folder) as listing:
        entries = sorted(
            (e for e in listing if not e.name.startswith(".") and not e.is_symlink()),
            key=lambda e: e.name,
        )
    random.Random(seed).shuffle(entries)
    sources = deque()
    files = []
    for entry in entries:
        path = Path(entry.path)
        if entry.is_dir(follow_symlinks=False):
            sources.append(candidates(path, digest([seed, path.name]), depth + 1))
        elif path.suffix.lower() in FORMATS and entry.is_file(follow_symlinks=False):
            files.append(path)
    sources.appendleft(iter(files))
    while sources:
        stream = sources.popleft()
        if depth >= 2:
            yield from stream
        else:
            path = next(stream, None)
            if path is not None:
                yield path
                sources.append(stream)


def select(folder, cache, seed, references, ffmpeg):
    total = references + (references + 3) // 4
    records = []
    seen = set()
    for path in candidates(folder, seed):
        dest = cache / f"s{len(records):05}.wav"
        try:
            run(
                ffmpeg,
                "-nostdin",
                "-v",
                "error",
                "-xerror",
                "-y",
                "-i",
                path,
                "-map",
                "0:a:0",
                "-map_metadata",
                "-1",
                "-t",
                str(MAX_SECONDS),
                "-ar",
                str(RATE),
                "-ac",
                "1",
                "-c:a",
                "pcm_s16le",
                dest,
            )
            length = frames(dest)
        except (RuntimeError, ValueError, EOFError, wave.Error):
            continue
        if length < 8 * RATE:
            continue
        sha = checksum(dest)
        if sha in seen:
            continue
        with wave.open(str(dest), "rb") as wav:
            if not any(wav.readframes(length)):
                continue
        seen.add(sha)
        records.append(dict(file=dest.name, samples=length, sha256=sha))
        if len(records) == total:
            break
    if len(records) != total:
        raise ValueError(
            f"need {total} distinct decodable tracks of at least 8s, found {len(records)}"
        )
    random.Random(digest([seed, "split"])).shuffle(records)
    for i, record in enumerate(records):
        record.update(id=f"work{i:05}", indexed=i < references)
    return records


def plan(records, count, seed):
    """Cycle through each partition independently, varying conditions per work."""
    kinds = list(CONDITIONS)
    random.Random(digest([seed, "conditions"])).shuffle(kinds)
    positives = round(count * 0.8)
    for indexed, size in ((True, positives), (False, count - positives)):
        pool = [r for r in records if r["indexed"] == indexed]
        for i in range(size):
            # Lay out assignments by work, then emit them in rounds. Each
            # partition gets equal condition counts when divisible by ten.
            turn, work = divmod(i, len(pool))
            rounds, extra = divmod(size, len(pool))
            slot = work * rounds + min(work, extra) + turn
            kind = kinds[slot % len(kinds)]
            source = pool[work]
            key = digest([seed, source["sha256"], turn])
            rng = random.Random(key)
            strength = rng.choice(CONDITIONS[kind])
            duration = rng.choice((3, 4, 5) if kind == "short" else (6, 8, 10, 12, 16))
            duration = min(duration, source["samples"] // RATE - 2)
            start = rng.randint(RATE, source["samples"] - (duration + 1) * RATE)
            yield dict(
                id=source["id"],
                indexed=indexed,
                kind=kind,
                strength=strength,
                start=start,
                duration=duration,
                seed=key,
                a=strength if kind in ("speed", "tempo") else 1,
                p=strength if kind in ("speed", "pitch") else 1,
            )


def render(q, source, dest, tools):
    recipe = dict(q, path=str(source), guard=RATE)
    ff = tools["ffmpeg"]
    if q["kind"] in ("tempo", "pitch"):
        # Use the standalone program so FFmpeg builds without librubberband work.
        with tempfile.TemporaryDirectory(dir=dest.parent) as temp:
            cut = Path(temp) / "cut.wav"
            generate(dict(recipe, kind="original", a=1, p=1), cut, ff, ff, q["seed"])
            run(tools["rubberband"], "-q", "-2", "-T", str(q["a"]), "-f", str(q["p"]), cut, dest)
    else:
        generate(recipe, dest, ff, ff, q["seed"])
    length = frames(dest)
    if abs(length - RATE * q["duration"] / q["a"]) > RATE * 0.1:
        raise ValueError(f"wrong query duration for {dest.name}")
    return dict(q, file=dest.name, samples=length, sha256=checksum(dest))


def fixture(args):
    spec = dict(version=VERSION, seed=args.seed, references=args.references, queries=args.queries)
    key = digest([spec, str(args.folder)])[:20]
    cache = args.cache_dir / f"fft-v{VERSION}-{args.seed}-{key}"
    if args.output.is_relative_to(cache):
        raise ValueError("keep the report outside the private audio fixture")
    manifest = cache / "manifest.json"
    if manifest.exists():
        data = json.loads(manifest.read_text())
        if data["spec"] != spec or digest(data["sources"] + data["cases"]) != data["fixture"]:
            raise ValueError("cache manifest mismatch")
        for item in data["sources"] + data["cases"]:
            path = cache / item["file"]
            if path.parent != cache or path.is_symlink():
                raise ValueError("invalid cached path")
            if checksum(path) != item["sha256"] or frames(path) != item["samples"]:
                raise ValueError(f"invalid cached audio {path.name}")
        print("Verified cached audio", cache, file=sys.stderr)
        return cache, data
    if args.evaluate_only:
        raise ValueError(f"no cached fixture for these settings and seed: {cache}")
    tools = {name: shutil.which(name) for name in ("ffmpeg", "rubberband")}
    if not all(tools.values()):
        raise ValueError("install ffmpeg and the rubberband CLI")
    rb = run(tools["rubberband"], "--version")
    versions = dict(
        ffmpeg=run(tools["ffmpeg"], "-version").stdout.splitlines()[0],
        rubberband=(rb.stdout + rb.stderr).strip(),
    )
    args.cache_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.cache_dir) as tmp:
        stage = Path(tmp) / "fixture"
        stage.mkdir()
        print("Decoding sources", file=sys.stderr)
        records = select(args.folder, stage, args.seed, args.references, tools["ffmpeg"])
        paths = {r["id"]: stage / r["file"] for r in records}

        def make(pair):
            i, q = pair
            return render(q, paths[q["id"]], stage / f"q{i:06}.wav", tools)

        print(f"Rendering {args.queries} queries", file=sys.stderr)
        with ThreadPoolExecutor(args.workers) as pool:
            cases = list(pool.map(make, enumerate(plan(records, args.queries, args.seed))))
        data = dict(
            spec=spec, tools=versions, sources=records, cases=cases, fixture=digest(records + cases)
        )
        save(stage / "manifest.json", data)
        stage.rename(cache)
    return cache, data


def score(q, result):
    if result["query_duration_seconds"] <= 0:
        raise ValueError(f"empty query {q['file']}")
    decision = classify(q, result["matches"], threshold=0)
    best = next(iter(decision["candidates"]), {})
    reason = decision["outcome"]
    # One outcome per query. A wrong answer on an indexed query misses the
    # expected work. Count false alarms only on withheld sources.
    outcome = "fn" if reason in ("wrong", "mislocalized") else reason
    return dict(
        case=q["file"][:-4],
        work=q["id"],
        indexed=q["indexed"],
        kind=q["kind"],
        strength=q["strength"],
        start_sample=q["start"],
        seconds=q["duration"],
        outcome=outcome,
        reason=reason,
        hit=best.get("path"),
        votes=best.get("match_count", 0),
        offset_error_ms=round(best["offset_error"] * 1000, 2) if best.get("correct") else None,
        fingerprints=result["query_fingerprints"],
    )


def summary(rows):
    counts = Counter(r["outcome"] for r in rows)
    reasons = Counter(r["reason"] for r in rows)
    tp, tn, fp, fn = (counts[k] for k in ("tp", "tn", "fp", "fn"))
    if tp + tn + fp + fn != len(rows):
        raise ValueError("unclassified query")
    return dict(
        queries=len(rows),
        tp=tp,
        tn=tn,
        fp=fp,
        fn=fn,
        no_hit=reasons["fn"],
        wrong_work=reasons["wrong"],
        wrong_offset=reasons["mislocalized"],
        recall=round(tp / (tp + fn), 6) if tp + fn else None,
        recording_recall=round((tp + reasons["mislocalized"]) / (tp + fn), 6) if tp + fn else None,
        false_positive_rate=round(fp / (fp + tn), 6) if fp + tn else None,
        query_fingerprints=sum(r["fingerprints"] for r in rows),
    )


def evaluate(args, cache, data):
    records = [dict(r, path=str(cache / r["file"])) for r in data["sources"]]
    with tempfile.TemporaryDirectory(prefix="olaf-index-") as home:
        settings = SimpleNamespace(
            work_dir=Path(home),
            binary=args.binary,
            threads=args.workers,
            diagnostic_candidates=False,
            robust_peak_power=None,
            robust_lookup=None,
        )
        env, stats = index(settings, {"records": records}, args.preset)
        if stats["indexed"] != args.references or stats["fingerprints"] == 0:
            raise ValueError("incomplete or empty index")

        indexed = {r["id"] for r in records if r["indexed"]}

        def query(q):
            proc = run(args.binary, "query", "--format", "json", cache / q["file"], env=env)
            result = json.loads(proc.stdout)
            if any(hit["path"] not in indexed for hit in result["matches"]):
                raise ValueError("match outside the benchmark index")
            return score(q, result)

        with ThreadPoolExecutor(args.workers) as pool:
            rows = list(pool.map(query, data["cases"]))
    if len(rows) != args.queries:
        raise ValueError("incomplete evaluation")
    return dict(
        **data["spec"],
        fixture=data["fixture"],
        tools=data["tools"],
        preset=args.preset,
        binary_sha256=checksum(args.binary),
        held_out=len(records) - args.references,
        tolerance_ms=round(WINDOW_SECONDS * 1000),
        indexed_seconds=round(stats["audio_seconds"], 3),
        indexed_fingerprints=stats["fingerprints"],
        summary=summary(rows),
        conditions={k: summary([r for r in rows if r["kind"] == k]) for k in CONDITIONS},
        results=rows,
    )


def compare(before, after):
    if before["fixture"] != after["fixture"] or before["tolerance_ms"] != after["tolerance_ms"]:
        raise ValueError("different audio fixtures or timing rules, refusing comparison")
    old = {r["case"]: r["outcome"] for r in before["results"]}
    changes = Counter()
    for r in after["results"]:
        previous = old.pop(r["case"], None)
        if previous is None:
            raise ValueError("unmatched query case")
        if previous != r["outcome"]:
            changes[previous + " -> " + r["outcome"]] += 1
    if old:
        raise ValueError("incomplete comparison")
    return dict(changes)


def write_report(path, report):
    # Keep one case per line for readable diffs across algorithm revisions.
    metadata = {k: v for k, v in report.items() if k != "results"}
    header = json.dumps(metadata, allow_nan=False, sort_keys=True, indent=2)
    cases = [json.dumps(row, allow_nan=False) for row in report["results"]]
    with tempfile.NamedTemporaryFile("w", dir=path.parent, delete=False) as out:
        out.write(header[:-2] + ',\n  "results": [\n    ')
        out.write(",\n    ".join(cases) + "\n  ]\n}\n")
    Path(out.name).replace(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="read-only music directory")
    parser.add_argument("--binary", type=Path, default=Path("zig-out/bin/olaf"))
    parser.add_argument("--preset", choices=("olaf", "olaf-lite"), default="olaf")
    parser.add_argument("--references", type=int, default=100)
    parser.add_argument("--queries", type=int, default=1000)
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--cache-dir", type=Path, default=Path.home() / ".cache/olaf-eval")
    parser.add_argument(
        "--evaluate-only", action="store_true", help="require the exact cached fixture"
    )
    parser.add_argument("--output", type=Path, default=Path("fft-results.json"))
    parser.add_argument(
        "--compare", type=Path, help="show outcome changes against a previous JSON report"
    )
    args = parser.parse_args()
    args.folder = args.folder.resolve()
    args.cache_dir = args.cache_dir.resolve()
    args.output = args.output.resolve()
    args.binary = args.binary.resolve(strict=True)
    if args.references < 1 or args.workers < 1 or args.queries < 5:
        parser.error("use positive references and workers and at least five queries")
    if args.cache_dir.is_relative_to(args.folder) or args.output.is_relative_to(args.folder):
        parser.error("keep the cache and report outside the source directory")
    if args.compare and args.output == args.compare.resolve():
        parser.error("use a separate output file for comparison")
    previous = json.loads(args.compare.read_text()) if args.compare else None
    cache, data = fixture(args)
    if previous is not None and previous["fixture"] != data["fixture"]:
        parser.error("different audio fixtures, refusing comparison")
    print("Indexing and querying", file=sys.stderr)
    report = evaluate(args, cache, data)
    if previous is not None:
        print("Outcome changes", compare(previous, report))
    args.output.parent.mkdir(exist_ok=True, parents=True)
    write_report(args.output, report)
    print(json.dumps(report["summary"], sort_keys=True))


if __name__ == "__main__":
    main()

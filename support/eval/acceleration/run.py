# SPDX-License-Identifier: AGPL-3.0-or-later
"""Time synchronized extraction and compare ordered peaks and fingerprints."""

import argparse
import platform
import sys
import importlib.metadata
import json
import subprocess
import struct
import wave
import hashlib
from contextlib import ExitStack
from pathlib import Path
import numpy as np


def samples(path):
    with wave.open(str(path)) as f:
        if (f.getframerate(), f.getsampwidth(), f.getnchannels()) != (16000, 2, 1):
            raise ValueError(path)
        return np.frombuffer(f.readframes(f.getnframes()), "<i2").astype("f") / 32768


def inputs(cache, captures):
    rng = np.random.default_rng(42)
    for n in (0, 1, 127, 128, 129, 255, 256, 1024, 1025, 24576):
        yield "boundary", True, rng.normal(size=n).astype("f")
    for x in [
        np.zeros(32000),
        np.ones(32000),
        np.tile([1, -1], 16000),
        np.tile([1] + [0] * 127, 250),
        np.sin(np.arange(32000) * np.pi / 8),
    ]:
        yield "boundary", False, x.astype("f")
    manifest = json.loads((cache / "manifest.json").read_text())
    for name in ("sources", "cases"):
        for item in manifest[name]:
            if name == "sources" and not item["indexed"]:
                continue
            f = cache / item["file"]
            if hashlib.sha256(f.read_bytes()).hexdigest() != item["sha256"]:
                raise ValueError(f)
            yield name, name == "cases", samples(f)
    for session in captures:
        for item in json.loads(session.read_text()):
            f = session.parent / item["query"]
            if hashlib.sha256(f.read_bytes()).hexdigest() != item["sha256"]:
                raise ValueError(f)
            yield "ota", True, samples(f)


def run(proc, x, batch, query, pair, reps):
    proc.stdin.write(struct.pack("5I", len(x), query, pair, batch, reps))
    proc.stdin.write(x.tobytes())
    proc.stdin.flush()
    metrics = []
    for i in range(reps):
        line = proc.stdout.readline()
        if not line:
            raise RuntimeError(f"{proc.args} exited {proc.poll()}")
        setup, spectral, total, rss, count, peaks, epdrop, fpdrop = line.split()
        metrics.append(
            [
                float(setup),
                float(spectral),
                float(total),
                int(rss),
                int(epdrop),
                int(fpdrop),
            ]
        )
    raw = proc.stdout.read(int(count) * 16)
    if len(raw) != int(count) * 16:
        raise RuntimeError("short event stream")
    data = np.frombuffer(raw, dtype=[("value", "u8"), ("time", "i4"), ("type", "i4")])
    return np.array(metrics), [data[data["type"] == i].tobytes() for i in (0, 1)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("cache", type=Path)
    parser.add_argument("--captures", type=Path, nargs="*", default=[])
    parser.add_argument("--pairs", action="store_true")
    parser.add_argument(
        "--backends",
        nargs="+",
        default=["stock", "early", "wide", "direct"]
        + (["vdsp", "mlx"] if sys.platform == "darwin" else []),
    )
    args = parser.parse_args()
    if "stock" not in args.backends:
        parser.error("--backends must include stock")
    metadata = dict(
        platform=platform.platform(),
        cache_sha256=hashlib.sha256(
            (args.cache / "manifest.json").read_bytes()
        ).hexdigest(),
        mlx=importlib.metadata.version("mlx") if "mlx" in args.backends else None,
        binaries={
            k: hashlib.sha256((args.work / k).read_bytes()).hexdigest()
            for k in args.backends
        },
    )
    with ExitStack() as stack:
        procs = {
            name: stack.enter_context(
                subprocess.Popen(
                    [str((args.work / name).resolve())],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                )
            )
            for name in args.backends
        }
        sweep = []
        x = samples(next(args.cache.glob("s00000.wav")))
        selected = {}
        for name, proc in procs.items():
            sizes = {
                "stock": [1],
                "wide": [128, 512],
                "early": [1, 128, 512],
                "direct": [1, 128, 512],
                "vdsp": [1, 8, 32, 128, 512],
                "mlx": [128, 512, 1024, 2048, 4096],
            }[name]
            for batch in sizes:
                m, _ = run(proc, x, batch, False, args.pairs, 6)
                times = m[1:, 2]
                row = dict(
                    name=name,
                    batch=batch,
                    seconds=len(x) / 16000,
                    first=m[0, 2],
                    median=np.median(times),
                    p95=np.percentile(times, 95),
                    spectral=np.median(m[1:, 1]),
                    setup=np.median(m[1:, 0]),
                    rss=int(m[:, 3].max()),
                )
                sweep.append(row)
                print(name, batch, round(row["seconds"] / row["median"]), flush=True)
            selected[name] = min(
                (r for r in sweep if r["name"] == name), key=lambda r: r["median"]
            )["batch"]
        totals = {}
        for i, (group, query, x) in enumerate(inputs(args.cache, args.captures)):
            results = {
                k: run(p, x, selected[k], query, args.pairs, 1)
                for k, p in procs.items()
            }
            peaks, prints = results["stock"][1]
            for k, (m, (ep, fp)) in results.items():
                d = totals.setdefault(group, {}).setdefault(
                    k,
                    dict(
                        records=0,
                        seconds=0,
                        peak_diffs=0,
                        fp_diffs=0,
                        prints=0,
                        peaks=0,
                        wall=0,
                        spectral=0,
                        setup=0,
                        rss=0,
                        overflows=0,
                        latencies=[],
                        changed=[],
                    ),
                )
                if fp != prints or ep != peaks:
                    d["changed"].append(
                        dict(
                            ordinal=d["records"],
                            fingerprints=fp != prints,
                            peaks=ep != peaks,
                        )
                    )
                d["latencies"].append(m[0, 2] + m[0, 0])
                d["records"] += 1
                d["seconds"] += len(x) / 16000
                d["peak_diffs"] += int(ep != peaks)
                d["fp_diffs"] += int(fp != prints)
                d["prints"] += len(fp) // 16
                d["peaks"] += len(ep) // 16
                d["wall"] += m[0, 2]
                d["spectral"] += m[0, 1]
                d["setup"] += m[0, 0]
                d["rss"] = max(int(m[0, 3]), d["rss"])
                d["overflows"] += int(sum(m[0, 4:]))
            if i % 100 == 0:
                print(i, group, flush=True)
        for group, rows in totals.items():
            for d in rows.values():
                d["p95_ms"] = np.percentile(d.pop("latencies"), 95) * 1000
            print(
                group,
                [
                    (k, d["fp_diffs"], d["prints"], round(d["seconds"] / d["wall"]))
                    for k, d in rows.items()
                ],
            )
        out = args.work / ("pairs.json" if args.pairs else "triplets.json")
        out.write_text(
            json.dumps(
                dict(metadata=metadata, sweep=sweep, selected=selected, groups=totals),
                indent=2,
            )
        )


if __name__ == "__main__":
    main()

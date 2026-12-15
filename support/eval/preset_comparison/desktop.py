# SPDX-License-Identifier: AGPL-3.0-or-later
"""Compare release binaries using the seed-42 fixture and paired physical sessions."""

import argparse
import json
import hashlib
import subprocess
import tempfile
import time
from pathlib import Path
from types import SimpleNamespace
from concurrent.futures import ThreadPoolExecutor

from ..robustness.corpus import checksum
from ..robustness.metrics import classify
from ..robustness.runner import index

PRESETS = ("olaf", "olaf-lite", "gabor-pair", "gabor-triplet", "robust")


def cohorts(cache, captures):
    data = json.loads((cache / "manifest.json").read_text())
    refs = [dict(r, path=str(cache / r["file"])) for r in data["sources"]]
    for q in data["sources"] + data["cases"]:
        if checksum(cache / q["file"]) != q["sha256"]:
            raise ValueError(q["file"])
    yield (
        "digital",
        refs,
        [dict(q, path=str(cache / q["file"]), effect=q["kind"]) for q in data["cases"]],
    )
    yield from sessions(captures)


def sessions(captures):
    for i, src in enumerate(captures):
        refs = json.loads((src.parents[1] / "manifest.json").read_text())["records"]
        ids = {r["id"] for r in refs if r["indexed"]}
        cases = []
        for q in json.loads(src.read_text()):
            path = src.parent / q["query"]
            if (
                checksum(path) != q["sha256"]
                or (q["reference_id"] in ids) != q["indexed"]
            ):
                raise ValueError(path)
            cases.append(
                dict(
                    path=str(path),
                    id=q["reference_id"],
                    indexed=q["indexed"],
                    start=round(q["reference_start"] * 16000),
                    a=q["time_factor"],
                    p=q["pitch_factor"],
                    effect=q["effect"],
                )
            )
        yield "ota" + str(i), refs, cases


def decode(text):
    decoder = json.JSONDecoder()
    while text:
        row, pos = decoder.raw_decode(text)
        yield row
        text = text[pos:].lstrip()


def measure(binary, preset, refs, cases, work, threads):
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        args = SimpleNamespace(
            binary=binary,
            work_dir=Path(tmp),
            threads=threads,
            diagnostic_candidates=False,
            robust_peak_power=None,
            robust_lookup=None,
        )
        start = time.monotonic()
        env, stats = index(args, {"records": refs}, preset)
        stats["store_wall"] = time.monotonic() - start
        del stats["configuration"]
        if stats["indexed"] != sum(r["indexed"] for r in refs):
            raise ValueError("incomplete store")
        stats["rows"] = []
        start = time.monotonic()
        for i in range(0, len(cases), 50):
            batch = cases[i : i + 50]
            result = subprocess.run(
                [
                    binary,
                    "query",
                    "--threads",
                    str(threads),
                    "--format",
                    "json",
                    *(q["path"] for q in batch),
                ],
                env=env,
                text=True,
                capture_output=True,
                check=True,
            )
            out = sorted(decode(result.stdout.strip()), key=lambda r: r["query_index"])
            for q, row in zip(batch, out, strict=True):
                if (
                    Path(row["query_path"]).resolve() != Path(q["path"]).resolve()
                    or row["query_duration_seconds"] <= 0
                ):
                    raise ValueError("query mismatch")
                decision = classify(q, row["matches"], 0)
                stats["rows"].append(
                    [
                        q["effect"],
                        decision["outcome"],
                        row["query_duration_seconds"],
                        row["search_time_seconds"],
                        row["query_fingerprints"],
                    ]
                )
        stats["query_wall"] = time.monotonic() - start
        return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ["before", "after", "cache", "work"]:
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--captures", type=Path, nargs="+", required=True)
    parser.add_argument("--threads", type=int, default=3)
    parser.add_argument("--jobs", type=int, default=2)
    a = parser.parse_args()
    a.work.mkdir(exist_ok=True, parents=True)
    for name, refs, cases in cohorts(
        a.cache.resolve(), [p.resolve() for p in a.captures]
    ):
        digest = hashlib.sha256()
        for item in refs + cases:
            digest.update(json.dumps(item, sort_keys=True).encode())
            digest.update(checksum(Path(item["path"])).encode())

        def task(job):
            version, preset = job
            binary = getattr(a, version).resolve()
            path = a.work / f"{name}-{version}-{preset}.json"
            sig = [
                checksum(binary),
                preset,
                digest.hexdigest(),
                a.threads,
                checksum(Path(__file__)),
            ]
            if path.exists() and json.loads(path.read_text())["signature"] == sig:
                return
            print("start", path.name, flush=True)
            stats = measure(binary, preset, refs, cases, a.work, a.threads)
            stats["signature"] = sig
            path.write_text(json.dumps(stats))
            print(
                "done",
                path.name,
                round(stats["query_wall"], 2),
                len(stats["rows"]),
                flush=True,
            )

        with ThreadPoolExecutor(a.jobs) as pool:
            list(pool.map(task, [(v, p) for p in PRESETS for v in ["before", "after"]]))


if __name__ == "__main__":
    main()

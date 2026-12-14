# SPDX-License-Identifier: AGPL-3.0-or-later
"""Prepare a local replay or independent, resumable scale cohort."""

import argparse
import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random
import subprocess
import wave
from array import array


def sha(buf):
    return hashlib.sha256(buf).hexdigest()


def prepare(args):
    root = args.root.resolve()
    fixture = args.fixture
    if (fixture / "refs").exists():
        data = json.loads((fixture / "run.json").read_text())
    else:
        data = json.loads((fixture / "manifest.json").read_text())
    out = root / str(args.size)
    out.mkdir(exist_ok=True)
    signature = dict(
        fixture=data["fixture"],
        seed=args.seed,
        size=args.size,
        peaks=sha((root / "peaks").read_bytes()),
        paths=sha(args.paths.read_bytes()) if args.paths else None,
    )
    lock = out / "run.json"
    if lock.exists() and json.loads(lock.read_text()) != signature:
        raise ValueError("use fresh scratch for changed inputs")
    lock.write_text(json.dumps(signature))

    def extract(item):
        name = item["file"]
        path = fixture / name
        if sha(path.read_bytes()) != item["sha256"]:
            raise ValueError(name)
        with wave.open(str(path)) as w:
            assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (
                16000,
                1,
                2,
            )
            pcm = array("h", w.readframes(w.getnframes()))
        raw = array("f", (v / 32768 for v in pcm)).tobytes()
        return store(name, raw)

    def store(name, raw):
        trace = subprocess.run(
            [root / "peaks"], input=raw, stdout=subprocess.PIPE, check=True
        ).stdout
        (out / name).with_suffix(".ep").write_bytes(trace)
        return sha(trace)

    with ThreadPoolExecutor(args.jobs) as pool:
        if (fixture / "refs").exists():
            import shutil

            rows = (fixture / "refs").read_text().splitlines()
            queries = (fixture / "queries").read_text().splitlines()
            for f in fixture.glob("*.ep"):
                shutil.copyfile(f, out / f.name)
        else:
            refs = [r for r in data["sources"] if r["indexed"]]
            cases = data["cases"]
            list(pool.map(extract, data["sources"] + cases))
            rows = [f"{r['file'][:-4]}.ep {r['samples']}" for r in refs]
            ids = {r["id"]: i + 1 for i, r in enumerate(refs)}
            queries = [
                f"{q['file'][:-4]}.ep {ids.get(q['id'], 0)} {q['start']}" for q in cases
            ]
        if args.size > len(rows):
            paths = sorted(
                p
                for p in args.paths.read_bytes().split(b"\0")
                if p.lower().endswith((b".mp3", b".wav", b".flac", b".m4a", b".ogg"))
            )
            random.Random(args.seed).shuffle(paths)
            import struct

            def signature_points(name):
                points = set()
                with name.open("rb") as f:
                    while len(points) < 300 and (head := f.read(8)):
                        _, n = struct.unpack("ii", head)
                        for t, k, _, _ in struct.iter_unpack("iiff", f.read(n * 16)):
                            points.add((t, k))
                return sorted(points)[:300]

            excluded = set()
            for f in fixture.glob("s*.ep"):
                excluded.update(signature_points(f))

            def decode(i):
                proc = subprocess.run(
                    [
                        "ffmpeg",
                        "-v",
                        "error",
                        "-nostdin",
                        "-i",
                        paths[i],
                        "-t",
                        "240",
                        "-ar",
                        "16000",
                        "-ac",
                        "1",
                        "-f",
                        "f32le",
                        "-",
                    ],
                    capture_output=True,
                )
                if proc.returncode or len(proc.stdout) != 15360000:
                    return None
                name = f"d{i}.ep"
                check = store(name, proc.stdout)
                points = signature_points(out / name)
                if (
                    not points
                    or len(excluded.intersection(points)) > len(points) * 0.45
                ):
                    return None
                return [i, sha(proc.stdout), name, check]

            manifest = out / "cohort.jsonl"
            records = (
                [json.loads(s) for s in manifest.read_text().splitlines()]
                if manifest.exists()
                else []
            )
            seen = set()
            for i, h, name, check in records:
                if sha((out / name).read_bytes()) != check:
                    raise ValueError(name)
                seen.add(h)
                rows.append(f"{name} 3840000")
            start = records[-1][0] + 1 if records else 0
            with manifest.open("a") as log:
                for j in range(start, len(paths), args.jobs):
                    if len(rows) >= args.size:
                        break
                    for record in pool.map(
                        decode, range(j, min(j + args.jobs, len(paths)))
                    ):
                        if record and record[1] not in seen and len(rows) < args.size:
                            seen.add(record[1])
                            rows.append(f"{record[2]} 3840000")
                            print(json.dumps(record), file=log, flush=True)
    if len(rows) != args.size:
        raise ValueError(f"only {len(rows)} eligible sources")
    (out / "refs").write_text("\n".join(rows))
    (out / "queries").write_text("\n".join(queries))


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("fixture", type=Path)
    p.add_argument("--paths", type=Path)
    p.add_argument("--size", type=int, default=100)
    p.add_argument("--seed", type=int, default=42)
    p.add_argument("--jobs", type=int, default=4)
    prepare(p.parse_args())

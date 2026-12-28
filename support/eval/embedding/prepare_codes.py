#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Compute NMFP codes for many recordings, as the examples that Sven learns from.

Takes a list of paths below a music folder in a fixed shuffled order. The place in that
order is the identifier of a recording. Resumable. Stops when a source cannot be read,
so a lost mount is not mistaken for unusable audio.
"""

import argparse
import hashlib
import json
import random
import subprocess
import time
import unicodedata
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from scipy.signal import resample_poly

from nmfp import Nmfp

# Seconds to use of every recording, the shortest recording, and recordings per file.
SECONDS, MINIMUM, SHARD = 240, 180, 40


def decode(ffmpeg, path):
    try:
        raw = subprocess.run(
            [ffmpeg, "-nostdin", "-v", "error", "-xerror", "-t", str(SECONDS), "-i", path,
             "-map", "0:a:0", "-ac", "1", "-ar", "40000", "-f", "s16le", "-"],
            capture_output=True, check=True, timeout=180).stdout
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
        with open(path, "rb") as f:  # Raises when the mount is gone.
            f.read(1 << 20)
        return None
    x = np.frombuffer(raw, np.int16)
    if len(x) < MINIMUM * 40000 or not x.any():
        return None
    codes = resample_poly(x.astype(np.float32) / 32768, 1, 5).astype(np.float32)
    return hashlib.sha256(raw).hexdigest(), len(x) / 40000, codes


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("root", type=Path)
    p.add_argument("paths", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--start", type=int, required=True)
    p.add_argument("--count", type=int, required=True)
    p.add_argument("--weights", required=True)
    p.add_argument("--ffmpeg", default="ffmpeg")
    p.add_argument("--device", default="cuda")
    p.add_argument("--workers", type=int, default=8)
    a = p.parse_args()
    names = sorted(a.paths.read_text().splitlines())
    random.Random(5).shuffle(names)
    nfc = lambda s: unicodedata.normalize("NFC", s)
    listing = subprocess.run(["find", ".", "-type", "f", "-print0"], cwd=a.root, check=True, capture_output=True).stdout
    spelled = {nfc(n): n for n in listing.decode("utf-8", "surrogateescape").split("\0")}
    print(len(spelled), "files on the mount,", sum(nfc(n) not in spelled for n in names), "listed files absent", flush=True)
    first = {}
    for i, n in enumerate(names):
        first.setdefault(nfc(n), i)  # The list repeats some files. Use each one once.
    a.out.mkdir(parents=True, exist_ok=True)
    log = a.out / "shards.jsonl"
    done = [json.loads(s) for s in log.read_text().splitlines()] if log.exists() else []
    seen = {t["sha"] for s in done for t in s["tracks"]}
    total, at = sum(len(s["tracks"]) for s in done), done[-1]["next"] if done else a.start
    model = Nmfp(a.weights, a.device)
    with ThreadPoolExecutor(a.workers) as pool:
        def submit(at):
            batch = [spelled.get(nfc(n)) if first[nfc(n)] == at + i else None
                     for i, n in enumerate(names[at : at + SHARD])]
            return at, [n and pool.submit(decode, a.ffmpeg, str(a.root / n)) for n in batch]

        queue = [submit(at), submit(at + SHARD)]
        while total < a.count and queue[0][1]:
            start = time.time()
            at, futures = queue.pop(0)
            queue.append(submit(at + 2 * SHARD))
            tracks, codes = [], []
            for i, f in enumerate(futures):
                r = f and f.result()
                if not r or r[0] in seen or total + len(tracks) >= a.count:
                    continue
                seen.add(r[0])
                e = model.embed(r[2], 4000).cpu().numpy().astype(np.float16)
                tracks.append(dict(id=f"d{at + i:06}", sha=r[0], seconds=round(r[1], 2), codes=len(e), hashes=0))
                codes.append(e)
            if tracks:
                np.savez(a.out / f"shard{at:06}.npz", codes=np.concatenate(codes))
            total += len(tracks)
            with log.open("a") as f:
                f.write(json.dumps(dict(at=at, next=at + len(futures), tracks=tracks)) + "\n")
            print(f"{total} tracks, {len(tracks)}/{len(futures)} usable, {time.time() - start:.1f} s", flush=True)


if __name__ == "__main__":
    main()

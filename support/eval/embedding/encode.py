#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Encode cached audio with a trained Sven network, on a GPU, into packed codes and cells.

`cells` fits cell centers on codes of some training tracks. `tracks` writes packed codes of
every track and, as realistic filler, of the same tracks at speeds far outside the range
that Sven searches. Filler sounds like music but can never be a correct answer.
"""

import argparse
import json
import random
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
import torch
import torch.nn.functional as F

import sven_net as sn

CELLS, DEVIATION = 65536, 128**-0.5
SPEEDS = (0.62, 0.70, 0.77, 1.30, 1.40, 1.52)


def change_speed(x, speed):
    """Resample with a Fourier transform. The result plays that many times faster.

    Silence is added first, so both transforms have a length without large prime factors.
    """
    parts = -(-len(x) // round(100_000 * speed))
    keep_samples, n = round(len(x) / speed), 100_000 * parts
    x = F.pad(x, (0, round(100_000 * speed) * parts - len(x)))
    X = torch.fft.rfft(x)
    keep = min(len(X), n // 2 + 1)
    Y = torch.zeros(n // 2 + 1, dtype=X.dtype, device=x.device)
    Y[:keep] = X[:keep]
    return torch.fft.irfft(Y, n)[:keep_samples] * (n / len(x))


def pack(z):
    """The same bits as olaf_sven_code_pack()."""
    weight = 2 ** torch.arange(8, device=z.device)
    bits = lambda b: (b.view(len(b), 16, 8) * weight).sum(2).to(torch.uint8)
    return torch.cat([bits(z > 0), bits(z.abs() > 0.9815988 * DEVIATION)], 1)


def nearest(z, centers):
    """The same cells as olaf_sven_search_cell(), which rounds the vector to 8 bits."""
    q = (z / z.abs().amax(1, keepdim=True) * 127).round()
    return (q @ centers.T).argmax(1)


def listed(folders):
    for folder in folders:
        for line in (folder / "shards.jsonl").read_text().splitlines():
            for t in json.loads(line)["tracks"]:
                yield t["id"]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("command", choices=("cells", "tracks"))
    p.add_argument("net", type=Path)
    p.add_argument("audio", type=Path)
    p.add_argument("centers", type=Path)
    p.add_argument("folders", type=Path, nargs="+")
    p.add_argument("--output", type=Path)
    p.add_argument("--filler", type=int, default=0, help="number of filler tracks")
    p.add_argument("--only-filler", action="store_true", help="leave out the tracks themselves")
    p.add_argument("--reserve", type=int, default=12)
    p.add_argument("--device", default="cuda")
    a = p.parse_args()
    enc = sn.Encoder(a.net, a.device)
    names = [i for i in listed(a.folders) if (a.audio / f"{i}.s16").exists()]
    read = lambda i: torch.from_numpy(np.fromfile(a.audio / f"{i}.s16", np.int16))
    began = time.time()

    def load(ids):
        with ThreadPoolExecutor(4) as pool:
            for start in range(0, len(ids), 64):
                yield from zip(ids[start : start + 64], pool.map(read, ids[start : start + 64]))

    if a.command == "cells":
        some = [i for i in names if int(i[1:]) % a.reserve]
        random.Random(3).shuffle(some)
        x = torch.cat([enc.embed(s.to(a.device).float() / 32768)[0] for _, s in load(some[:5000])])
        x = x[torch.randperm(len(x), device=a.device)[: 24 * CELLS]]
        c = x[:CELLS].clone()
        for _ in range(8):
            near = torch.cat([(q @ c.T).argmax(1) for q in x.split(8192)])
            c = F.normalize(torch.zeros_like(c).index_add_(0, near, x) + 1e-6 * c, dim=1)
        size = torch.bincount(near, minlength=CELLS)
        c = c.cpu().numpy()
        (c * 127 / np.abs(c).max()).round().astype(np.int8).tofile(a.centers)
        print(len(x), "codes, largest cell", size.max().item(), "empty", (size == 0).sum().item(), f"{time.time() - began:.0f} s")
        return

    centers = torch.tensor(np.fromfile(a.centers, np.int8).reshape(CELLS, 128), device=a.device).float()
    a.output.mkdir(parents=True, exist_ok=True)
    jobs = [] if a.only_filler else [(i, 1.0) for i in names]
    jobs += [(i, s) for s in SPEEDS for i in names][: a.filler]
    done = 0
    with open(a.output / "tracks.jsonl", "w") as log, open(a.output / "codes.bin", "wb") as out:
        for n, ((i, speed), (_, s)) in enumerate(zip(jobs, load([i for i, _ in jobs]))):
            x = s.to(a.device).float() / 32768
            x = x if speed == 1 else change_speed(x, speed)
            z = enc.embed(x)[0]
            cells = torch.cat([nearest(q, centers) for q in z.split(4096)])
            out.write(pack(z).cpu().numpy().tobytes() + cells.cpu().numpy().astype("<u2").tobytes())
            log.write(json.dumps(dict(id=i if speed == 1 else f"x{speed}-{i}", codes=len(z), seconds=round(len(x) / 8000, 2))) + "\n")
            done += len(z)
            if n % 2000 == 1999:
                print(n + 1, "of", len(jobs), f"{done / (time.time() - began):.0f} codes/s", flush=True)
    print(len(jobs), "tracks", done, "codes", f"{time.time() - began:.0f} s", flush=True)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Fingerprint many distractor recordings once for every system, in resumable shards.

Source files are copied over SSH one shard at a time, which is much faster than reading
them through a network mount. An incomplete copy stops the run, so a lost connection
is never mistaken for unusable audio.

Reads a list of paths below a read-only music folder, takes the first four minutes of
each usable file, and keeps only Sven embeddings, POLARIS hashes and an Olaf index.
Decoded audio lives in a temporary directory for one shard at a time.
"""

import argparse
import hashlib
import json
import os
import random
import shlex
import shutil
import subprocess
import time
import unicodedata
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

SECONDS, MINIMUM, SHARD = 240, 180, 40


def decode(job):
    """Return PCM digest and POLARIS postings, and leave 8 and 16 kHz audio in temp files."""
    from polaris.fingerprint import fingerprint_reference
    from scipy.signal import resample_poly

    path, dest = job
    try:
        raw = subprocess.run(
            ["ffmpeg", "-nostdin", "-v", "error", "-xerror", "-t", str(SECONDS), "-i", path,
             "-map", "0:a:0", "-ac", "1", "-ar", "40000", "-f", "s16le", "-"],
            capture_output=True, check=True, timeout=120).stdout
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
        return None
    x = np.frombuffer(raw, np.int16)
    if len(x) < MINIMUM * 40000 or not x.any():
        return None
    import soundfile

    f = x.astype(np.float32) / 32768
    np.save(dest + ".npy", resample_poly(f, 1, 5).astype(np.float32))
    soundfile.write(dest + ".wav", np.clip(resample_poly(f, 2, 5), -1, 1), 16000, subtype="PCM_16")
    hashes = sorted(fingerprint_reference(x, 40000, packed=True))
    return (hashlib.sha256(raw).hexdigest(), len(x) / 40000,
            np.array([h for h, _ in hashes], np.uint64), np.array([t for _, t in hashes], np.uint16))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("host", help="SSH host that holds the music")
    p.add_argument("root", help="music folder on that host")
    p.add_argument("paths", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--count", type=int, default=5000)
    p.add_argument("--weights", required=True)
    p.add_argument("--binary", required=True)
    p.add_argument("--workers", type=int, default=5)
    a = p.parse_args()
    from nmfp import Nmfp

    names = sorted(a.paths.read_text().splitlines())
    random.Random(5).shuffle(names)
    # macOS lists accents decomposed. Look up how the host spells each name.
    find = f"cd {shlex.quote(a.root)} && find . -name @eaDir -prune -o -type f -print0"
    listing = subprocess.run(["ssh", "-o", "BatchMode=yes", a.host, find], check=True, capture_output=True).stdout
    spelled = {unicodedata.normalize("NFC", n): n for n in listing.decode("utf-8", "surrogateescape").split("\0")}
    absent = sum(unicodedata.normalize("NFC", n) not in spelled for n in names)
    print(len(names), "listed,", absent, "absent on the host", flush=True)
    a.out.mkdir(parents=True, exist_ok=True)
    home = a.out / "olaf-home"
    (home / ".olaf").mkdir(parents=True, exist_ok=True)
    (home / ".olaf/olaf_config.json").write_text(
        json.dumps(dict(diagnostic_candidates=True, number_of_eps_per_fp=3)))
    env = dict(os.environ, HOME=str(home))
    model = Nmfp(a.weights)
    log = a.out / "shards.jsonl"
    done = [json.loads(line) for line in log.read_text().splitlines()] if log.exists() else []
    seen = {t["sha"] for s in done for t in s["tracks"]}
    total, at = sum(len(s["tracks"]) for s in done), done[-1]["next"] if done else 0
    with ProcessPoolExecutor(a.workers) as pool:
        def submit(at, k):
            temp = a.out / f"temp{k % 2}"
            shutil.rmtree(temp, ignore_errors=True)
            temp.mkdir()
            batch = names[at : at + SHARD]
            wanted = [n for n in (spelled.get(unicodedata.normalize("NFC", n)) for n in batch) if n]
            source = temp / "source"
            source.mkdir()
            command = f"cd {shlex.quote(a.root)} && tar cf - --null -T -"
            with subprocess.Popen(["ssh", "-o", "BatchMode=yes", a.host, command],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE) as remote:
                unpack = subprocess.Popen(["tar", "xf", "-", "-C", source], stdin=remote.stdout)
                remote.stdin.write(b"".join(n.encode("utf-8", "surrogateescape") + b"\0" for n in wanted))
                remote.stdin.close()
                unpack.wait()
                if remote.wait():
                    raise SystemExit(f"copying shard {at} failed, run again to resume")
            # Names that differ only in case can collide on macOS. Fetch those one by one.
            local = [source / n for n in batch]
            missing = [i for i, path in enumerate(local) if not path.is_file()]
            if len(missing) > 5:
                raise SystemExit(f"{len(missing)} files missing from shard {at}, run again to resume")
            for i in missing:
                local[i] = temp / f"single{i}{Path(batch[i]).suffix}"
                name = spelled.get(unicodedata.normalize("NFC", batch[i]))
                if name:
                    with local[i].open("wb") as f:
                        subprocess.run(["ssh", "-o", "BatchMode=yes", a.host,
                                        f"cd {shlex.quote(a.root)} && cat {shlex.quote(name)}"], stdout=f, check=True)
            return at, temp, batch, [
                pool.submit(decode, (str(local[i]), str(temp / f"{at + i:06}"))) for i, n in enumerate(batch)]

        k, ahead = 0, submit(at, 0)
        while total < a.count and ahead[2]:
            if shutil.disk_usage(a.out).free < 8e9:
                raise SystemExit("less than 8 GB free, stopping")
            start = time.time()
            at, temp, batch, futures = ahead
            results = [f.result() for f in futures]
            k += 1
            ahead = submit(at + len(batch), k)  # Decode the next shard while this one embeds.
            tracks, codes, keys, times = [], [], [], []
            for i, r in enumerate(results):
                if r is None or r[0] in seen or total + len(tracks) >= a.count:
                    continue
                seen.add(r[0])
                name = f"{at + i:06}"
                e = model.embed(np.load(temp / f"{name}.npy"), 4000).cpu().numpy().astype(np.float16)
                tracks.append(dict(id=f"d{name}", sha=r[0], seconds=round(r[1], 2), codes=len(e), hashes=len(r[2])))
                codes.append(e), keys.append(r[2]), times.append(r[3])
            if tracks:
                subprocess.run([a.binary, "store", "--threads", "3", "--with-ids",
                                *(s for t in tracks for s in (str(temp / f"{t['id'][1:]}.wav"), t["id"]))],
                               env=env, check=True, capture_output=True)
                np.savez(a.out / f"shard{at:06}.npz", codes=np.concatenate(codes),
                         keys=np.concatenate(keys), times=np.concatenate(times))
            total += len(tracks)
            with log.open("a") as f:
                f.write(json.dumps(dict(at=at, next=at + len(batch), tracks=tracks)) + "\n")
            print(f"{total} tracks, {len(tracks)}/{len(batch)} usable, {time.time() - start:.1f} s", flush=True)
    shutil.rmtree(a.out / "temp0", ignore_errors=True)
    shutil.rmtree(a.out / "temp1", ignore_errors=True)


if __name__ == "__main__":
    main()

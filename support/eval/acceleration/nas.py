# SPDX-License-Identifier: AGPL-3.0-or-later
"""Stream a seeded MP3 cohort from a read-only NAS through an SSH host."""

import struct
import os

import argparse
import hashlib
import json
import shlex
import subprocess
import tempfile
import time
from pathlib import Path
from contextlib import ExitStack
from concurrent.futures import ThreadPoolExecutor
from run import run
import numpy as np

# Keep remote input read-only. Remux the opening excerpt without transcoding.
REMOTE = r"""
import random,json,sys,subprocess,struct
from concurrent.futures import ThreadPoolExecutor
manifest,n,seed=sys.argv[1:]
paths=sorted(set(json.loads(line)[0] for line in open(manifest)))
paths=[p for p in paths if p.lower().endswith('.mp3')]
random.Random(int(seed)).shuffle(paths)
def get(p):
 r=subprocess.run(['ffmpeg','-nostdin','-v','error','-i',p,'-t','20','-map','0:a:0','-c:a','copy','-f','mp3','-'],capture_output=True,timeout=60)
 return r.stdout if r.returncode==0 else b''
count=0
with ThreadPoolExecutor(4) as pool:
 for start in range(0,len(paths),16):
  for data in pool.map(get,paths[start:start+16]):
   if len(data)<32000:continue
   sys.stdout.buffer.write(struct.pack('<I',len(data))+data)
   count+=1
   if count==int(n):sys.exit(0)
raise RuntimeError('insufficient audio')
"""


def decode(p):
    cmd = [
        "ffmpeg",
        "-nostdin",
        "-v",
        "error",
        "-i",
        p,
        "-ac",
        "1",
        "-ar",
        "16000",
        "-f",
        "f32le",
    ]
    data = subprocess.check_output([*cmd, "-"])
    if not data:
        raise ValueError(p)
    return np.frombuffer(data, "<f4")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("binary", type=Path)
    parser.add_argument("host")
    parser.add_argument("manifest")
    parser.add_argument("--count", type=int, default=1000)
    parser.add_argument("--seed", type=int, default=42)
    a = parser.parse_args()
    digest = hashlib.sha256()
    start = time.monotonic()
    t = dict(
        transfer_wait=0,
        store=0,
        pipe_decode=0,
        seconds=0,
        compressed_bytes=0,
        records=0,
    )
    backends = dict(stock=1, direct=512, early=128)
    with ExitStack() as stack:
        root = Path(stack.enter_context(tempfile.TemporaryDirectory(dir=a.work)))
        env = dict(os.environ, HOME=str(root), TMPDIR=str(root))
        pool = stack.enter_context(ThreadPoolExecutor(5))
        procs = {
            k: stack.enter_context(
                subprocess.Popen(
                    [a.work / k], stdin=subprocess.PIPE, stdout=subprocess.PIPE
                )
            )
            for k in backends
        }
        remote = stack.enter_context(
            subprocess.Popen(
                [
                    "ssh",
                    a.host,
                    shlex.join(
                        ["python3", "-c", REMOTE, a.manifest, str(a.count), str(a.seed)]
                    ),
                ],
                stdout=subprocess.PIPE,
            )
        )
        for first in range(0, a.count, 32):
            paths = []
            then = time.monotonic()
            for i in range(first, min(first + 32, a.count)):
                size = struct.unpack("<I", remote.stdout.read(4))[0]
                if not 0 < size <= 8_000_000:
                    raise ValueError(size)
                data = remote.stdout.read(size)
                if len(data) != size:
                    raise EOFError()
                digest.update(data)
                path = root / f"track{i:05}.mp3"
                path.write_bytes(data)
                paths.append(path)
                t["compressed_bytes"] += size
            t["transfer_wait"] += time.monotonic() - then
            then = time.monotonic()
            r = subprocess.run(
                [a.binary, "store", "--threads", "5", "--format", "json", *paths],
                env=env,
                capture_output=True,
                check=True,
            )
            rows = [
                json.loads(line)
                for line in r.stderr.splitlines()
                if line.startswith(b"{")
            ]
            if len(rows) != len(paths) or any(row["action"] != "store" for row in rows):
                raise ValueError(r.stderr[-400:])
            t["store"] += time.monotonic() - then
            then = time.monotonic()
            batch = list(pool.map(decode, paths))
            t["pipe_decode"] += time.monotonic() - then
            for path, x in zip(paths, batch):
                path.unlink()
                t["seconds"] += len(x) / 16000
                t["records"] += 1
                for name, p in procs.items():
                    m, events = run(p, x, backends[name], False, False, 1)
                    if name == "stock":
                        baseline = events
                    t[name] = t.get(name, 0) + m[0, 2]
                    key = name + "_diffs"
                    t[key] = t.get(key, 0) + int(events != baseline)
            print(t["records"], flush=True)
        if remote.wait():
            raise RuntimeError("SSH failed")
        t.update(
            data_sha256=digest.hexdigest(),
            seed=a.seed,
            wall=time.monotonic() - start,
            index_bytes=sum(p.stat().st_size for p in root.rglob("data.mdb")),
        )
        (a.work / "nas.json").write_text(json.dumps(t, indent=2))


if __name__ == "__main__":
    main()

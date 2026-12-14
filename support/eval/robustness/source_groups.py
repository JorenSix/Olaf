"""Screen for common audio before splitting a corpus. Run in private scratch."""

import argparse
import array
import hashlib
import json
import math
import subprocess as sp
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from .corpus import RATE, checksum, digest, save

HOP = 512
STRIDE = 4
CAP = 32
VERSION = 1


def decode(path, seconds, ffmpeg):
    raw = sp.check_output(
        [ffmpeg, "-nostdin", "-v", "error", "-xerror", "-threads", "1",
         "-i", path, "-t", str(seconds), "-ac", "1", "-ar", str(RATE),
         "-f", "s16le", "-"], timeout=180, stderr=sp.PIPE)
    if len(raw) != seconds * 2 * RATE:
        raise ValueError("short recording")
    return raw


def describe(path, seconds, ffmpeg, helper, cache, identity):
    """Checkpoint only content digests and compact, checksummed spectral sketches."""
    try:
        stat = Path(path).stat()
        key = digest([identity, path, stat.st_size, stat.st_mtime_ns])
        meta = cache / (key + ".json")
        binary = cache / (key + ".bin")
        if meta.exists() and binary.exists():
            row = json.loads(meta.read_text())
            if row["path"] == path and row["sketch"] == checksum(binary):
                return row
        pcm = decode(path, seconds, ffmpeg)
        sketch = sp.check_output([helper], input=pcm, timeout=60)
        if len(sketch) != 4 * (seconds * RATE // HOP - 24):
            raise RuntimeError("sketch length mismatch")
        if len(set(sketch[i:i+4] for i in range(0, len(sketch), 4))) < 20:
            raise ValueError("insufficient spectral variation")
        tmp = binary.with_suffix(".tmp")
        tmp.write_bytes(sketch)
        tmp.replace(binary)
        row = dict(path=path, id=hashlib.sha256(pcm).hexdigest(),
                   samples=len(pcm)//2, sketch=checksum(binary), key=key)
        save(meta, row)
        return row
    except (ValueError, sp.SubprocessError) as exc:
        return dict(path=path, error=str(exc))


def unpack(code, data):
    values = array.array(code, data)
    if sys.byteorder != "little":
        values.byteswap()
    return values


def candidates(records, cache):
    """Vote on aligned offsets using capped inverted postings at 128 ms spacing.

    Probe every 32 ms so arbitrary starts need at most a 16 ms lag correction.
    A saturated sketch is skipped completely. Each recording pair needs at
    least five shared sketches spanning two seconds at a common offset.
    """
    if len(records) > 65535:
        raise ValueError("too many sources for 16-bit posting IDs")
    heads = array.array("I", [0]) * (1 << 24)
    counts = bytearray(1 << 24)
    previous = array.array("I", [0])
    positions = array.array("I", [0])
    for i, record in enumerate(records):
        keys = unpack("I", (cache / (record["key"] + ".bin")).read_bytes())
        if len(keys) > 65535:
            raise ValueError("too many frames for 16-bit offsets")
        votes = {}
        for t, key in enumerate(keys):
            if counts[key] >= CAP:
                continue
            node = heads[key]
            while node:
                packed = positions[node]
                lag = (packed & 65535) - t
                source = packed >> 16
                votes.setdefault((source, lag), []).append(t)
                node = previous[node]
        best = {}
        for (j, lag), frames in votes.items():
            if len(frames) >= 5 and (frames[-1]-frames[0])*HOP >= 2*RATE:
                entry = len(frames), frames[len(frames)//2], lag
                best[j] = max(best.get(j, entry), entry)
        for j, (n, frame, lag) in sorted(best.items()):
            yield i, j, n, frame, lag
        for t in range(0, len(keys), STRIDE):
            key = keys[t]
            if counts[key] < CAP:
                counts[key] += 1
                previous.append(heads[key])
                positions.append(i << 16 | t)
                heads[key] = len(positions) - 1


def similarity(x, y):
    """Absolute normalized correlation, allowing gain and polarity changes."""
    dot = getattr(math, "sumprod", lambda a, b: sum(v*w for v, w in zip(a, b)))
    power = math.sqrt(dot(x, x) * dot(y, y))
    return abs(dot(x, y)) / power if power else 0.


def verify(x, y, frame, lag):
    """Check a four-second region, with a second full-rate pass in four parts."""
    pad = HOP//2
    length = 4*RATE
    delta = lag*HOP
    low = max(0, pad-delta)
    high = min(len(x), len(y)-pad-delta)-length
    if high < low:
        return 0., delta, []
    start = min(high, max(low, (frame+12)*HOP - length//2))
    stop = start + length
    probe = x[start:stop:79]
    _, shift = max((similarity(probe, y[start+k:stop+k:79]), k)
                   for k in range(delta-pad, delta+pad+1))
    parts = [similarity(x[t:t+RATE], y[t+shift:t+shift+RATE])
             for t in range(start, stop, RATE)]
    return similarity(x[start:stop], y[start+shift:stop+shift]), shift, parts


def group(records, prior, cache, seconds, ffmpeg):
    """Combine confirmed overlaps transitively and quarantine unresolved families."""
    parent = {r["id"]: r["id"] for r in records}
    unique = {}
    blocked = set()
    edges = []

    def root(k):
        while parent[k] != k:
            parent[k] = parent[parent[k]]
            k = parent[k]
        return k

    for r in records:
        if r["path"] in prior:
            blocked.add(r["id"])
        unique.setdefault(r["id"], r)
    rows = list(unique.values())

    def read(record):
        raw = decode(record["path"], seconds, ffmpeg)
        if hashlib.sha256(raw).hexdigest() != record["id"]:
            raise ValueError("PCM changed since screening")
        return unpack("h", raw)

    for i, j, n, frame, lag in candidates(rows, cache):
        a, b = rows[i], rows[j]
        left, right = root(a["id"]), root(b["id"])
        if left == right:
            continue
        score, shift, parts = verify(read(a), read(b), frame, lag)
        confirmed = score >= .8 and sum(s >= .7 for s in parts) >= 3
        edges.append(dict(a=a["id"], b=b["id"], votes=n, offset_samples=shift,
                          similarity=score, parts=parts, confirmed=confirmed))
        if confirmed:
            parent[max(left, right)] = min(left, right)
        else:
            blocked.update([left, right])
    quarantine = {root(k) for k in blocked}
    excluded, safe = [], []
    for r in records:
        family = root(r["id"])
        if family in quarantine:
            excluded.append([r["path"], "prior or unresolved family"])
        else:
            safe.append(dict(path=r["path"], id=r["id"], samples=r["samples"],
                             group=family))
    return safe, excluded, edges


def paths(file):
    for line in file.read_text().splitlines():
        p = Path(json.loads(line)[0])
        if not p.is_absolute():
            raise ValueError("require absolute input paths")
        yield str(p.resolve())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sources", type=Path, required=True, help="JSONL [absolute path, ...]")
    parser.add_argument("--prior", type=Path, help="same format, quarantine every linked source")
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--seconds", type=int, default=240)
    parser.add_argument("--threads", type=int, default=2)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    a = parser.parse_args()
    if not 5 <= a.seconds <= 2000 or not 1 <= a.threads <= 32:
        parser.error("require 5..2000 seconds, 1..32 workers")
    prior = set(paths(a.prior)) if a.prior else set()
    sources = sorted(set(paths(a.sources)) | prior)
    cache = a.work_dir / "sketches"
    cache.mkdir(parents=True, exist_ok=True)
    source = Path(__file__).with_name("source_sketch.c")
    helper = (a.work_dir / "source_sketch").resolve()
    sp.run(["cc", "-std=c11", "-O3", source, "-lm", "-o", helper], check=True)
    identity = dict(version=VERSION, seconds=a.seconds, sketch=checksum(source),
                    ffmpeg=sp.check_output([a.ffmpeg, "-version"], text=True).splitlines()[0])
    records, failures = [], []
    with ThreadPoolExecutor(a.threads) as pool:
        def extract(path):
            return describe(path, a.seconds, a.ffmpeg, helper, cache, identity)
        for i, record in enumerate(pool.map(extract, sources), 1):
            if "error" in record:
                if record["path"] in prior:
                    raise RuntimeError("unscreened prior: " + str(record))
                failures.append([record["path"], record["error"]])
            else:
                records.append(record)
            if i % 100 == 0:
                print(i, "sources screened", len(failures), "excluded", flush=True)
    safe, excluded, edges = group(records, prior, cache, a.seconds, a.ffmpeg)
    data = dict(records=safe, excluded=failures + excluded, edges=edges,
                identity=identity, sources=checksum(a.sources),
                prior=checksum(a.prior) if a.prior else None)
    save(a.work_dir / "groups.json", data)
    print(len(safe), "eligible files,", len({r["group"] for r in safe}),
          "independent groups,", len(edges), "candidate links,", len(data["excluded"]), "excluded")


if __name__ == "__main__":
    main()

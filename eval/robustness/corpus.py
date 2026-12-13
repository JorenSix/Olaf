"""Stable source identities, deterministic splits and excerpt selection."""

import hashlib
from pathlib import Path
import json
import random
import subprocess

RATE = 16000
EXTENSIONS = {".au", ".mp3", ".flac", ".wav", ".ogg", ".mp4", ".m4a", ".wv", ".ape", ".wma"}


def digest(obj):
    return hashlib.sha256(
        json.dumps(obj, sort_keys=True, allow_nan=False).encode()
    ).hexdigest()


def checksum(path):
    sha = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            sha.update(chunk)
    return sha.hexdigest()


def save(path, data):
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(
        json.dumps(data, sort_keys=True, indent=2, allow_nan=False) + "\n"
    )
    temporary.replace(path)


def run(*args, env=None):
    process = subprocess.run(args, text=True, capture_output=True, env=env)
    if process.returncode:
        raise RuntimeError(
            f"{args[0]} returned {process.returncode}: {process.stderr[-1024:]}"
        )
    return process


def scan(root, limit, seed, ffprobe, split, fraction, corpus, source_audit=None,
         ffmpeg="ffmpeg"):
    """Optionally split only music sources cleared by a precomputed overlap audit."""
    if source_audit is not None:
        if corpus != "music":
            raise ValueError("source audit requires the music corpus")
        from .source_groups import decode
        audit = json.loads(Path(source_audit).read_text())
        paths = {Path(r["path"]): r for r in audit["records"]
                 if Path(r["path"]).is_relative_to(root.resolve())}
        selected_paths = sorted(paths)
        random.Random(seed).shuffle(selected_paths)
        groups = {}
        for path in selected_paths:
            item = paths[path]
            if item["group"] in groups:
                continue
            pcm = decode(path, audit["identity"]["seconds"], ffmpeg)
            if hashlib.sha256(pcm).hexdigest() != item["id"]:
                raise ValueError("screened audio changed: " + str(path))
            groups.setdefault(item["group"], []).append(
                dict(item, id=checksum(path), pcm_digest=item["id"])
            )
            if limit and len(groups) >= limit:
                break
        return dict(split_groups(groups, seed, split, fraction, corpus, audit["excluded"]),
                    source_audit=digest(audit))
    paths = sorted(
        p
        for p in root.rglob("*")
        if p.is_file() and p.suffix.lower() in EXTENSIONS and not p.name.startswith(".")
    )
    random.Random(seed).shuffle(paths)
    excluded = []
    seen = set()
    groups = {}
    for path in paths:
        try:
            checksum_id = checksum(path)
            if checksum_id in seen:
                excluded.append([str(path), "duplicate"])
                continue
            duration = float(
                run(
                    ffprobe,
                    "-v",
                    "error",
                    "-select_streams",
                    "a:0",
                    "-show_entries",
                    "format=duration",
                    "-of",
                    "csv=p=0",
                    path,
                ).stdout.strip()
            )
            samples = int(duration * RATE)
            if samples <= 0:
                raise ValueError("empty")
        except (RuntimeError, ValueError, OSError) as exc:
            excluded.append([str(path), str(exc)])
            continue
        seen.add(checksum_id)
        # Keep whole speakers (including their source videos) together.
        group = (
            next(
                (x for x in path.parts if x.startswith("id") and x[2:].isdigit()),
                path.parent.parent.name,
            )
            if corpus == "speech"
            else checksum_id
        )
        groups.setdefault(group, []).append(
            dict(path=str(path), id=checksum_id, samples=samples, group=group)
        )
        if limit and len(seen) >= limit:
            break
    return split_groups(groups, seed, split, fraction, corpus, excluded)


def split_groups(groups, seed, split, fraction, corpus, excluded):
    """Assign whole source families to both the split and index partition."""
    keys = sorted(groups, key=lambda g: digest([seed, g]))
    boundary = len(keys) // 2
    selected = keys[:boundary] if split == "dev" else keys[boundary:]
    if len(selected) < 2:
        raise ValueError("Need at least two independent groups in this split")
    count = max(1, min(len(selected) - 1, round(len(selected) * fraction)))
    records = [
        dict(record, indexed=i < count)
        for i, k in enumerate(selected)
        for record in groups[k]
    ]
    return dict(
        records=records,
        excluded=excluded,
        seed=seed,
        split=split,
        corpus=corpus,
        index_fraction=fraction,
    )


def excerpts(manifest, durations):
    for record in manifest["records"]:
        for duration in durations:
            available = record["samples"] - duration * RATE
            if available < 0:
                continue
            guard = min(RATE, available // 2)
            start = random.Random(
                digest([manifest["seed"], record["id"], duration])
            ).randint(guard, available - guard)
            yield dict(record, duration=duration, start=start, guard=guard)

"""Supplemental 20-second open-set checks against the frozen music pilot index."""

import argparse
import collections
import json
import math
import os
from pathlib import Path
import random
import shutil
import tempfile

from .corpus import RATE, checksum, digest, excerpts, run, save, scan
from .metrics import classify
from .transforms import generate


def upper95(k, n):
    """Exact one-sided Clopper-Pearson upper bound under independent trials."""
    if k == n:
        return 1.0
    low, high = 0.0, 1.0
    for _ in range(60):
        p = (low + high) / 2
        cdf = sum(math.comb(n, x) * p**x * (1 - p) ** (n - x) for x in range(k + 1))
        if cdf > 0.05:
            low = p
        else:
            high = p
    return high


def sample(folder, manifest, conditions):
    seed = manifest["seed"]
    # Reconstruct both halves to exclude all 100 original sources, even the
    # development half that is absent from the blind manifest.
    args = folder, 100, seed, "ffprobe"
    if scan(*args, "blind", 0.8, "music") != manifest:
        raise ValueError("pilot selection changed")
    development = scan(*args, "dev", 0.8, "music")
    old = manifest["records"] + development["records"]
    blocked = {r["id"] for r in old}
    if len(blocked) != 100:
        raise ValueError("unexpected pilot size")
    paths = sorted(
        p for p in folder.rglob("*.au") if not p.name.startswith(".") and p.is_file()
    )
    pilot_paths = {r["path"] for r in old}
    remaining = [p for p in paths if str(p) not in pilot_paths]
    rng = random.Random(seed)
    rng.shuffle(remaining)
    plan = [conditions[i % len(conditions)] for i in range(320)]
    rng.shuffle(plan)
    seen = blocked.copy()
    selected, excluded = [], []
    for path in remaining:
        key = checksum(path)
        if key in seen:
            excluded.append([str(path), "duplicate"])
            continue
        seen.add(key)
        seconds = float(
            run(
                "ffprobe",
                "-v",
                "error",
                "-select_streams",
                "a:0",
                "-show_entries",
                "format=duration",
                "-of",
                "csv=p=0",
                path,
            ).stdout
        )
        samples = int(seconds * RATE)
        if samples < 20 * RATE:
            excluded.append([str(path), "short"])
            continue
        selected.append(
            dict(path=str(path), id=key, indexed=False, samples=samples, group=key)
        )
        if len(selected) == len(plan):
            break
    if len(selected) != len(plan):
        raise ValueError("insufficient sources")
    records = dict(seed=seed, records=selected)
    queries = [dict(q, **v) for q, v in zip(excerpts(records, [20]), plan, strict=True)]
    return dict(
        seed=seed,
        blocked=sorted(blocked),
        available=len(remaining),
        excluded=excluded,
        queries=queries,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pilot", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--binary", type=Path, required=True)
    args = parser.parse_args()
    src, dest = args.pilot.resolve(), args.output.resolve()

    def read(name):
        return json.loads((src / (name + ".json")).read_text())

    m, p, v, profiles = map(read, ["manifest", "parameters", "versions", "profiles"])
    if (
        digest(m) != p["manifest"]
        or digest(v) != p["generator"]
        or checksum(args.binary) != profiles["binary"]
    ):
        raise ValueError("manifest or binary changed")
    if profiles["thresholds"] or list(profiles["configs"]) != ["robust"]:
        raise ValueError("expected pilot robust preset with built-in cutoff")
    if [run(tool, "-version").stdout for tool in (v["ffmpeg"], v["transform"])] != v[
        "builds"
    ]:
        raise ValueError("transformation tools changed")
    folder = Path(m["records"][0]["path"]).parents[1]
    repo = Path(__file__).resolve().parents[3]
    if any(base == dest or base in dest.parents for base in (src, folder, repo)):
        raise ValueError("use a separate scratch folder")
    dest.mkdir(parents=True, exist_ok=True)
    home = dest / "home"
    original = src / "indexes/robust/.olaf"
    cfg = home / ".olaf"
    if not cfg.exists():
        shutil.copytree(original, cfg, ignore=shutil.ignore_patterns("lock.mdb"))
    scratch = home / "tmp"
    scratch.mkdir(exist_ok=True)
    env = dict(
        os.environ,
        HOME=str(home),
        TMPDIR=str(scratch),
        TEMP=str(scratch),
        TMP=str(scratch),
    )
    config = run(args.binary, "config", env=env)
    frozen_config = read("indexing")["robust"]["configuration"]
    if config.stdout + config.stderr != frozen_config.replace(
        str(original.parent), str(home)
    ):
        raise ValueError("configuration changed")
    index_hash = checksum(original / "db/data.mdb")
    if checksum(cfg / "db/data.mdb") != index_hash:
        raise ValueError("index changed")
    settings = dict(
        index=index_hash,
        binary=profiles["binary"],
        pilot=p["manifest"],
        generator=checksum(Path(__file__).with_name("transforms.py")),
        tools=p["generator"],
        config=checksum(cfg / "olaf_config.json"),
    )
    manifest = dest / "selection.json"
    if manifest.exists():
        data = json.loads(manifest.read_text())
        if data["settings"] != settings:
            raise ValueError("experiment changed")
    else:
        data = dict(settings=settings, **sample(folder, m, p["distortions"]))
        save(manifest, data)
    print("Selection frozen", checksum(manifest), flush=True)
    rows = []
    for i, q in enumerate(data["queries"], 1):
        output = dest / (digest(q) + ".json")
        if checksum(q["path"]) != q["id"]:
            raise ValueError("source changed")
        if not output.exists():
            with tempfile.TemporaryDirectory(dir=scratch) as td:
                wav = Path(td) / "query.wav"
                count = generate(q, wav, v["ffmpeg"], v["transform"], m["seed"])
                result = json.loads(
                    run(args.binary, "query", "--format", "json", wav, env=env).stdout
                )
                if result["query_duration_seconds"] <= 0:
                    raise ValueError("empty query")
                save(
                    output,
                    dict(
                        id=q["id"],
                        kind=q["kind"],
                        strength=q["strength"],
                        samples=count,
                        sha256=checksum(wav),
                        **classify(q, result["matches"], 0),
                    ),
                )
        row = json.loads(output.read_text())
        if any(row[key] != q[key] for key in ("id", "kind", "strength")) or row[
            "outcome"
        ] not in ("fp", "tn"):
            raise ValueError(f"invalid checkpoint {output}")
        rows.append(row)
        if i % 40 == 0:
            print("Completed", i, flush=True)
    if (
        checksum(cfg / "db/data.mdb") != index_hash
        or checksum(args.binary) != settings["binary"]
    ):
        raise ValueError("binary or index changed")
    if (
        len(rows) != 320
        or len({r["id"] for r in rows}.difference(data["blocked"])) != 320
    ):
        raise ValueError("invalid source selection")
    groups = collections.defaultdict(collections.Counter)
    for row in rows:
        groups[f"{row['kind']} {row['strength']}"][row["outcome"]] += 1
    fp = sum(r["outcome"] == "fp" for r in rows)
    stats = dict(
        n=len(rows),
        fp=fp,
        fpir=fp / len(rows),
        upper95=upper95(fp, len(rows)),
        groups=groups,
    )
    save(dest / "summary.json", stats)
    print(json.dumps(stats, indent=2))


if __name__ == "__main__":
    main()

"""One query at a time across isolated indexes, checkpointing each result."""

import argparse
import json
import math
import os
import shutil
import sqlite3
import time
from pathlib import Path
from .corpus import run, save, checksum, digest, scan, excerpts, RATE
from .transforms import variants, cached, trim_cache
from .metrics import classify


def args():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", nargs="?", type=Path)
    p.add_argument("--work-dir", type=Path, required=True)
    p.add_argument("--manifest", type=Path)
    p.add_argument("--cache-dir", type=Path)
    p.add_argument("--cache-size-gb", type=float, default=2)
    p.add_argument("--physical-captures", type=Path)
    p.add_argument(
        "--binary",
        type=Path,
        default=Path(__file__).resolve().parents[3] / "zig-out/bin/olaf",
    )
    p.add_argument("--threads", type=int, default=1)
    p.add_argument("--seed", type=int, default=42)
    p.add_argument("--index-fraction", type=float, default=0.8)
    p.add_argument("--split", choices=["dev", "blind"], default="dev")
    p.add_argument("--corpus", choices=["music", "speech", "long"], default="music")
    p.add_argument("--max-recordings", type=int)
    p.add_argument("--distortions", default="primary")
    p.add_argument("--durations", default="10,20,30")
    p.add_argument("--strategies", default="olaf-lite,olaf")
    p.add_argument("--thresholds", type=json.loads, default={})
    p.add_argument(
        "--robust-peak-power",
        type=float,
        help="Override min_event_point_magnitude only for robust",
    )
    p.add_argument("--robust-lookup", choices=["broad", "anchor_window", "exact_geometry", "ratio_window", "adaptive", "bounded"],
                   help="Override the robust preset's retrieval policy")
    p.add_argument("--ffmpeg", default="ffmpeg")
    p.add_argument("--ffprobe", default="ffprobe")
    p.add_argument(
        "--transform-ffmpeg",
        default="/usr/local/bin/ffmpeg"
        if Path("/usr/local/bin/ffmpeg").exists()
        else "ffmpeg",
    )
    p.add_argument("--diagnostic-candidates", action="store_true")
    p.add_argument("--resume", action="store_true")
    phase = p.add_mutually_exclusive_group()
    for flag in ["generate", "evaluate", "report"]:
        phase.add_argument("--" + flag + "-only", action="store_true")
    a = p.parse_args()
    if not 0 < a.index_fraction < 1 or a.threads < 1 or a.cache_size_gb <= 0:
        p.error("Invalid budget, threads or split fraction")
    if a.robust_peak_power is not None and (
        not math.isfinite(a.robust_peak_power)
        or a.robust_peak_power < 0
        or "robust" not in a.strategies.split(",")
    ):
        p.error("--robust-peak-power requires robust and a finite nonnegative value")
    if a.robust_lookup and "robust" not in a.strategies.split(","):
        p.error("--robust-lookup requires the robust strategy")
    return a


def settings(name, diagnostic, robust_peak_power=None, robust_lookup=None):
    opts = {"diagnostic_candidates": True} if diagnostic else {}
    if name == "robust" and robust_lookup is not None:
        opts["robust_lookup"] = robust_lookup
    if name == "robust" and robust_peak_power is not None:
        opts["min_event_point_magnitude"] = robust_peak_power
    if name in ("olaf", "olaf-lite"):
        return {**opts, "number_of_eps_per_fp": 2 if name == "olaf-lite" else 3}
    if name not in ("gabor-pair", "gabor-triplet", "robust"):
        raise ValueError("unknown strategy " + name)
    return dict(opts, preset=name)


def index(a, manifest, name):
    home = a.work_dir / "indexes" / name
    cfg = home / ".olaf"
    cfg.mkdir(parents=True, exist_ok=True)
    config_values = settings(name, a.diagnostic_candidates, a.robust_peak_power, a.robust_lookup)
    if any(Path(r["path"]).suffix.lower() == ".au" for r in manifest["records"]):
        from .corpus import EXTENSIONS
        config_values["allowed_audio_file_extensions"] = sorted(EXTENSIONS)
    save(cfg / "olaf_config.json", config_values)
    scratch = home / "tmp"
    scratch.mkdir(exist_ok=True)
    env = dict(
        os.environ,
        HOME=str(home),
        TMPDIR=str(scratch),
        TEMP=str(scratch),
        TMP=str(scratch),
    )
    config = run(a.binary, "config", env=env)
    if "preset" in config_values and "unknown" in config.stderr.lower():
        raise ValueError("binary lacks requested preset support")
    sources = [r for r in manifest["records"] if r["indexed"]]
    logged = home / "store.json"
    stats = json.loads(logged.read_text()) if logged.exists() else {}
    ids = {}
    for i in range(0, len(sources), 32):
        if shutil.disk_usage(home).free < 256 * 1024**2:
            raise OSError("low disk space for index")
        batch = sources[i : i + 32]
        pairs = [s for r in batch for s in (r["path"], r["id"])]
        proc = run(
            a.binary,
            "store",
            "--threads",
            str(a.threads),
            "--format",
            "json",
            "--with-ids",
            *pairs,
            env=env,
        )
        rows = [
            json.loads(line)
            for line in proc.stderr.splitlines()
            if line.startswith("{")
        ]
        if {r["audio_identifier"] for r in rows} != {r["id"] for r in batch}:
            raise RuntimeError("incomplete index " + proc.stderr[-1024:])
        for r in rows:
            key = r["audio_identifier"]
            if ids.setdefault(r["internal_id"], key) != key:
                raise ValueError("Olaf recording ID collision")
            if r["action"] == "store":
                if r["audio_seconds"] <= 0:
                    raise ValueError("empty reference " + key)
                stats[key] = r
        save(logged, stats)
    return env, dict(
        configuration=config.stdout + config.stderr,
        bytes=sum(p.stat().st_size for p in cfg.rglob("data.mdb")),
        indexed=len(sources),
        fingerprints=sum(r["fingerprints"] for r in stats.values()),
        audio_seconds=sum(r["audio_seconds"] for r in stats.values()),
        cpu_seconds=sum(r["cpu_seconds"] for r in stats.values()),
    )


def queries(manifest, durations, variants, captures):
    for excerpt in excerpts(manifest, durations):
        for v in variants:
            yield dict(excerpt, **v)
    by_id = {r["id"]: r for r in manifest["records"]}
    for c in captures:
        r = by_id[c["reference_id"]]
        if c.get("indexed", r["indexed"]) != r["indexed"]:
            raise ValueError("physical capture and manifest disagree about the index")
        # Keep each physical transformation separate in CSV and ROC groups.
        label = c.get("environment", "unknown")
        if "effect" in c:
            label += f" / {c['effect']} a={c['time_factor']:g} p={c['pitch_factor']:g}"
            if "strength" in c:
                label += f" ({c['strength']})"
        yield dict(
            r,
            kind="physical",
            strength=label,
            start=round(c["reference_start"] * RATE),
            duration=c.get("duration", 0),
            capture=c,
            a=c["time_factor"],
            p=c["pitch_factor"],
        )


def versions(a, distortions):
    ff = shutil.which(a.ffmpeg)
    rb = shutil.which(a.transform_ffmpeg)
    if not ff:
        raise ValueError("ffmpeg not found")
    needs_rb = any(
        q["a"] != 1 or q["p"] != 1
        for q in distortions
        if not q["kind"].startswith("speed")
    )
    if needs_rb and (
        not rb or "rubberband" not in run(rb, "-hide_banner", "-filters").stdout
    ):
        raise ValueError("select --transform-ffmpeg with the rubberband filter")
    return dict(
        generator=checksum(Path(__file__).with_name("transforms.py")),
        ffmpeg=ff,
        transform=rb,
        builds=[run(tool, "-version").stdout for tool in (ff, rb) if tool],
    )


def main():
    a = args()
    root = a.work_dir = a.work_dir.resolve()
    repo = Path(__file__).resolve().parents[3]
    cache = (a.cache_dir or root / "cache").resolve() / "olaf-queries"
    for path in (root, cache):
        if (
            path == repo
            or repo in path.parents
            or (
                a.folder
                and (path == a.folder.resolve() or a.folder.resolve() in path.parents)
            )
        ):
            raise ValueError("use scratch outside the repository and corpus")
    db_path = root / "results.sqlite"
    if a.report_only:
        from .report import report

        if not db_path.exists():
            raise ValueError("no results to report")
        with sqlite3.connect(db_path) as db:
            report(root, db)
        return
    root.mkdir(exist_ok=True, parents=True)
    cache.mkdir(exist_ok=True, parents=True)
    durations = [int(item) for item in a.durations.split(",")]
    if min(durations) <= 0:
        raise ValueError("durations must be positive")
    strategies = a.strategies.split(",")
    configs = {
        name: settings(name, a.diagnostic_candidates, a.robust_peak_power, a.robust_lookup)
        for name in strategies
    }
    distortions = list(variants(a.distortions))
    tools = versions(a, distortions)
    filepath = root / "manifest.json"
    if filepath.exists() and not (a.resume or a.evaluate_only):
        raise ValueError("use --resume or a new scratch directory")
    if a.manifest or filepath.exists():
        manifest = json.loads((a.manifest or filepath).read_text())
        for record in manifest["records"]:
            if checksum(record["path"]) != record["id"]:
                raise ValueError("source changed " + record["path"])
    else:
        if not a.folder:
            raise ValueError("provide a folder or --manifest")
        manifest = scan(
            a.folder.resolve(),
            a.max_recordings,
            a.seed,
            a.ffprobe,
            a.split,
            a.index_fraction,
            a.corpus,
        )
    captures = (
        json.loads(a.physical_captures.read_text()) if a.physical_captures else []
    )
    for c in captures:
        c["query"] = str((a.physical_captures.parent / c["query"]).resolve())
        c["digest"] = checksum(c["query"])
        if c.get("sha256", c["digest"]) != c["digest"]:
            raise ValueError("physical recording changed " + c["query"])
    parameters = dict(
        durations=durations,
        distortions=distortions,
        captures=captures,
        manifest=digest(manifest),
        generator=digest(tools),
    )
    parameters = json.loads(json.dumps(parameters))
    saved = root / "parameters.json"
    if saved.exists() and json.loads(saved.read_text()) != parameters:
        raise ValueError("experiment changed, use a fresh --work-dir")
    save(filepath, manifest)
    save(saved, parameters)
    save(root / "versions.json", tools)
    projected = sum(
        d * RATE * 2 * len(manifest["records"]) / v["a"]
        for d in durations
        for v in distortions
    )
    budget = int(a.cache_size_gb * 1024**3)
    print(
        f"Estimated query PCM {projected / 1024**3:.3f} GiB, cache budget {a.cache_size_gb} GiB"
    )
    if a.generate_only and projected > budget:
        raise ValueError("generate-only requires space for the entire query set")
    if not (root / "calibration.json").exists():
        from .calibration import calibrate

        save(root / "calibration.json", calibrate(tools, distortions, root))
    environments = {}
    if not a.generate_only:
        profile_path = root / "profiles.json"
        profiles = dict(
            binary=checksum(a.binary), configs=configs, thresholds=a.thresholds,
            localization_ms=64, robust_min_support=6, robust_default_score=0.05
        )
        if profile_path.exists() and profiles != json.loads(profile_path.read_text()):
            raise ValueError(
                "binary, strategies or thresholds changed, use a fresh --work-dir"
            )
        save(profile_path, profiles)
        perf = {}
        for name in configs:
            environments[name], perf[name] = index(a, manifest, name)
        save(root / "indexing.json", perf)
    db = sqlite3.connect(db_path)
    db.execute(
        "CREATE TABLE IF NOT EXISTS results (key TEXT PRIMARY KEY, payload TEXT)"
    )
    failures = 0
    for q in queries(manifest, durations, distortions, captures):
        key = digest(q)
        pending = {
            name: env
            for name, env in environments.items()
            if not db.execute(
                "SELECT 1 FROM results WHERE key=? AND json_extract(payload,'$.failure') IS NULL",
                (key + name,),
            ).fetchone()
        }
        if not pending and not a.generate_only:
            continue
        try:
            if "capture" in q:
                path = q["capture"]["query"]
                info = {"sha256": q["capture"]["digest"]}
            else:
                path, info = cached(q, cache, tools, manifest["seed"], a.evaluate_only)
        except (RuntimeError, ValueError, OSError) as exc:
            if a.generate_only:
                raise
            error = str(exc)
            path = None
        for name, env in pending.items():
            row = dict(q, strategy=name, query_id=key)
            try:
                if path is None:
                    raise ValueError(error)
                start = time.monotonic()
                result = json.loads(
                    run(a.binary, "query", "--format", "json", path, env=env).stdout
                )
                latency = (time.monotonic() - start) * 1000
                if result["query_duration_seconds"] <= 0:
                    raise ValueError("empty query")
                row.update(
                    info,
                    latency_ms=latency,
                    fingerprints=result["query_fingerprints"],
                    query_seconds=result["query_duration_seconds"],
                    **classify(q, result["matches"],
                               a.thresholds.get(name, 0.05 if name == "robust" else 0),
                               minimum_support=6 if name == "robust" else 1),
                )
            except (RuntimeError, ValueError, OSError, KeyError) as exc:
                failures += 1
                row["failure"] = str(exc)
            with db:
                db.execute(
                    "INSERT OR REPLACE INTO results VALUES (?,?)",
                    (key + name, json.dumps(row, allow_nan=False)),
                )
        trim_cache(cache, budget)
    if not a.generate_only:
        from .report import report

        report(root, db)
    db.close()
    if failures:
        raise SystemExit(f"{failures} errors, see failures.csv")

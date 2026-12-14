"""Freeze and run the paired 5k/7.5k blind validation. See README.md."""

import argparse
import hashlib
import json
import os
import shutil
import sys
import time
import wave
from collections import defaultdict
from pathlib import Path

from . import calibration, metrics, runner, source_groups, transforms
from .corpus import RATE, checksum, digest, excerpts, run, save

STAGES = (5000, 7500)
POSITIVES, NEGATIVES = 100, 1000
SEED = 42
CONFIG = dict(json.loads(Path(__file__).with_name("rc.json").read_text()),
              diagnostic_candidates=True, skip_duplicates=True)
EFFECTS = list(transforms.variants("endpoints"))
DURATIONS = (10, 20, 30)
SAMPLES = 40 * RATE


def read(path):
    return json.loads(path.read_text())


def selection_digest(plan):
    """Pin ordered PCM identities and query recipes independently of mount paths."""
    def portable(rows):
        return [{k:v for k,v in row.items() if k != "path"} for row in rows]
    return dict(config=digest(CONFIG), stages=plan["stages"], seed=plan["seed"],
                records=digest(portable(plan["records"])), queries=digest(portable(plan["queries"])),
                record_count=len(plan["records"]), query_count=len(plan["queries"]),
                gates=plan["gates"], localization_ms=plan["localization_ms"])


def verified_selection(pool, audit, lock):
    """Require the reserved material to survive the complete prior-source audit."""
    plan = manifest(pool)
    if selection_digest(plan) != lock:
        raise ValueError("RC selection or profile changed")
    if (audit.get("policy") == "exclude-all-candidate-edges" or
            audit["identity"] != pool["identity"] or not audit.get("prior")
            or audit["prior"] == pool["prior"]):
        raise ValueError("require the expanded prior-source audit")
    eligible = {r["id"]:r for r in audit["records"]}
    families = set()
    for r in plan["records"]:
        actual = eligible.get(r["id"])
        if not actual or actual["samples"] != SAMPLES or actual["group"] in families:
            raise ValueError("reserved source excluded or linked, no automatic substitutions")
        families.add(actual["group"])
        r["path"] = actual["path"]
    for q in plan["queries"]:
        q["path"] = eligible[q["id"]]["path"]
    plan["prior"], plan["audit"] = audit["prior"], digest(audit)
    return plan


def manifest(audit):
    if audit["identity"]["seconds"] != 40 or not audit.get("prior"):
        raise ValueError("require 40-second screening with prior material quarantined")
    families = {}
    seen = {}
    for r in sorted(audit["records"], key=lambda r: (r["id"], r["path"])):
        if (r["samples"] != SAMPLES or not Path(r["path"]).is_absolute() or
                len(r["id"]) != 64 or any(c not in "0123456789abcdef" for c in r["id"])):
            raise ValueError("invalid screened record")
        for key in (r["id"], r["path"]):
            if seen.setdefault(key, r["group"]) != r["group"]:
                raise ValueError("source belongs to multiple families")
        families.setdefault(r["group"], r)
    n = STAGES[-1]
    total = n * 5 // 4
    if len(families) < total:
        raise ValueError(f"need {total} eligible families, got {len(families)}")
    selected = sorted(families, key=lambda g: digest([SEED, g]))[:total]
    records = [dict(families[g], indexed=i < n) for i, g in enumerate(selected)]
    # Select positives independently of their insertion position in the first index.
    positives = sorted(records[:STAGES[0]], key=lambda r: digest([SEED, "positive", r["group"]]))
    queries = []
    for i, r in enumerate(positives[:POSITIVES] + records[n:n + NEGATIVES]):
        cuts = excerpts(dict(seed=SEED, records=[r]), DURATIONS)
        cells = [dict(cut, **v) for cut in cuts for v in EFFECTS]
        queries.extend(cells if r["indexed"] else [cells[(i - POSITIVES) % len(cells)]])
    return dict(seed=SEED, stages=list(STAGES), records=records, queries=queries,
                audit=digest(audit), prior=audit["prior"], localization_ms=64,
                gates=dict(original=99, short=80, long=90, fpir=1))


def environment(root, ffmpeg):
    tmp = str(root / "tmp")
    return dict(os.environ, HOME=str(root), TMPDIR=tmp, TEMP=tmp, TMP=tmp,
                PATH=str(Path(ffmpeg).parent) + os.pathsep + os.environ["PATH"])


def check_settings(resolved, expected):
    """Reject silent preset drift, including binaries predating the RC knobs."""
    actual = {}
    for line in resolved.splitlines():
        name, sep, value = line.strip().partition(": ")
        if sep and name in expected:
            if name in actual:
                raise ValueError(f"duplicate resolved setting {name}")
            actual[name] = value
    for name, value in expected.items():
        raw = actual.get(name)
        if raw is None:
            raise ValueError(f"missing resolved setting {name}")
        if isinstance(value, str):
            found = raw
        else:
            found = json.loads(raw)
        if found != value or isinstance(found, bool) != isinstance(value, bool):
            raise ValueError(f"expected {name}={value}, got {raw}")


def identity(root, groups, tools):
    binary = root / "olaf"
    env = environment(root, tools["ffmpeg"])
    if shutil.which("ffmpeg", path=env["PATH"]) != tools["ffmpeg"]:
        raise ValueError("select an executable named ffmpeg for Olaf")
    config = run(binary, "config", env=env)
    resolved = config.stdout + config.stderr
    if "unknown" in resolved.lower() or "preset: robust" not in resolved:
        raise ValueError("unsupported Olaf configuration")
    check_settings(resolved, CONFIG)
    return dict(groups=str(groups), audit_sha256=checksum(groups), binary=checksum(binary),
                manifest=checksum(root / "manifest.json"), tools=tools,
                config=checksum(root / ".olaf/olaf_config.json"), resolved=resolved,
                calibration=checksum(root / "calibration.json"),
                scripts={name: checksum(Path(__file__).with_name(name + ".py"))
                         for name in ("release", "corpus", "metrics", "runner", "source_groups",
                                      "calibration", "transforms")},
                executables={p: checksum(p) for p in (tools["ffmpeg"], tools["transform"])})


def freeze(a):
    root, groups = a.work_dir, a.groups.resolve()
    if not a.development_complete:
        raise ValueError("explicit --development-complete required")
    if root.is_relative_to(Path(__file__).resolve().parents[3]) or (root.exists() and any(root.iterdir())):
        raise ValueError("use empty private scratch outside the repository")
    audit = read(groups)
    plan = verified_selection(read(a.pool), audit, read(Path(__file__).with_name("rc-lock.json")))
    a.ffmpeg, a.transform_ffmpeg = map(os.path.abspath, (
        shutil.which(a.ffmpeg) or a.ffmpeg, shutil.which(a.transform_ffmpeg) or a.transform_ffmpeg))
    tools = runner.versions(a, EFFECTS)
    if audit["identity"]["ffmpeg"] != tools["builds"][0].splitlines()[0]:
        raise ValueError("screen and freeze with the same FFmpeg")
    root.mkdir(exist_ok=True, parents=True)
    for name in (".olaf", "tmp", "queries"):
        (root / name).mkdir()
    shutil.copy2(a.binary, root / "olaf")
    save(root / "manifest.json", plan)
    save(root / ".olaf/olaf_config.json", CONFIG)
    save(root / "calibration.json", calibration.calibrate(tools, EFFECTS, root))
    frozen = identity(root, groups, tools)
    save(root / "freeze.json", dict(identity=frozen, sha256=digest(frozen)))
    print("Freeze SHA-256", digest(frozen), flush=True)


def checked(root):
    frozen = read(root / "freeze.json")
    original = frozen["identity"]
    if digest(original) != frozen["sha256"] or checksum(root / "olaf") != original["binary"]:
        raise ValueError("freeze or binary changed")
    tools = runner.versions(argparse.Namespace(ffmpeg=original["tools"]["ffmpeg"],
                            transform_ffmpeg=original["tools"]["transform"]), EFFECTS)
    if identity(root, Path(original["groups"]), tools) != original:
        raise ValueError("frozen inputs changed")
    plan = read(root / "manifest.json")
    if selection_digest(plan) != read(Path(__file__).with_name("rc-lock.json")):
        raise ValueError("RC selection or profile changed")
    return plan, tools, frozen["sha256"]


def clip(root, r, ffmpeg):
    raw = source_groups.decode(r["path"], 40, ffmpeg)
    if hashlib.sha256(raw).hexdigest() != r["id"]:
        raise ValueError("screened audio changed " + r["path"])
    path = root / "tmp" / (r["id"] + ".wav")
    with wave.open(str(path), "wb") as stream:
        stream.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        stream.writeframes(raw)
    return path


def prepare(root, plan, tools):
    """Seal each generated WAV before running either stage. Reuse the same bytes."""
    folder = root / "queries"
    previous = None
    prepared = {}
    for q in plan["queries"]:
        key = digest(q)
        path = folder / (key + ".wav")
        meta = path.with_suffix(".json")
        if not meta.exists():
            if shutil.disk_usage(root).free < 256 * 1024**2:
                raise OSError("low scratch space")
            if previous is None or previous.stem != q["id"]:
                if previous:
                    previous.unlink()
                previous = clip(root, q, tools["ffmpeg"])
            path.unlink(missing_ok=True)
            n = transforms.generate(dict(q, path=str(previous)), path, tools["ffmpeg"],
                                    tools["transform"], SEED)
            save(meta, dict(samples=n, sha256=checksum(path)))
        info = read(meta)
        if checksum(path) != info["sha256"] or transforms.frames(path) != info["samples"]:
            raise ValueError("query changed " + key)
        prepared[key] = info
    if previous:
        previous.unlink()
    return prepared


def store(root, batch, env, ffmpeg):
    paths = [clip(root, r, ffmpeg) for r in batch]
    pairs = [item for path in paths for item in (path, path.stem)]
    proc = run(root / "olaf", "store", "--threads", "1", "--format", "json",
               "--with-ids", *pairs, env=env)
    rows = [json.loads(line) for line in proc.stderr.splitlines() if line.startswith("{")]
    if sorted(r["audio_identifier"] for r in rows) != sorted(r["id"] for r in batch):
        raise RuntimeError("incomplete store")
    for row in rows:
        # A crash can leave committed records in the last uncheckpointed batch.
        if row["action"] != "skip" and (row["action"] != "store" or row["audio_seconds"] != 40):
            raise RuntimeError(row)
    for path in paths:
        path.unlink()
    return rows


def query(root, env, q, info):
    key = digest(q)
    path = root / "queries" / (key + ".wav")
    if checksum(path) != info["sha256"]:
        raise ValueError("query changed " + key)
    start = time.monotonic()
    result = json.loads(run(root / "olaf", "query", "--format", "json", path, env=env).stdout)
    latency = 1000 * (time.monotonic() - start)
    if abs(result["query_duration_seconds"] - info["samples"] / RATE) > .1:
        raise ValueError("incomplete query")
    return dict(q, sha256=info["sha256"], query_samples=info["samples"], latency_ms=latency, **metrics.classify(
        q, result["matches"], CONFIG["min_score"], CONFIG["min_match_count"]))


def evaluate(plan, rows):
    if len(rows) != len(plan["queries"]) or any("failure" in r for r in rows):
        raise ValueError("incomplete stage")
    totals, roc = metrics.summarize(rows)
    gates = plan["gates"]
    passed = (totals["fpir"] <= gates["fpir"] / 100 and
              not totals["counts"].get("mislocalized") and
              totals["negative_groups"] == NEGATIVES and totals["positive_groups"] == POSITIVES)
    cells = defaultdict(list)
    for r in rows:
        cells[f'{r["duration"]}/{r["kind"]}/{r["strength"]}'].append(r)
    breakdown = {}
    for label, subset in cells.items():
        cell, _ = metrics.summarize(subset)
        q = subset[0]
        target = gates["original" if q["kind"] == "original" else "short"
                       if q["duration"] == 10 else "long"]
        cell.update(target_pct=target, passed=cell["positive"] == POSITIVES and
                    cell["counts"].get("tp", 0) * 100 >= target * POSITIVES)
        passed &= cell["passed"]
        breakdown[label] = cell
    return dict(passed=passed and len(cells) == 27, overall=totals, cells=breakdown,
                dir_ci=metrics.bootstrap(rows, True), fpir_ci=metrics.bootstrap(rows, False),
                roc=roc)


def execute(root):
    plan, tools, freeze_id = checked(root)
    env = environment(root, tools["ffmpeg"])
    db = root / ".olaf/db/data.mdb"
    checkpoint = root / "state.json"
    if not checkpoint.exists() and db.exists():
        raise ValueError("untracked index")
    prepared = prepare(root, plan, tools)
    if not checkpoint.exists():
        save(checkpoint, dict(freeze=freeze_id, cache=digest(prepared), count=0, completed=[]))
    state = read(checkpoint)
    if state["freeze"] != freeze_id or state["cache"] != digest(prepared):
        raise ValueError("checkpoint or query set changed")
    if state["count"] and not db.exists():
        raise ValueError("missing index")
    ids = set()
    for goal in plan["stages"]:
        for i in range(len(ids), goal, 32):
            batch = plan["records"][i:min(i + 32, goal)]
            log = root / f"store-{i}.json"
            if i >= state["count"]:
                if shutil.disk_usage(root).free < 256 * 1024**2:
                    raise OSError("low scratch space")
                save(log, store(root, batch, env, tools["ffmpeg"]))
                state["count"] += len(batch)
                save(checkpoint, state)
                print("indexed", state["count"], flush=True)
            ids.update(row["internal_id"] for row in read(log))
            if len(ids) != i + len(batch):
                raise ValueError("Olaf identifier collision")
        stage = root / f"stage-{goal}"
        if goal in state["completed"]:
            if checksum(stage / "summary.json") != state[str(goal)]:
                raise ValueError("completed stage summary changed")
            continue
        stage.mkdir(exist_ok=True)
        seal = stage / "index.json"
        snapshot = dict(freeze=freeze_id, recordings=goal, sha256=checksum(db), bytes=db.stat().st_size)
        if seal.exists() and read(seal) != snapshot:
            raise ValueError("index changed during querying")
        save(seal, snapshot)
        rows = []
        for i, q in enumerate(plan["queries"]):
            dest = stage / (digest(q) + ".json")
            if not dest.exists():
                try:
                    save(dest, query(root, env, q, prepared[digest(q)]))
                except Exception as exc:
                    with (stage / "errors.jsonl").open("a") as log:
                        print(json.dumps(dict(query=digest(q), error=str(exc))), file=log)
                    raise
            row = read(dest)
            if row["sha256"] != prepared[digest(q)]["sha256"] or any(row[k] != v for k, v in q.items()):
                raise ValueError("mismatched result")
            rows.append(row)
            if (i + 1) % 100 == 0:
                print(goal, i + 1, "queries", flush=True)
        if checksum(db) != snapshot["sha256"]:
            raise ValueError("index mutated during querying")
        save(stage / "summary.json", evaluate(plan, rows))
        state[str(goal)] = checksum(stage / "summary.json")
        state["completed"].append(goal)
        save(checkpoint, state)
    stages = {str(n): read(root / f"stage-{n}/summary.json")["passed"] for n in plan["stages"]}
    result = dict(freeze=freeze_id, stages=stages, passed=all(stages.values()))
    save(root / "release.json", result)
    print(json.dumps(result))
    return result["passed"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    f = commands.add_parser("freeze")
    f.add_argument("--groups", type=Path, required=True)
    f.add_argument("--pool", type=Path, required=True, help="reserved isolated.json from rc_pool")
    f.add_argument("--binary", type=Path, required=True)
    f.add_argument("--ffmpeg", default="ffmpeg")
    f.add_argument("--transform-ffmpeg", default="ffmpeg")
    f.add_argument("--development-complete", action="store_true")
    for command in (f, commands.add_parser("run")):
        command.add_argument("--work-dir", type=Path, required=True)
    a = parser.parse_args()
    a.work_dir = a.work_dir.resolve()
    if a.action == "freeze":
        freeze(a)
    elif not execute(a.work_dir):
        sys.exit("release gates failed")


if __name__ == "__main__":
    main()

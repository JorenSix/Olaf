"""Resumable Linux scaling trial. Run in a dedicated empty scratch directory."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import hashlib
import json
import os
import random
import shutil
import subprocess as sp
import sys
import time
import wave

POINTS = (100, 500, 1000, 2000, 3000, 4000, 5000)
RATE = 16000
FRAMES = RATE * 240
SEED = 42


def save(path, data):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(data, sort_keys=True))
    tmp.replace(path)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def decode(source):
    path = Path("clips") / (hashlib.sha256(source.encode()).hexdigest() + ".wav")
    command = ["ffmpeg", "-nostdin", "-v", "error", "-y", "-threads", "1",
               "-i", source, "-t", "240", "-ac", "1", "-ar", str(RATE),
               "-c:a", "pcm_s16le", str(path)]
    try:
        sp.run(command, check=True, timeout=100, capture_output=True)
        with wave.open(str(path)) as f:
            if f.getnframes() != FRAMES or f.getframerate() != RATE:
                raise ValueError("short")
            samples = f.readframes(FRAMES)
            if len(samples) != 2 * FRAMES:
                raise ValueError("truncated")
        return dict(path=str(path.absolute()), source=source,
                    digest=hashlib.sha256(samples).hexdigest())
    except (sp.SubprocessError, wave.Error, EOFError, ValueError) as e:
        path.unlink(missing_ok=True)
        return dict(source=source, error=str(e))


def main():
    binary = Path(sys.argv[1]).resolve(strict=True)
    root = Path.cwd()
    source_list = Path("sources.jsonl")
    sources = [json.loads(line)[0] for line in source_list.read_text().splitlines()]
    if any(not Path(p).is_absolute() or Path(p).resolve().is_relative_to(root) for p in sources):
        raise ValueError("use absolute input paths outside scratch")
    random.Random(SEED).shuffle(sources)
    home = root / "trial"
    home.mkdir(exist_ok=True)
    (home / ".olaf").mkdir(exist_ok=True)
    Path("clips").mkdir(exist_ok=True)
    os.environ.update(HOME=str(home), TMPDIR=str(home))
    # Freeze the broad baseline even if the preset default changes. Existing
    # runs have a binary digest and must retain the original configuration.
    state = Path("state.json")
    config = dict(preset="robust", skip_duplicates=True)
    if not state.exists() or "robust_lookup" in json.loads(state.read_text())["identity"]["config"]:
        config["robust_lookup"] = "broad"
    identity = dict(binary=sha(binary), sources=sha(source_list), config=config,
                    ffmpeg=sp.check_output(["ffmpeg", "-version"], text=True).splitlines()[0])
    if state.exists():
        data = json.loads(state.read_text())
        if data["identity"] != identity:
            raise ValueError("changed run identity")
    else:
        if (home / ".olaf/db").exists():
            raise ValueError("existing index without state")
        data = dict(identity=identity, cursor=0, items=[], withheld=[], stages=[],
                    prep=0, store=0, rejected=0, completed=[])
        save(state, data)
    save(home / ".olaf/olaf_config.json", config)
    seen = {x["digest"] for x in data["items"] + data["withheld"]}
    with ThreadPoolExecutor(4) as pool:
        for goal in POINTS:
            if goal in data["completed"]:
                continue
            while len(data["items"]) < goal:
                if shutil.disk_usage(root).free < 2 * 1024**3:
                    raise RuntimeError("low space, resume from saved state")
                n = min(16, goal - len(data["items"]) + 4 - len(data["withheld"]))
                inputs = sources[data["cursor"]:data["cursor"] + n]
                if not inputs:
                    raise RuntimeError("eligible source pool exhausted")
                t = time.monotonic()
                batch = []
                for item in pool.map(decode, inputs):
                    if "error" in item or item["digest"] in seen:
                        if "error" not in item:
                            Path(item["path"]).unlink()
                            item["error"] = "duplicate"
                        with open("rejected.jsonl", "a") as log:
                            print(json.dumps(item), file=log)
                        data["rejected"] += 1
                        continue
                    seen.add(item["digest"])
                    (data["withheld"] if len(data["withheld"]) < 4 else batch).append(item)
                data["prep"] += time.monotonic() - t
                if batch:
                    t = time.monotonic()
                    result = sp.run([str(binary), "store", "--threads", "4", "--format", "json",
                                     *[x["path"] for x in batch]], capture_output=True, text=True)
                    data["store"] += time.monotonic() - t
                    rows = [json.loads(line) for line in result.stderr.splitlines() if line.startswith("{")]
                    if result.returncode or len(rows) != len(batch):
                        raise RuntimeError(result.stderr[-2000:])
                    for row in rows:
                        item = batch[row["file_index"] - 1]
                        if row["audio_identifier"] != item["path"] or row.get("audio_seconds", 240) != 240:
                            raise ValueError(row)
                        item["store"] = row
                    data["items"].extend(batch)
                data["cursor"] += len(inputs)
                save(state, data)
                for item in batch:
                    if item not in data["items"][:4]:
                        Path(item["path"]).unlink(missing_ok=True)
                print(len(data["items"]), data["cursor"], round(data["prep"]), round(data["store"]), flush=True)
            checkpoint = Path(f"stage-{goal}.json")
            if not checkpoint.exists():
                save(checkpoint, dict(n=goal, prep=data["prep"], store=data["store"],
                     bytes=(home / ".olaf/db/data.mdb").stat().st_size))
            sp.run([sys.executable, str(Path(__file__).with_name("scale_query.py")), str(binary), str(goal)], check=True)
            data["completed"].append(goal)
            save(state, data)


if __name__ == "__main__":
    main()

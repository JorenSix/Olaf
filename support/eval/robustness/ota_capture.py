"""Prepare acoustic queries offline. Only --capture uses the Mac speakers and mic."""
import argparse
import array
import json
import math
import operator
import plistlib
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

from .corpus import RATE, checksum, digest, run, save
from .runner import queries, versions
from .transforms import cached, frames, variants

# First pinned-device session (7acc6cb). Gain was fixed at 0.25.
# Preserve the original plan and record the actual helper and gain per take.
FIXED_GAIN_DRIVER = "0d3d6e5c19563a6a6395d4260e93b0d24b998a0a46c2d71fe854493c6382802a"
FIXED_GAIN_HELPER = "d23e7fcc5480da1ced1d70145133a64ddead90a9eb2e709a7506c470380b7e56"

GAP = RATE // 2
PILOT_LENGTH = RATE // 10
HELPER = Path(__file__).with_name("ota_mac.swift")


def read(path):
    count = frames(path)
    with wave.open(str(path), "rb") as wav:
        samples = array.array("h", wav.readframes(count))
    if sys.byteorder != "little":
        samples.byteswap()
    return samples


def write(path, samples):
    if sys.byteorder != "little":
        samples = samples[:]
        samples.byteswap()
    with wave.open(str(path), "wb") as wav:
        wav.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        wav.writeframes(samples.tobytes())


def pilot():
    # A tapered 300–1900 Hz sweep. Reverse it after playback.
    samples = array.array("h")
    for i in range(PILOT_LENGTH):
        t = i / RATE
        phase = 2 * math.pi * (300 * t + 800 * t * t * RATE / PILOT_LENGTH)
        window = math.sin(math.pi * i / PILOT_LENGTH) ** 2
        samples.append(round(4000 * window * math.sin(phase)))
    return samples


def stimulus(clip):
    silence = array.array("h", [0]) * GAP
    marker = pilot()
    return silence + marker + silence + clip + silence + marker[::-1] + silence


def dot(x, y):
    if hasattr(math, "sumprod"):
        return math.sumprod(x, y)
    return sum(map(operator.mul, x, y))


def db(samples):
    return 10 * math.log10(max(1, dot(samples, samples) / len(samples)) / 32768**2)


def locate(audio, marker, start, stop):
    """Estimate acoustic arrival by matched filtering, independent of Olaf."""
    start = max(start, 0)
    stop = min(stop, len(audio) - len(marker) + 1)
    if start >= stop:
        raise ValueError("recording truncated before synchronization marker")

    def best(lo, hi, step):
        kernel = marker[::step]
        return max(
            (abs(dot(audio[i:i + len(marker):step], kernel)), i)
            for i in range(lo, hi, step)
        )

    _, rough = best(start, stop, 4)
    peak, pos = best(max(start, rough - 8), min(stop, rough + 9), 1)
    heard = audio[pos:pos + len(marker)]
    confidence = peak / math.sqrt(max(1, dot(heard, heard)) * dot(marker, marker))
    level = db(heard)
    if confidence < 0.20 or level < -80:
        raise ValueError(
            f"weak synchronization marker ({confidence:.2f}, {level:.1f} dBFS). "
            "Check output level, mic selection and Voice Isolation."
        )
    return pos, confidence, level


def align(audio, clip):
    marker = pilot()
    first, lead, lead_db = locate(audio, marker, 0, 2 * GAP)
    start = first + len(marker) + GAP
    expected = start + len(clip) + GAP
    last, tail, tail_db = locate(audio, marker[::-1], expected - RATE // 10, expected + RATE // 10)
    drift = (last - expected) * 1000 / RATE
    if abs(drift) > 8:
        raise ValueError(f"{drift:.2f} ms marker drift exceeds one hop")
    captured = audio[start:start + len(clip)]
    level = db(captured)
    relative = (level - db(clip)) - ((lead_db + tail_db) / 2 - db(marker))
    warnings = []
    if relative < -15 or level < -65:
        warnings.append("quiet music or possible speaker suppression")
    if abs(lead_db - tail_db) > 10:
        warnings.append("large change in marker gain")
    if any(abs(x) >= 32767 for x in captured):
        warnings.append("possible clipping")
    return captured, dict(
        trim_samples=start, drift_ms=drift, marker_correlation=[lead, tail],
        marker_dbfs=[lead_db, tail_db], query_dbfs=level,
        relative_gain_db=relative, warnings=warnings,
    )


def build_helper(temp):
    if sys.platform != "darwin":
        raise RuntimeError("live recording requires macOS and swiftc")
    info = temp / "Info.plist"
    info.write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier="be.0110.olaf.ota",
        NSMicrophoneUsageDescription="Record Mac speaker playback for local Olaf acoustic tests.",
    )))
    binary = temp / "ota_mac"
    subprocess.run([
        "xcrun", "swiftc", HELPER, "-o", binary,
        "-Xlinker", "-sectcreate", "-Xlinker", "__TEXT",
        "-Xlinker", "__info_plist", "-Xlinker", info,
    ], check=True)
    return binary


def record(binary, path, temp, ffmpeg, gain):
    raw = temp / "mic.caf"
    mono = temp / "mic.wav"
    devices = json.loads(run(binary, "--capture", path, raw, str(gain)).stdout)
    run(ffmpeg, "-nostdin", "-v", "error", "-xerror", "-i", raw,
        "-ar", str(RATE), "-ac", "1", "-c:a", "pcm_s16le", mono)
    return read(mono), devices


def session(args):
    manifest = json.loads(args.manifest.read_text())
    root = args.output.resolve()
    repo = HELPER.resolve().parents[3]
    protected = {repo, *(Path(r["path"]).resolve().parent for r in manifest["records"])}
    if any(root == path or path in root.parents for path in protected):
        raise ValueError("choose scratch outside the repository and source folders")
    selected = []
    durations = [int(x) for x in args.durations.split(",")]
    if min(durations) <= 0 or min(args.positives, args.negatives) < 0:
        raise ValueError("invalid duration or count")
    for indexed, count in [(True, args.positives), (False, args.negatives)]:
        eligible = [
            r for r in manifest["records"]
            if r["indexed"] == indexed and r["samples"] >= max(durations) * RATE
        ]
        if len(eligible) < count:
            raise ValueError("too few eligible recordings for requested durations and split")
        selected.extend(eligible[:count])
    if not selected or len(set(durations)) != len(durations):
        raise ValueError("select at least one recording and distinct durations")
    for r in selected:
        if checksum(r["path"]) != r["id"]:
            raise ValueError("source changed " + r["path"])
    effects = list(variants(args.distortions))
    tools = versions(args, effects)
    cache = root / "stimuli"
    cache.mkdir(parents=True, exist_ok=True)
    clips = []
    for q in queries(dict(manifest, records=selected), durations, effects, []):
        path, meta = cached(q, cache, tools, manifest["seed"], False)
        clips.append(dict(
            reference_id=q["id"], reference_start=q["start"] / RATE,
            indexed=q["indexed"], duration=q["duration"], time_factor=q["a"],
            pitch_factor=q["p"], effect=q["kind"], strength=q["strength"],
            stimulus=str(path.relative_to(root)),
            stimulus_sha256=meta["sha256"], samples=meta["samples"],
        ))
    # Normalize compound transformation tuples before comparing resumed JSON.
    clips = json.loads(json.dumps(clips))
    plan = dict(clips=clips, environment=args.environment, manifest=digest(manifest),
                helper=checksum(HELPER), driver=checksum(__file__), tools=tools)
    saved = root / "plan.json"
    if saved.exists():
        original = json.loads(saved.read_text())
        legacy = dict(plan, driver=FIXED_GAIN_DRIVER, helper=FIXED_GAIN_HELPER)
        if original != plan and original != legacy:
            raise ValueError("session changed, use a fresh --output directory")
    else:
        save(saved, plan)
    output = root / "captures.json"
    completed = json.loads(output.read_text()) if output.exists() else []
    if len(completed) > len(clips):
        raise ValueError("unexpected extra captures")
    for i, row in enumerate(completed):
        if (any(row[k] != v for k, v in clips[i].items())
                or checksum(root / row["query"]) != row["sha256"]):
            raise ValueError("completed capture changed")
    pending = clips[len(completed):]
    seconds = sum(c["samples"] + 4 * GAP + 2 * PILOT_LENGTH for c in pending) / RATE
    print(f"{len(pending)} pending clips, {seconds:.1f} s of playback. Plan at {saved}")
    if not args.capture or not pending:
        print("No devices opened.")
        return
    with tempfile.TemporaryDirectory(dir=root) as work:
        binary = build_helper(Path(work))
        for i, item in enumerate(pending, len(completed)):
            print(f"Recording clip {i + 1}/{len(clips)} including timing sweeps", flush=True)
            clip = read(root / item["stimulus"])
            with tempfile.TemporaryDirectory(dir=work) as private:
                playback = Path(private) / "play.wav"
                write(playback, stimulus(clip))
                audio, route = record(binary, playback, Path(private), tools["ffmpeg"], args.player_gain)
                aligned, quality = align(audio, clip)
                dest = root / f"capture-{i + 1:04d}.wav"
                tmp = Path(private) / "aligned.wav"
                write(tmp, aligned)
                tmp.replace(dest)
            completed.append(dict(
                item, **route, environment=args.environment, query=dest.name,
                driver=plan["driver"], helper=plan["helper"],
                sha256=checksum(dest), quality=quality, capture_type="physical",
            ))
            save(output, completed)
            print(dest, quality, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--durations", default="10")
    parser.add_argument("--positives", type=int, default=1)
    parser.add_argument("--negatives", type=int, default=0)
    parser.add_argument("--distortions", default="original",
                        help="ota-endpoints plays each original plus speed, tempo and pitch at 0.9 and 1.1")
    parser.add_argument("--player-gain", type=float, default=0.0625,
                        help="linear gain for pending takes only (0 < gain <= 0.25)")
    parser.add_argument("--environment", default="Mac")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    rb = Path("/usr/local/bin/ffmpeg")
    parser.add_argument("--transform-ffmpeg", default=str(rb) if rb.exists() else "ffmpeg")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--capture", action="store_true", help="play and record through built-in devices")
    mode.add_argument("--dry-run", action="store_true", help="prepare and cache stimuli only (default)")
    try:
        args = parser.parse_args()
        if not 0 < args.player_gain <= 0.25:
            parser.error("--player-gain must be positive and at most 0.25")
        session(args)
    except (ValueError, RuntimeError, OSError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"OTA session failed: {exc}\n")


if __name__ == "__main__":
    main()

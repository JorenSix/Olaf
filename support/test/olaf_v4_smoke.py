#!/usr/bin/env python3
"""Exercise all presets through the real Olaf CLI. Requires the Olaf dataset and FFmpeg."""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
REFERENCES = ROOT / "dataset/ref"
QUERIES = ROOT / "dataset/queries"
TRACK = REFERENCES / "11266.mp3"
POSITIVE = QUERIES / "11266_69s-89s.mp3"
NEGATIVE = QUERIES / "1024035_55s-75s.mp3"


def transform_tool(requested):
    for tool in ([requested] if requested else ["ffmpeg", "/usr/local/bin/ffmpeg"]):
        if not shutil.which(tool):
            continue
        filters = subprocess.run([tool, "-hide_banner", "-h", "filter=rubberband"], check=True,
                                 timeout=60, capture_output=True, text=True).stdout
        if "Filter rubberband" in filters:
            return tool
    raise SystemExit("Pass --transform-ffmpeg pointing to FFmpeg with the rubberband filter")


def smoke(binary, work, ffmpeg, settings=None):
    env = dict(os.environ, HOME=str(work), USERPROFILE=str(work))
    home = work / ".olaf"
    home.mkdir()

    def configure(preset, db=None, lookup=None, **options):
        config = dict(settings) if settings and preset == "robust" else {}
        if lookup is not None:
            config["robust_lookup"] = lookup
        config.update(db_folder=str(home / (db or preset)) + "/",
                      cache_folder=str(home / "cache") + "/", preset=preset)
        config.update(options)
        (home / "olaf_config.json").write_text(json.dumps(config), encoding="utf-8")

    def cli(*args, check=True):
        result = subprocess.run([binary, *args], env=env, cwd=work, text=True, errors="backslashreplace",
                                capture_output=True, timeout=180)
        if check and result.returncode:
            raise RuntimeError(f"{args} failed: {result.stdout}\n{result.stderr}")
        return result

    def query(path):
        result = cli("query", "--format", "json", path)
        data = json.loads(result.stdout)
        assert data["query_fingerprints"] > 0, (path, data)
        return data["matches"]

    def identify(path, scale=None, pitch=None):
        hits = query(path)
        assert hits and Path(hits[0]["path"]).name == TRACK.name, (path, hits)
        best = hits[0]
        if scale is not None:
            assert abs(best["time_factor"] - scale) < 0.01, best
            assert abs(1200 * math.log2(best["pitch_factor"] / pitch)) < 100, best
            assert abs(best["reference_offset"] - 69) <= 1024 / 16000, best
            assert best["score"] > 0 and 0 < best["coverage"] <= 1, best
        return best

    for preset in ("olaf", "olaf-lite", "gabor-pair", "gabor-triplet"):
        configure(preset)
        cli("store", TRACK)
        identify(POSITIVE)
        print(f"{preset} identified {POSITIVE.name}", flush=True)

    configure("robust")
    refs = sorted(REFERENCES.glob("*.mp3"))
    assert len(refs) >= 10 and NEGATIVE.name.split("_")[0] not in {p.stem for p in refs}
    cli("store", "--threads", "2", *refs)
    direct = identify(POSITIVE)
    # The legacy MP3 filename rounds its source position. Measure alignment
    # on an exact 16 kHz sample cut, keeping the MP3 for retrieval checks.
    excerpt = work / "exact.wav"
    subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-i", TRACK,
                    "-af", "aresample=16000,atrim=start_sample=1104000:end_sample=1424000,asetpts=PTS-STARTPTS",
                    "-ac", "1", "-c:a", "pcm_f32le", excerpt], check=True, timeout=60)
    identify(excerpt, 1, 1)
    assert not query(NEGATIVE)
    assert TRACK.name in cli("stats", "--verbose").stdout
    assert json.loads(cli("has", POSITIVE).stdout)["match"]
    assert not json.loads(cli("has", NEGATIVE).stdout)["match"]
    duplicate = json.loads(cli("dedup", "--skip-store", "--format", "json", POSITIVE).stdout)
    assert Path(duplicate["matches"][0]["path"]).name == TRACK.name
    print(f"robust passed positive and negative checks against {len(refs)} references", flush=True)

    for factor in (0.9, 1.1):
        for mode, effect, a, p in [
            ("speed", f"asetrate={round(16000*factor)},aresample=16000", factor, factor),
            ("tempo", f"rubberband=tempo={factor}:pitch=1", factor, 1),
            ("pitch", f"rubberband=tempo=1:pitch={factor}", 1, factor),
        ]:
            path = work / f"{mode}-{factor}.wav"
            subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-i", excerpt,
                            "-af", f"aresample=16000,{effect}", "-ac", "1",
                            "-ar", "16000", "-c:a", "pcm_f32le", path],
                           cwd=work, check=True, timeout=60)
            hit = identify(path, a, p)
            for mode in ("anchor_window", "exact_geometry", "ratio_window", "broad", "bounded"):
                configure("robust", lookup=mode)
                identify(path, a, p)
            configure("robust")
            print(f"{path.name}: a={hit['time_factor']}, p={hit['pitch_factor']}", flush=True)

    configure("gabor-pair", db="robust")
    refused = cli("query", "--format", "json", POSITIVE, check=False)
    assert "profile" in (refused.stderr + refused.stdout).lower(), refused
    assert not refused.stdout.strip() or '"match_count"' not in refused.stdout
    configure("robust")
    cli("cache", TRACK)
    cache = list((home / "cache").rglob("*.tdb"))
    assert len(cache) == 1 and cache[0].stat().st_size > 0
    cli("delete", TRACK)
    assert not query(POSITIVE)
    configure("gabor-pair")
    assert cli("cache", TRACK, check=False).returncode != 0
    configure("robust")
    original = cache[0].read_bytes()
    cache[0].write_bytes(original.replace(b", ", b",  ", 1))
    failed = cli("store_cached", check=False)
    assert "CacheDigestMismatch" in failed.stdout + failed.stderr, failed
    assert not query(POSITIVE)
    cache[0].write_bytes(original)
    cli("store_cached")
    assert identify(POSITIVE) == direct
    print("Mismatched profile rejected. Delete and cached reindex reproduced direct results.")

    def sparse(stored, queried, folder="sparse"):
        configure("robust", db=folder, lookup="adaptive", robust_index_triplets=stored,
                  robust_query_triplets=queried, cache_folder=str(home / "sparse-cache") + "/")

    sparse(3, 5)
    cli("store", TRACK)
    direct = identify(POSITIVE)
    cli("cache", TRACK)
    diagnostic = [json.loads(line) for line in cli("print", TRACK).stdout.splitlines()]
    hashes = [(r["hash"], r["frame"]) for r in diagnostic if r["type"] == "fingerprint"]
    cached = next((home / "sparse-cache").rglob("*.tdb")).read_text().splitlines()[1:]
    assert hashes and hashes == [tuple(map(int, row.split(",")[:2])) for row in cached]
    sparse(5, 5)
    mismatch = cli("delete", TRACK, check=False)
    assert "profile" in (mismatch.stderr + mismatch.stdout).lower()
    sparse(5, 5, "wrong-index")
    mismatch = cli("store_cached", check=False)
    assert "profile" in (mismatch.stderr + mismatch.stdout).lower()
    sparse(3, 8)
    identify(POSITIVE)
    cli("delete", TRACK)
    assert not query(POSITIVE)
    cli("store_cached")
    sparse(3, 5)
    assert identify(POSITIVE) == direct
    print("Triplet limits preserve cache, diagnostics, deletion and query compatibility.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, default=ROOT / "zig-out/bin/olaf", nargs="?")
    parser.add_argument("--transform-ffmpeg")
    parser.add_argument("--rc", action="store_true", help="exercise the RC robust settings")
    args = parser.parse_args()
    if not all(p.is_file() for p in (TRACK, POSITIVE, NEGATIVE)):
        raise SystemExit("Run zig build test to obtain the Olaf dataset first")
    with tempfile.TemporaryDirectory(prefix="olaf-v4-smoke-") as work:
        settings = json.loads((ROOT / "support/eval/robustness/rc.json").read_text()) if args.rc else None
        smoke(args.binary.resolve(strict=True), Path(work), transform_tool(args.transform_ffmpeg), settings)


if __name__ == "__main__":
    main()

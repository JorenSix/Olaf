#!/usr/bin/env python3
"""Measure pre-verification retrieval with a fixed positive and 0 or 9 distractors."""
import argparse
import csv
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SRC = ROOT / "dataset/ref"
QUERY_FIELDS = ("samples peaks fingerprints exact_scans exact_hits exact_suppressed exact_recovered "
                "near_scans near_hits near_suppressed near_recovered dropped").split()


def build(work):
    flags = [os.environ.get("CC", "cc"), "-O3", "-std=gnu11", "-Isrc", "-Isrc/vendored/lmdb", "-Isrc/vendored/pffft",
             "-Isrc/vendored/c-algorithms", "-Isrc/vendored/gbr/src",
             "-DOLAF_GABOR", "-UNDEBUG", "-Wno-deprecated-declarations"]
    obj = work / "matcher.o"
    exe = work / "study"
    subprocess.run([*flags, "-Dolaf_db_range=traced_range", "-c", "src/olaf_geometry.c",
                    "-o", obj], check=True, cwd=ROOT)
    sources = "olaf_db vendored/lmdb/mdb vendored/lmdb/midl olaf_fp_extractor olaf_config " \
              "olaf_features olaf_ep_extractor olaf_max_filter_perceptual_van_herk olaf_spectral_frontend " \
              "olaf_log_peaks vendored/pffft/pffft"
    subprocess.run([*flags, "support/eval/robustness/geometry_study.c", obj,
                    *(f"src/{name}.c" for name in sources.split()),
                    *sorted((ROOT / "src/vendored/gbr/src").glob("*.c")), "-o", exe, "-lm", "-pthread"],
                   check=True, cwd=ROOT)
    return exe


def prepare(work, transform):
    refs = sorted(SRC.glob("*.mp3"))
    if len(refs) != 10 or SRC / "11266.mp3" not in refs:
        raise SystemExit("Expected the Olaf test dataset of 10 references")
    for path in refs:
        subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-ac", "1", "-ar", "16000",
                        "-f", "f32le", work / path.stem], check=True)
    with (work / "11266").open("rb") as src:
        src.seek(69*16000*4)
        sample = src.read(20*16000*4)
        assert len(sample) == 20*16000*4
    (work / "original").write_bytes(sample)
    modes = {"original": 1.0}
    for factor in [0.9, 1.1]:
        for effect, scale, filt in [
            ("speed", factor, f"asetrate={int(factor*16000)},aresample=16000"),
            ("tempo", factor, f"rubberband=tempo={factor}"),
            ("pitch", 1.0, f"rubberband=pitch={factor}"),
        ]:
            key = f"{effect}-{factor}"
            subprocess.run([transform, "-v", "error", "-f", "f32le", "-ac", "1", "-ar", "16000",
                            "-i", work / "original", "-af", filt, "-f", "f32le", work / key], check=True)
            modes[key] = scale
    return [p.stem for p in refs], modes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--transform-ffmpeg", default="/usr/local/bin/ffmpeg")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="olaf-geometry-") as folder:
        work = Path(folder)
        exe = build(work)
        refs, modes = prepare(work, args.transform_ffmpeg)
        writer = csv.writer(sys.stdout, lineterminator="\n")
        writer.writerow(["bpo", "tracks", "index_samples", "index_peaks", "index_fingerprints",
                         "database_bytes", "effect", *QUERY_FIELDS])
        for bands in [12, 24, 36, 48]:
            db = work / f"db-{bands}"
            db.mkdir()

            def run(filename, identifier, scale):
                with (work / filename).open("rb") as src:
                    return list(map(int, subprocess.check_output(
                        [exe, db, str(bands), identifier, str(scale)], stdin=src).split()))

            totals = [0, 0, 0]
            for tracks, batch in [(1, ["11266"]), (10, [r for r in refs if r != "11266"])]:
                for ref in batch:
                    totals = [a+b for a, b in zip(totals, run(ref, ref, 1))]
                for effect, scale in modes.items():
                    result = run(effect, "0", scale)
                    assert len(result) == len(QUERY_FIELDS) and result[2] > 0
                    writer.writerow([bands, tracks, *totals, (db/"data.mdb").stat().st_size,
                                     effect, *result])
                    sys.stdout.flush()


if __name__ == "__main__":
    main()

"""Run with python3 support/test/diagnostics.py /path/to/olaf [--fft-only]."""
import argparse
import json
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import wave

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "eval"))
from robustness.repeatability import compare, load


def test(binary, preset):
    with tempfile.TemporaryDirectory() as home:
        root = Path(home)
        (root / ".olaf").mkdir()
        (root / ".olaf/olaf_config.json").write_text(json.dumps({"preset": preset}))
        audio = root / "noise.wav"
        with wave.open(str(audio), "wb") as wav:
            wav.setparams((1, 2, 16000, 0, "NONE", ""))
            wav.writeframes(random.Random(42).randbytes(160006))
        path = root / "out.jsonl"
        with path.open("w") as out:
            subprocess.run([binary, "print", "--verbose", audio], check=True,
                           env=dict(os.environ, HOME=home), stdout=out)
        records = [json.loads(line) for line in path.read_text().splitlines()]
        assert records[0]["preset"] == preset
        assert len(records[0]["profile"]) == 64
        gabor = not preset.startswith("olaf")
        bins = 191 if preset == "robust" else 128 if gabor else 512
        assert len(records[0]["hz"]) == bins
        if gabor:
            steps = records[0]["native_step_samples"]
            assert len(steps) == bins and steps == sorted(steps, reverse=True)
            first = 32 if preset == "robust" else 16
            assert set(steps) == {first << i for i in range(6)}
        assert records[-1] == {"type": "end", "samples": 80003}
        spectra = [r for r in records if r["type"] == "spectrum"]
        assert len(spectra) == (626 if gabor else 625)
        assert all(len(r["values"]) == bins and r["sample"] == i*128
                   for i, r in enumerate(spectra))
        if gabor:
            for i, frame in enumerate(spectra[1:], 1):
                for band, stride in enumerate(steps):
                    if (i * 128) % stride:
                        assert frame["values"][band] == spectra[i-1]["values"][band]
        points = load(path)
        result = compare(points, points)
        assert result["precision"] == result["recall"] == 1
        actual = [(r["hash"], r["frame"]) for r in records if r["type"] == "fingerprint"]
        assert actual
        subprocess.run([binary, "cache", audio], env=dict(os.environ, HOME=home), check=True)
        cache = next(root.rglob("*.tdb"))
        expected = [tuple(map(int, row.split(",")[:2])) for row in cache.read_text().splitlines()[1:]]
        assert expected == actual
        print(preset, len(points[0]), "peaks", len(actual), "fingerprints")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--fft-only", action="store_true")
    args = parser.parse_args()
    reference = ([(1, 220, 0.1), (12, 440, 0.2)], 20)
    query = ([(1, 484, 0.1), (1.001, 484, 0.1)], 3)
    result = compare(reference, query, offset=10.9, time_factor=1.1, pitch_factor=1.1)
    assert result["recall"] == 1 and result["precision"] == 0.5
    for name in ["olaf", "olaf-lite"] + ([] if args.fft_only else ["gabor-pair", "gabor-triplet", "robust"]):
        test(args.binary.resolve(), name)

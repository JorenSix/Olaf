"""Check rolling and fragmented recognition without opening any capture devices."""
import argparse
import csv
import json
import os
from pathlib import Path
import random
import subprocess
import tempfile
import wave


def read_json_stream(text):
    decoder = json.JSONDecoder()
    while text.strip():
        row, stop = decoder.raw_decode(text.lstrip())
        text = text.lstrip()[stop:]
        yield row


def verify(binary, source, settings=None):
    with tempfile.TemporaryDirectory() as home:
        root = Path(home)
        env = dict(os.environ, HOME=home, USERPROFILE=home)
        (root / ".olaf").mkdir()
        reference = root / "reference.wav"
        snippet = root / "snippet.wav"
        config = dict(settings or {"preset": "robust"}, microphone_input_format="wav",
                      microphone_device=str(snippet), print_result_every=3)
        (root / ".olaf/olaf_config.json").write_text(json.dumps(config))

        def cli(*args):
            return subprocess.run([binary, *args], env=env, cwd=root,
                                  capture_output=True, check=True, text=True).stdout

        def excerpt(path, start, duration):
            with wave.open(str(reference)) as src, wave.open(str(path), "wb") as out:
                out.setparams(src.getparams())
                src.setpos(start * 16000)
                out.writeframes(src.readframes(duration * 16000))

        if source:
            subprocess.run(["ffmpeg", "-v", "error", "-i", source, "-t", "600",
                            "-ac", "1", "-ar", "16000", reference], check=True)
            base = 500
        else:
            rng = random.Random(42)
            with wave.open(str(reference), "wb") as out:
                out.setparams((1, 2, 16000, 0, "NONE", ""))
                for _ in range(75):
                    out.writeframes(rng.randbytes(32000))
            base = 5
        cli("store", reference)
        if source:
            for start in [10, 290, 514, 580]:
                excerpt(snippet, start, 20)
                m = json.loads(cli("query", "--format", "json", snippet))["matches"][0]
                assert abs(m["reference_offset"] - start) <= 0.064, m

        # All lookup modes must reuse the same database and work on live PCM.
        for lookup in ("broad", "anchor_window", "exact_geometry", "ratio_window", "adaptive", "bounded"):
            config["robust_lookup"] = lookup
            (root / ".olaf/olaf_config.json").write_text(json.dumps(config))
            excerpt(snippet, base, 65)
            # The wav demuxer reads this fixture through the microphone command's
            # exact stdin path. No physical input device is selected.
            rows = list(csv.reader(cli("microphone").splitlines(), skipinitialspace=True))
            assert len(rows) == 1, rows
            assert abs(float(rows[0][9]) - float(rows[0][5]) - base) <= 0.064, rows
            offline = json.loads(cli("query", "--format", "json", snippet))["matches"][0]
            assert int(rows[0][8]) == offline["match_identifier"]
            assert abs(offline["reference_offset"] - base) <= 0.064, offline

            results = list(read_json_stream(cli("query", "--fragmented", "--threads", "1",
                                                "--format", "json", snippet)))
            assert [x["query_offset"] for x in results] == [0, 30, 60]
            for x in results:
                m = x["matches"][0]
                absolute = m["reference_offset"] - m["time_factor"] * x["query_offset"]
                assert abs(absolute - base) <= 0.064, x
            # A long unrelated suffix must not evict an accepted early match.
            with wave.open(str(reference)) as src, wave.open(str(snippet), "wb") as out:
                out.setparams(src.getparams())
                src.setpos(base * 16000)
                out.writeframes(src.readframes(30 * 16000))
                noise = random.Random(16)
                for _ in range(35):
                    out.writeframes(noise.randbytes(32000))
            early = json.loads(cli("query", "--format", "json", snippet))["matches"][0]
            assert abs(early["reference_offset"] - base) <= 0.064, early
            assert early["query_stop"] <= 30, early
            print(lookup, "Live, offline and fragmented offsets agree. Early match retained.")


def verify_full(binary, source, settings=None):
    """Use a separate home and let the CLI decode the full compressed reference."""
    with tempfile.TemporaryDirectory() as home:
        root = Path(home)
        env = dict(os.environ, HOME=home, USERPROFILE=home, TMPDIR=home)
        (root / ".olaf").mkdir()
        (root / ".olaf/olaf_config.json").write_text(json.dumps(settings or {"preset": "robust"}))
        duration = float(subprocess.check_output(
            ["ffprobe", "-v", "error", "-show_entries", "format=duration",
             "-of", "csv=p=0", source], text=True))
        subprocess.run([binary, "store", source], env=env, cwd=root, check=True)
        for start in [10, 514, int(duration / 20) * 10 - 10, int(duration) - 21]:
            query = root / f"{start}.wav"
            subprocess.run(["ffmpeg", "-v", "error", "-ss", str(start), "-i", source,
                            "-ac", "1", "-ar", "16000", "-t", "20", query], check=True)
            data = subprocess.check_output([binary, "query", "--format", "json", query],
                                           env=env, cwd=root, text=True)
            hit = json.loads(data)["matches"][0]
            print(start, hit["reference_offset"], hit["score"])
            assert abs(hit["reference_offset"] - start) <= 0.064, hit


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--source", type=Path, help="ten-minute or longer recording")
    parser.add_argument("--full", action="store_true", help="also index the entire source")
    parser.add_argument("--rc", action="store_true", help="use the RC extraction settings")
    args = parser.parse_args()
    if args.full and not args.source:
        parser.error("--full requires --source")
    settings = json.loads((Path(__file__).resolve().parents[2] / "support/eval/robustness/rc.json").read_text()) if args.rc else None
    verify(args.binary.resolve(), args.source, settings)
    if args.full:
        verify_full(args.binary.resolve(), args.source.resolve(), settings)

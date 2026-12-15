#!/usr/bin/env python3
"""Exercise native audio with an empty PATH and optional 4.1 index and OTA fixtures."""
import argparse
import csv
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import wave


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=Path("zig-out/bin/olaf"))
    parser.add_argument("--control", type=Path, help="Olaf 4.1 with FFmpeg 9.1 on PATH")
    parser.add_argument("--ota", type=Path, help="physical capture folder with queries.csv")
    args = parser.parse_args()
    binary = args.binary.resolve()
    if args.control:
        args.control = args.control.resolve()
    if args.ota:
        args.ota = args.ota.resolve()
    ref = Path("dataset/ref/11266.mp3").resolve()
    data = ref.read_bytes()
    with tempfile.TemporaryDirectory() as tmp:
        home = Path(tmp)

        def run(*cmd, control=False, stdin=None, status=0):
            proc = subprocess.run(
                [args.control if control else binary, *cmd],
                cwd=tmp, input=stdin, capture_output=True, timeout=60,
                env=dict(os.environ, HOME=tmp, USERPROFILE=tmp, TMPDIR=tmp,
                         PATH=os.environ["PATH"] if control else ""),
            )
            if proc.returncode != status:
                raise RuntimeError((cmd, proc.returncode, proc.stderr[-500:]))
            return proc.stdout

        run("store", ref, control=bool(args.control))
        if args.control:
            assert run("query", ref) == run("query", ref, control=True)
        for command in ("store", "cache"):
            run(command, "-", stdin=data, status=2)
            run(command, "--with-ids", "-", "432", stdin=data)
        assert b"432" in run("query", "-", stdin=data)
        assert b"fingerprint" in run("print", "-", stdin=data)
        run("query", "-", stdin=b"bad", status=1)
        run("query", "-", ref, stdin=data, status=2)
        source = home / "input.mp3"
        source.write_bytes(data)
        run("to_raw", source)
        run("to_wav", source)
        raw = (home / "olaf_audio_input.raw").read_bytes()
        with wave.open(str(source.with_suffix(".wav"))) as wav:
            assert (wav.getframerate(), wav.getnchannels()) == (16000, 1)
            assert wav.getnframes() * 4 == len(raw)
        assert run("print", "--stdin-format", "f32le", "-", stdin=raw) == run("print", ref)
        for seconds, expected in [(30, [0]), (55, [0, 25]), (56, [0, 25, 50])]:
            result = run("query", "--fragmented", "--format", "json",
                         "--stdin-format", "f32le", "-", stdin=raw[:seconds * 64000])
            assert [int(x) for x in re.findall(rb'"query_offset": (\d+)', result)] == expected
        config = home / ".olaf" / "olaf_config.json"
        config.write_text(json.dumps({"fragment_duration_in_seconds": 20,
                                      "fragment_overlap_in_seconds": 8}))
        result = run("query", "--fragmented", "--format", "json",
                     "--stdin-format", "f32le", "-", stdin=raw[:44 * 64000])
        assert re.findall(rb'"query_offset": (\d+)', result) == [b"0", b"12", b"24"]
        config.write_text(json.dumps({"fragment_duration_in_seconds": 20,
                                      "fragment_overlap_in_seconds": 20}))
        run("query", "--fragmented", ref, status=1)
        print("stdin, exports, exact EOF and overlap passed")
        if args.ota and args.control:
            with (args.ota / "queries.csv").open() as f:
                rows = list(csv.DictReader(f))
            with tempfile.TemporaryDirectory() as other:
                tmp = other
                refs = [ref.parent / r["reference"] for r in rows if r["indexed"] == "True"]
                run("store", *refs, control=True)
                correct = 0
                for row in rows:
                    query = args.ota / row["query"]
                    assert run("query", query) == run("query", query, control=True), query
                    matches = json.loads(run("query", "--format", "json", query))["matches"]
                    hit = bool(matches) and Path(matches[0]["path"]).name == row["reference"]
                    correct += hit if row["indexed"] == "True" else not matches
                print(f"Identical OTA rows on 4.1 index, {correct}/{len(rows)} correct")


if __name__ == "__main__":
    main()

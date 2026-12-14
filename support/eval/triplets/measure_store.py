# SPDX-License-Identifier: AGPL-3.0-or-later
"""Measure a fresh CLI index in the frozen fixture's reference order."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
from hashlib import sha256


def measure(binary, fixture):
    data = json.loads((fixture / "manifest.json").read_text())
    refs = [r for r in data["sources"] if r["indexed"]]
    for r in refs:
        if sha256((fixture / r["file"]).read_bytes()).hexdigest() != r["sha256"]:
            raise ValueError(r["file"])
    with tempfile.TemporaryDirectory() as home:
        subprocess.run(
            [
                binary,
                "store",
                "--threads",
                "1",
                "--with-ids",
                *[v for r in refs for v in (fixture / r["file"], r["id"])],
            ],
            env=dict(os.environ, HOME=home),
            check=True,
            stdout=subprocess.DEVNULL,
        )
        (db,) = Path(home).rglob("data.mdb")
        size = db.stat().st_size
    return dict(
        binary=sha256(binary.read_bytes()).hexdigest(),
        fixture=data["fixture"],
        bytes=size,
        mb_min=size * 0.96 / sum(r["samples"] for r in refs),
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("binary", type=Path)
    p.add_argument("fixture", type=Path)
    args = p.parse_args()
    print(json.dumps(measure(args.binary, args.fixture)))

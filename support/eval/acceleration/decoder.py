# SPDX-License-Identifier: AGPL-3.0-or-later
"""Time decode to a null sink and compare PCM and ordered fingerprints."""

import argparse
import json
from pathlib import Path
from statistics import median
import subprocess as sp
from time import perf_counter
import numpy as np
from run import run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("stock", type=Path)
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--wasm", type=Path)
    a = parser.parse_args()
    frontends = {
        "ffmpeg": ["ffmpeg", "-v", "error", "-nostdin", "-i"],
        "native": [a.work / "pcm"],
    }
    if a.wasm:
        frontends["wasm"] = ["node", "targets/cli/vendored/ffmpeg/pcm.mjs", a.wasm]

    def commands(key, files):
        if key == "ffmpeg":
            return [
                [*frontends[key], f, "-ac", "1", "-ar", "16000", "-f", "f32le", "-"]
                for f in files
            ]
        return [[*frontends[key], *files]]

    rows = []
    with sp.Popen([a.stock], stdin=sp.PIPE, stdout=sp.PIPE) as proc:
        for path in a.files:
            streams = {}
            for key in frontends:
                pcm = sp.check_output(commands(key, [path])[0])
                if not pcm:
                    raise ValueError(path)
                x = np.frombuffer(pcm, "<f4")
                streams[key] = (
                    pcm,
                    *[run(proc, x, 1, False, pair, 1)[1][1] for pair in (False, True)],
                )
            rows.append(
                dict(
                    file=path.name,
                    seconds=len(streams["ffmpeg"][0]) / 64000,
                    differences={
                        k: [i != j for i, j in zip(streams["ffmpeg"], v, strict=True)]
                        for k, v in streams.items()
                    },
                )
            )
    seconds = sum(r["seconds"] for r in rows)
    times = {k: [] for k in frontends}
    for i in range(3):
        for k in list(frontends)[:: 1 if i % 2 == 0 else -1]:
            start = perf_counter()
            for cmd in commands(k, a.files):
                sp.run(cmd, stdout=sp.DEVNULL, check=True)
            times[k].append(perf_counter() - start)
    print(
        json.dumps(
            dict(
                audio=seconds,
                times=times,
                speed={k: seconds / median(v) for k, v in times.items()},
                mismatched_files={
                    k: np.sum([r["differences"][k] for r in rows], axis=0).tolist()
                    for k in frontends
                },
                rows=rows,
            ),
            indent=2,
        )
    )


if __name__ == "__main__":
    main()

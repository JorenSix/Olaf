# SPDX-License-Identifier: AGPL-3.0-or-later
"""Compare streaming pair geometries with the same single-song reference per query."""

import argparse
import json
import subprocess
import tempfile
from pathlib import Path
from statistics import median

from .desktop import sessions
from .replay import compile_host, pcm
from .report import streaming, subsets


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--captures", type=Path, nargs="+", required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    runs = {}
    with tempfile.TemporaryDirectory() as work:
        binary = Path(work) / "hops"
        compile_host(Path("src"), binary)
        for name, refs, cases in sessions([x.resolve() for x in args.captures]):
            songs = {r["id"]: r["path"] for r in refs if r["indexed"]}
            for i, q in enumerate(cases):
                song = q["id"] if q["indexed"] else sorted(songs)[i % len(songs)]
                ref, query = pcm(songs[song]), pcm(q["path"])
                expected = q["start"] / 16000
                lines = (
                    subprocess.check_output(
                        [
                            binary,
                            str(len(ref) // 4),
                            str(len(query) // 4),
                            str(expected),
                            "2",
                        ],
                        input=ref + query,
                    )
                    .decode()
                    .splitlines()
                )
                if len(lines) != 4:
                    raise ValueError(lines)
                for line in lines:
                    values = line.split()
                    (
                        window,
                        low,
                        high,
                        need,
                        hop,
                        cutoff,
                        reuse,
                        batch,
                        votes,
                        cap,
                        radius,
                    ) = map(int, values[:11])
                    (
                        first,
                        offset,
                        correct,
                        n,
                        prints,
                        peaks,
                        overflows,
                        extract,
                        match,
                        storage,
                        serial,
                    ) = map(float, values[11:])
                    if not n:
                        raise ValueError("empty reference")
                    if not q["indexed"]:
                        outcome = "fp" if first else "tn"
                        correct = 0
                    elif not first:
                        outcome = "fn"
                    else:
                        outcome = (
                            "tp"
                            if abs(offset - expected) <= 0.064001
                            else "mislocalized"
                        )
                    key = (hop, window, low, high)
                    runs.setdefault(key, []).append(
                        dict(
                            session=name,
                            effect=q["effect"],
                            outcome=outcome,
                            led=first,
                            correct=correct,
                            serial=serial,
                            ref=song,
                            seconds=len(ref) / 64000,
                            duration=len(query) / 64000,
                            fps=n,
                            prints=prints,
                            peaks=peaks,
                            overflows=overflows,
                            extract=extract,
                            match=match,
                            storage=storage,
                            need=need,
                        )
                    )
                if i % 50 == 0:
                    print(name, i, flush=True)
    baseline = runs[256, 24, 2, 33]
    common = [
        i
        for i in range(len(baseline))
        if all(rows[i]["correct"] for rows in runs.values())
    ]
    summary = []
    for (hop, window, low, high), rows in runs.items():
        refs = {(x["session"], x["ref"]): x for x in rows}.values()
        density = sum(x["fps"] for x in refs) / sum(x["seconds"] for x in refs)
        seconds = sum(x["duration"] for x in rows)
        paired = list(zip(baseline, rows, strict=True))
        summary.append(
            dict(
                hop=hop,
                window=window,
                min_distance=low,
                max_distance=high,
                reference_kB_min=round(density * 8 * 60 / 1000, 3),
                query_prints_s=round(sum(x["prints"] for x in rows) / seconds, 2),
                host_cpu_ms_per_s=round(
                    sum(x["extract"] + x["match"] for x in rows) * 1000 / seconds, 4
                ),
                host_static_bytes=rows[0]["storage"],
                host_required_bytes=rows[0]["need"],
                batch_hits=int(sum(x["overflows"] for x in rows)),
                peak_hits=int(sum(x["peaks"] for x in rows)),
                gains=sum(
                    b["outcome"] != "tp" and r["outcome"] == "tp" for b, r in paired
                ),
                losses=sum(
                    b["outcome"] == "tp" and r["outcome"] != "tp" for b, r in paired
                ),
                common_count=len(common),
                common_median_s=median(rows[i]["correct"] for i in common)
                if common
                else None,
                scores={e: streaming(b) for e, b in subsets(rows)},
            )
        )
    args.out.parent.mkdir(exist_ok=True, parents=True)
    args.out.write_text(
        json.dumps(
            dict(
                cutoff=cutoff,
                reuse=reuse,
                batch=batch,
                votes=votes,
                cap=cap,
                radius=radius,
                profiles=summary,
            ),
            indent=2,
        )
        + "\n"
    )


if __name__ == "__main__":
    main()

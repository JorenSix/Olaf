#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Run rendered queries through the installed `olaf` program and report retrieval rates.

`query` runs the real command line tool on an existing index. `report` applies one fixed
score threshold to everything. Matches with a known copy of the recording are correct.
"""

import argparse
import json
import os
import subprocess
import time
from collections import defaultdict
from pathlib import Path


def query(a):
    cases = json.loads(a.manifest.read_text())
    if a.every > 1:
        cases = cases[:: a.every]
    files = [str(a.manifest.parent / "queries" / q["file"]) for q in cases]
    env = dict(os.environ, HOME=str(a.home))
    answers, began = {}, time.time()
    for at in range(0, len(files), 400):
        out = subprocess.run([a.binary, "query", "--format", "json", "--threads", str(a.threads), *files[at : at + 400]],
                             env=env, capture_output=True, text=True)
        if out.returncode:
            raise SystemExit(out.stderr[-2000:])
        text, read = out.stdout, json.JSONDecoder()
        at_text = 0
        while at_text < len(text.rstrip()):
            r, at_text = read.raw_decode(text, at_text)
            at_text += len(text[at_text:]) - len(text[at_text:].lstrip())
            answers[Path(r["query_path"]).name] = [
                {k: m[k] for k in ("path", "score", "reference_offset", "time_factor", "pitch_factor")} for m in r["matches"][:5]]
        print(len(answers), "of", len(files), f"{time.time() - began:.0f} s", flush=True)
    if len(answers) != len(cases):
        raise SystemExit("answers are missing")
    a.output.write_text(json.dumps(dict(seconds=time.time() - began, threads=a.threads,
                                        rows=[dict(q, matches=answers[q["file"]]) for q in cases])))


def judge(rows, copies):
    for r in rows:
        m = r["matches"][0] if r["matches"] else None
        r["score"] = m["score"] if m else 0
        name = Path(m["path"]).stem if m else None
        r["right"] = bool(m) and (name == r["id"] or name in copies.get(r["id"], ()))
        r["error"] = abs(m["reference_offset"] - r["start"]) if m and name == r["id"] else None
    return rows


def rate(rows, cut):
    return 100 * sum(r["right"] and r["score"] >= cut for r in rows) / len(rows)


def report(a):
    copies = json.loads(a.chosen.read_text())["copies"]
    data = json.loads(a.results.read_text())
    rows = judge(data["rows"], copies)
    inside, outside = [r for r in rows if r["indexed"]], [r for r in rows if not r["indexed"]]
    scores = sorted((r["score"] for r in outside), reverse=True)
    one = scores[int(0.01 * len(scores))]
    cut = a.threshold
    print(f"{len(rows)} queries, {data['seconds']:.0f} s with {data['threads']} threads")
    print(f"threshold for 1% false accepts {one:.3f}, highest false {[round(s, 2) for s in scores[:6]]}")
    tracks = {r["id"] for r in outside}
    wrong = {r["id"] for r in outside if r["score"] >= cut}
    print(f"at {cut}: false accepts {sum(s >= cut for s in scores)}/{len(scores)}, from {len(wrong)} of {len(tracks)} recordings")
    out = dict(threshold=cut, false_accepts=sum(s >= cut for s in scores), withheld=len(scores), change={}, length={})
    change = defaultdict(list)
    for r in inside:
        if r["test"] == "change":
            change[r["kind"], r["percent"]].append(r)
    base = change.pop(("none", 0))
    print(f"unchanged, 10 s: {rate(base, cut):.1f}% of {len(base)}")
    out["unchanged"] = rate(base, cut)
    print("change      " + "".join(f"{p:>6}" for p in sorted({p for _, p in change})))
    for kind in ("tempo", "pitch", "speed"):
        cells = {p: rate(v, cut) for (k, p), v in sorted(change.items(), key=lambda x: x[0][1]) if k == kind}
        out["change"][kind] = cells
        print(f"{kind:12}" + "".join(f"{v:6.0f}" for v in cells.values()))
    for damaged in (False, True):
        cells = {}
        for s in sorted({r["seconds"] for r in inside if r["test"] == "length"}):
            part = [r for r in inside if r["test"] == "length" and r["seconds"] == s and r["damaged"] == damaged]
            lost = [r for r in outside if r["test"] == "length" and r["seconds"] == s and r["damaged"] == damaged]
            cells[s] = (rate(part, cut), sum(r["score"] >= cut for r in lost), len(lost))
        out["length"]["damaged" if damaged else "clean"] = cells
        print("length", "damaged" if damaged else "clean  ", "  ".join(f"{s}s {v:.1f}% ({f}/{n} false)" for s, (v, f, n) in cells.items()))
    errors = sorted(r["error"] for r in inside if r["right"] and r["score"] >= cut and r["error"] is not None)
    print(f"position: median {errors[len(errors) // 2] * 1000:.0f} ms, within 64 ms {100 * sum(e <= 0.064 for e in errors) / len(errors):.1f}%")
    if a.json:
        a.json.write_text(json.dumps(out))


p = argparse.ArgumentParser(description=__doc__)
sub = p.add_subparsers(dest="command", required=True)
s = sub.add_parser("query")
s.add_argument("binary"), s.add_argument("home", type=Path), s.add_argument("manifest", type=Path), s.add_argument("output", type=Path)
s.add_argument("--threads", type=int, default=8), s.add_argument("--every", type=int, default=1)
s = sub.add_parser("report")
s.add_argument("chosen", type=Path), s.add_argument("results", type=Path)
s.add_argument("--threshold", type=float, default=0.5), s.add_argument("--json", type=Path)
a = p.parse_args()
dict(query=query, report=report)[a.command](a)

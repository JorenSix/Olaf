# SPDX-License-Identifier: AGPL-3.0-or-later
"""Combine completed runs into an offline report."""

from pathlib import Path
import argparse
import json


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    data = {
        key: json.loads(f.read_text())
        for key in ("triplets", "pairs", "trial", "nas", "cli", "profile")
        if (f := args.work / (key + ".json")).exists()
    }
    if not data.keys() & {"triplets", "pairs"}:
        parser.error("run the extraction comparison first")
    raw = json.dumps(data, allow_nan=False, indent=2)
    args.out.mkdir(exist_ok=True, parents=True)
    (args.out / "results.json").write_text(raw + "\n")
    html = Path(__file__).with_name("report.html").read_text()
    (args.out / "index.html").write_text(
        html.replace("__RESULTS__", raw.replace("<", "\\u003c"))
    )


if __name__ == "__main__":
    main()

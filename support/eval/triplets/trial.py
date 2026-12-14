# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build a disposable CLI to verify the two leading replay candidates."""

import argparse
from pathlib import Path
import subprocess


def build(root, adaptive, compact=False, tail24=False):
    compact = compact or tail24
    adaptive = adaptive or compact
    root.mkdir(exist_ok=False)
    archive = subprocess.check_output(["git", "archive", "HEAD"])
    subprocess.run(["tar", "-xf", "-", "-C", root], input=archive, check=True)
    (root / "zig-pkg").symlink_to(Path("zig-pkg").resolve())

    def edit(path, old, new):
        f = root / path
        text = f.read_text()
        if text.count(old) != 1:
            raise ValueError(path)
        f.write_text(text.replace(old, new))

    radius = 3 if adaptive else 2
    edit(
        "src/olaf_features.c",
        "reader->query ? 4 : 2",
        "reader->query ? 6 : 2" if adaptive else "reader->query ? 4 : 1",
    )
    if adaptive:
        edit(
            "src/olaf_fp_extractor.c",
            "        if (fp->verbose)",
            """        if (fp->triplet_limit == 2 && out->fingerprintIndex == start+2) {
            struct fingerprint *a = out->fingerprints+start, *b = a+1;
            float x = a->magnitude2*a->magnitude3, y = b->magnitude2*b->magnitude3;
            if (x < 0.5f*y || y < 0.5f*x) {
                if (y>x) *a=*b;
                out->fingerprintIndex--;
            }
        }
        if (fp->verbose)""",
        )
    if compact:
        edit("src/olaf_features.c", "reader->query ? 6 : 2", "reader->query ? 4 : 2")
        edit(
            "src/olaf_fp_extractor.c",
            "x < 0.5f*y || y < 0.5f*x",
            "x < 0.6f*y || y < 0.6f*x",
        )
    if tail24:
        edit(
            "src/olaf_fp_extractor.c",
            "return hash;",
            """if (abs((t2 - t1) - (t3 - t2)) >= 24) hash |= UINT64_C(1) << 9;
    return hash;""",
        )
    config = "targets/cli/olaf_cli_config.zig"
    if compact:
        edit(config, "min_match_time_diff: f32 = 0", "min_match_time_diff: f32 = 1")
    edit(config, "search_range: u32 = 5", f"search_range: u32 = {radius}")
    edit(
        config,
        " min_match_count: u32 = 6",
        f" min_match_count: u32 = {4 if compact else radius + 2}",
    )
    edit(
        "src/olaf_fp_matcher.c",
        "queryFingerprintHash-range,queryFingerprintHash+range",
        """queryFingerprintHash-((queryFingerprintHash&63)<range?(queryFingerprintHash&63):range),
        queryFingerprintHash+((queryFingerprintHash&63)>63-range?63-(queryFingerprintHash&63):range)""",
    )
    subprocess.run(["zig", "build", "-Doptimize=ReleaseFast"], cwd=root, check=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("--adaptive", action="store_true")
    p.add_argument("--compact", action="store_true")
    p.add_argument("--tail24", action="store_true")
    args = p.parse_args()
    build(args.root, args.adaptive, args.compact, args.tail24)

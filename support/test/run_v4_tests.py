#!/usr/bin/env python3
"""Build standalone Olaf v4 C tests in a temporary directory, without Zig or audio."""
import argparse
import os
from pathlib import Path
import platform
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sanitize", action="store_true", help="enable address and undefined behavior checks")
    args = parser.parse_args()
    flags = shlex.split(os.environ.get("CC", "cc")) + [
        "-std=gnu11", "-O1", "-g", "-UNDEBUG", "-pthread", "-Isrc", "-Isrc/vendored/lmdb", "-Isrc/vendored/pffft", "-Isrc/vendored/c-algorithms",
    ]
    if args.sanitize:
        flags += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
    with tempfile.TemporaryDirectory(prefix="olaf-v4-tests-") as work:
        tmp = Path(work)

        def check(name, sources, extra=(), argv=()):
            print(f"Testing {name}", flush=True)
            out = tmp / name
            subprocess.run([*flags, *extra, f"support/test/olaf_{name}_tests.c", *sources,
                            "-o", out, "-lm"], cwd=ROOT, timeout=120, check=True)
            result = subprocess.run([out, *argv], cwd=tmp, timeout=300, check=True, stdout=subprocess.PIPE, text=True)
            print(result.stdout, end="", flush=True)
            return result.stdout

        extract = ["src/olaf_fp_extractor.c", "src/olaf_config.c",
                   "src/olaf_features.c", "src/olaf_ep_extractor.c", "src/olaf_max_filter_perceptual_van_herk.c"]
        check("filter", ["support/test/olaf_max_filter_naive.c"])
        check("timestamp", extract)
        check("features", extract)
        check("geometry", [*extract, "src/olaf_geometry.c"])
        folders = [tmp / "profiled", tmp / "legacy"]
        for folder in folders:
            folder.mkdir()
        check("db_geometry", ["src/olaf_db.c", "src/vendored/lmdb/mdb.c", "src/vendored/lmdb/midl.c"], argv=folders)
        compare = [("src/olaf_sven_compare.c", [])]
        if platform.system() == "Darwin" and platform.machine() == "arm64":
            compare.append(("src/olaf_sven_compare_neon.c", []))
        if platform.machine().lower() in ("x86_64", "amd64"):
            probe = tmp / "avx2"
            subprocess.run([*flags, "-x", "c", "-", "-o", probe], check=True, text=True,
                           input='int main(void) { return !__builtin_cpu_supports("avx2"); }')
            if subprocess.run([probe]).returncode == 0:
                compare.append(("src/olaf_sven_compare_avx2.c", ["-mavx2"]))
        digests = {check("sven_code", ["src/olaf_sven_code.c", version], extra)
                   for version, extra in compare}
        if len(digests) != 1:
            raise SystemExit("versions of the Sven comparison disagree")
        folder = tmp / "sven-index"
        folder.mkdir()
        check("sven_index", ["src/olaf_sven_index.c", "src/vendored/lmdb/mdb.c", "src/vendored/lmdb/midl.c"],
              argv=[folder])
        sven = [f"src/olaf_sven{part}.c" for part in ("", "_code", "_index", "_network", "_search", "_spectrum")]
        libraries = ["src/vendored/pffft/pffft.c", "src/vendored/lmdb/mdb.c", "src/vendored/lmdb/midl.c"]
        for number, (version, extra) in enumerate(compare):
            folder = tmp / f"sven-{number}"
            folder.mkdir()
            check("sven", [*sven, version, version.replace("compare", "mix"), *libraries],
                  ["-O2", *extra],
                  argv=[ROOT / "targets/cli/olaf_sven.model", folder])
        spectral = ["src/olaf_spectral_frontend.c", "src/olaf_log_peaks.c", "src/vendored/pffft/pffft.c"]
        check("spectral", spectral)
        check("spectral", [*spectral, *sorted((ROOT / "src/vendored/gbr/src").glob("*.c"))],
              ["-DOLAF_GABOR", "-Isrc/vendored/gbr/src"])


if __name__ == "__main__":
    main()

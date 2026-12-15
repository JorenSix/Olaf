# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build standalone experimental executables outside the source tree."""

import argparse
import importlib.util
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent


def build(out, backends):
    out.mkdir(exist_ok=True, parents=True)
    flags = ["-O3", "-Isrc", "-Isrc/vendored/pffft", "-Isrc/vendored/c-algorithms"]

    def compile_c(source, alias=None, extra=()):
        obj = out / ((alias or source.stem) + ".o")
        subprocess.run(
            ["cc", "-std=gnu11", *flags, *extra, "-c", source, "-o", obj], check=True
        )
        return obj

    core = [
        compile_c(Path("src") / f"olaf_{f}.c")
        for f in (
            "features",
            "config",
            "fp_extractor",
            "ep_extractor",
            "max_filter_perceptual_van_herk",
        )
    ]
    core.append(compile_c(HERE / "bench.c"))
    fft = compile_c(Path("src/vendored/pffft/pffft.c"))
    for name in backends:
        link = ["cc", *core]
        if name in ("early", "wide"):
            # Route only the power input of this executable to the trial detector.
            link.remove(out / "olaf_features.o")
            link.extend(
                [
                    fft,
                    compile_c(HERE / "direct.c"),
                    compile_c(
                        HERE / "early.c",
                        name + "_detector",
                        ["-Dolaf_max_filter=bench_wide_max"] if name == "wide" else [],
                    ),
                    compile_c(
                        Path("src/olaf_features.c"),
                        "early_features",
                        ["-Dolaf_ep_extractor_extract_power=bench_early_power"],
                    ),
                ]
            )
            if name == "wide":
                link.append(compile_c(HERE / "wide.c"))
        elif name == "mlx":
            spec = importlib.util.find_spec("mlx")
            if not spec:
                raise RuntimeError("Run with a Python environment containing MLX")
            root = Path(next(iter(spec.submodule_search_locations)))
            lib = root / "lib"
            link = [
                "c++",
                *core,
                "-std=c++20",
                "-O3",
                "-I",
                root / "include",
                HERE / "mlx.cpp",
                "-L",
                lib,
                "-lmlx",
                f"-Wl,-rpath,{lib}",
            ]
        elif name == "vdsp":
            link.extend([compile_c(HERE / "vdsp.c"), "-framework", "Accelerate"])
        else:
            if name == "stock":
                link.append(compile_c(Path("src/olaf_spectral_frontend.c")))
            link.extend([fft, compile_c(HERE / (name + ".c"))])
        subprocess.run([*link, "-lm", "-o", out / name], check=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("out", type=Path)
    p.add_argument(
        "--backends",
        nargs="+",
        choices=["stock", "early", "wide", "direct", "vdsp", "mlx"],
        default=["stock", "early", "wide", "direct", "vdsp", "mlx"]
        if sys.platform == "darwin"
        else ["stock", "early", "wide", "direct"],
    )
    a = p.parse_args()
    build(a.out, a.backends)

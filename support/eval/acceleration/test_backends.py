# SPDX-License-Identifier: AGPL-3.0-or-later
"""Portable, private fixture tests. No network, app database or GPU."""

import ctypes
from contextlib import ExitStack
from pathlib import Path
import subprocess
import tempfile
import unittest

import numpy as np
from .build import build, HERE
from .run import run


class Comparison(unittest.TestCase):
    def test_frequency_limits(self):
        with tempfile.TemporaryDirectory() as tmp:
            lib = Path(tmp) / "filter.so"
            subprocess.run(
                [
                    "cc",
                    "-shared",
                    "-fPIC",
                    "-O3",
                    "-Isrc",
                    "src/olaf_max_filter_perceptual_van_herk.c",
                    HERE / "wide.c",
                    "-o",
                    lib,
                ],
                check=True,
            )
            funcs = ctypes.CDLL(str(lib))
            rng = np.random.default_rng(42)
            for x in (
                rng.normal(size=512).astype("f") ** 2,
                np.ones(512, "f"),
                np.arange(512, dtype="f"),
                np.arange(512, 0, -1, dtype="f"),
            ):
                for count in range(10, 513):
                    a, b = np.full((2, 512), -1, dtype="f")
                    for fn, y in [
                        (funcs.olaf_max_filter, a),
                        (funcs.bench_wide_max, b),
                    ]:
                        fn.argtypes = [
                            ctypes.c_void_p,
                            ctypes.c_size_t,
                            ctypes.c_void_p,
                        ]
                        fn.restype = None
                        fn(x.ctypes.data, count, y.ctypes.data)
                    self.assertTrue(np.array_equal(a, b), count)

    def test_streams(self):
        names = ["stock", "direct", "early", "wide"]
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
            build(Path(tmp), names)
            tools = [
                stack.enter_context(
                    subprocess.Popen(
                        [Path(tmp) / k], stdin=subprocess.PIPE, stdout=subprocess.PIPE
                    )
                )
                for k in names
            ]
            audio = np.random.default_rng(42).normal(size=320006).astype("f")
            for n in (0, 127, 128, 129, 256, 1025, 320006):
                for pair in (False, True):
                    for query in (False, True):
                        result = [
                            run(p, audio[:n], batch, query, pair, 1)[1]
                            for p, batch in zip(tools, (1, 8, 128, 512), strict=True)
                        ]
                        if n == len(audio):
                            self.assertTrue(result[0][1])
                        self.assertTrue(all(x == result[0] for x in result))

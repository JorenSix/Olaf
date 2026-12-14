# SPDX-License-Identifier: AGPL-3.0-or-later
"""Run with REPLAY=/path/to/replay for native fixture coverage."""

import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

from timing import variants


class Timing(unittest.TestCase):
    def test_isolated_hash(self):
        control, compact, *rest = variants()
        self.assertEqual(control[1], 6)
        self.assertEqual(len(rest), 17)
        for policy, threshold in rest:
            self.assertEqual((*policy[:4], 0, *policy[5:]), compact[0])
            self.assertEqual(threshold, compact[1])

    @unittest.skipUnless(os.getenv("REPLAY"), "build the native replay first")
    def test_full_pressure_and_boundary(self):
        binary = Path(os.environ["REPLAY"]).resolve()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for middle in (4, 5):
                data = struct.pack("ii", 60, 3)
                for t, k in [(0, 40), (middle, 52), (32, 72)]:
                    data += struct.pack("iiff", t, k, 1, 0)
                (root / f"{middle}.ep").write_bytes(data)
            (root / "refs").write_text("4.ep 16000\n" * 2002)
            (root / "queries").write_text("4.ep 1 0\n5.ep 0 0\n")

            def probe(mode):
                result = subprocess.check_output(
                    [
                        binary,
                        "2",
                        "4",
                        "0",
                        "8",
                        str(mode),
                        "3",
                        "33",
                        "128",
                        "10",
                        "--pressure",
                    ],
                    cwd=root,
                    text=True,
                )
                return [line.split() for line in result.splitlines()[1:]]

            positive, negative = probe(25)
            self.assertEqual(positive[0], "2001")
            self.assertEqual(positive[-3:-1], ["2000", "1"])
            self.assertEqual(negative[0], "0")
            self.assertEqual(probe(0)[1][0], "2002")


if __name__ == "__main__":
    unittest.main()

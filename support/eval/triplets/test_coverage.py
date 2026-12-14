# SPDX-License-Identifier: AGPL-3.0-or-later
"""Candidate gates must apply before choosing the highest-vote result."""

import os
from pathlib import Path
import struct
import tempfile
import unittest

from coverage_eval import evaluate, replay


class Coverage(unittest.TestCase):
    def test_select_surviving_offset(self):
        report = evaluate(
            [
                "header",
                "x.ep 1 0 29 20 1,0,4,125,3,3,4,0,0,3 2,1,6,128,2,2,3,0,1,2",
                "y.ep 0 0 1 1 3,1,4,125,2,3,4,0,0,3",
            ]
        )
        self.assertEqual(report["results"]["control"]["wrong"], 1)
        self.assertEqual(report["results"]["regions3"]["tp"], 1)
        self.assertEqual(report["results"]["regions3"]["fp"], 0)
        self.assertEqual(report["results"]["span188"]["fp"], 0)
        self.assertEqual(report["entries"], 21)
        self.assertEqual(report["visits"], 30)
        self.assertEqual(report["negatives"][0]["case"], "y")

    @unittest.skipUnless(os.getenv("REPLAY"), "build native replay first")
    def test_range_boundary(self):
        binary = Path(os.environ["REPLAY"]).resolve()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data = struct.pack("ii", 60, 3)
            for t, k in [(0, 40), (4, 52), (32, 72)]:
                data += struct.pack("iiff", t, k, 1, 0)
            (root / "x.ep").write_bytes(data)
            (root / "refs").write_text("x.ep 16000\n" * 257)
            (root / "queries").write_text("x.ep 0 0\n")
            for cap, visits, entries in [
                (0, 257, 257),
                (257, 257, 257),
                (256, 0, 0),
                (-256, 257, 0),
            ]:
                result = evaluate(replay(binary, root, cap))
                self.assertEqual(
                    (result["visits"], result["entries"]), (visits, entries)
                )


if __name__ == "__main__":
    unittest.main()

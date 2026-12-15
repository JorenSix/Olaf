# SPDX-License-Identifier: AGPL-3.0-or-later
"""Check all combinations on a triplet whose original hash stays constant."""

import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

from refinement import variants


class Refinement(unittest.TestCase):
    @unittest.skipUnless(os.getenv("REPLAY"), "build native replay first")
    def test_low_anchor_lookup_and_cap(self):
        binary = Path(os.environ["REPLAY"]).resolve()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)

            def trace(name, middle=23, end=20):
                data = struct.pack("ii", 60, 3)
                for t, k in [(0, 15), (8, middle), (end, 38)]:
                    data += struct.pack("iiff", t, k, 1, 0)
                (root / name).write_bytes(data)

            trace("same")
            trace("fine", middle=25)
            trace("near", end=21)
            trace("far", end=22)
            (root / "refs").write_text("same 16000\n" * 2501)
            (root / "queries").write_text("same 0 0\nfine 0 0\nnear 0 0\nfar 0 0\n")
            args = [binary, "2", "4", "0", "0", "126", "124", "33", "128", "11"]
            lines = subprocess.check_output(
                [*args, "--pressure", "2500"], cwd=root, text=True
            ).splitlines()[1:]
            # Unbounded hits, visited postings, truncated ranges.
            counts = [
                tuple(int(line.split()[i]) for i in (0, -3, -2)) for line in lines
            ]
            full = (2501, 2500, 1)
            self.assertEqual(counts, [full, (0, 0, 0), full, (0, 0, 0)])

    def test_grid(self):
        grid = dict(variants())
        self.assertEqual(len(set(grid.values())), 26)
        self.assertEqual(len(grid), 26)
        for policy in grid.values():
            self.assertEqual(policy[:4] + policy[5:], (2, 4, 0, 0, 5, 33, 128, 11))

    @unittest.skipUnless(os.getenv("REPLAY"), "build native replay first")
    def test_independent_fields(self):
        binary = Path(os.environ["REPLAY"]).resolve()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)

            def trace(name, power=4.0, end=47, middle=4, target=41):
                data = struct.pack("ii", 60, 3)
                for t, k, m in [(0, 32, 1), (middle, target, power), (32, end, 1)]:
                    data += struct.pack("iiff", t, k, m, 0)
                (root / name).write_bytes(data)

            trace("same")
            trace("mag6", power=4.1)
            trace("span16", end=48)
            trace("tail24", middle=5)
            (root / "refs").write_text("same 16000\n")
            names = ["same", "mag6", "span16", "tail24"]
            (root / "queries").write_text("".join(f"{n} 0 0\n" for n in names))
            for label, policy in list(variants())[:8]:
                lines = subprocess.check_output(
                    [binary, *map(str, policy), "--pressure"], cwd=root, text=True
                ).splitlines()
                counts = [int(line.split()[0]) for line in lines[1:]]
                self.assertEqual(counts, [int(n not in label) for n in names], label)

            # At exactly eight bins the power comparison still participates.
            trace("same", end=51, target=43)
            trace("outside", end=52, target=43)
            (root / "queries").write_text("same 0 0\noutside 0 0\n")
            for label, expected in [
                ("control", [1, 1]),
                ("within8-mag3+span8", [1, 0]),
            ]:
                policy = dict(variants())[label]
                lines = subprocess.check_output(
                    [binary, *map(str, policy), "--pressure"], cwd=root, text=True
                ).splitlines()
                self.assertEqual([int(line.split()[0]) for line in lines[1:]], expected)


if __name__ == "__main__":
    unittest.main()

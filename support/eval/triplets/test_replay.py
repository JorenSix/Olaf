# SPDX-License-Identifier: AGPL-3.0-or-later
import unittest
from voting import variants, thresholds
from sweep import BASE, classify, metrics, policies


class Replay(unittest.TestCase):
    def test_scoring(self):
        rows = [
            [1, 0, 1, 8, 6],
            [1, 0, 1, 9, 6],
            [2, 0, 3, 0, 10],
            [0, 0, 4, 0, 5],
            [0, 0, 3, 0, 6],
        ]
        self.assertEqual(
            metrics(rows, 6), dict(tp=1, fn=2, identified=2, wrong=1, fp=1, tn=1)
        )
        self.assertEqual(classify(rows[0], 7), "miss")

    def test_compact_policy(self):
        grid = list(variants())
        self.assertEqual(len(set(grid)), len(grid))
        self.assertEqual(len(grid), 28)
        compact = (2, 4, 0, 8, 0, 3, 33, 128, 10)
        self.assertIn(compact, grid)
        self.assertIn(4, thresholds(compact))
        self.assertIn(10, thresholds((*compact[:-1], 7)))

    def test_grid(self):
        variants = set(policies())
        self.assertIn(BASE, variants)
        self.assertIn((2, 6, 0, 7, 0, 3, 33, 128, 1), variants)
        self.assertIn((1, 4, 0, 0, 0, 2, 33, 128, 1), variants)
        self.assertEqual(len(variants), 131)


if __name__ == "__main__":
    unittest.main()

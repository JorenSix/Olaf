# SPDX-License-Identifier: AGPL-3.0-or-later
"""Determinism, scoring and cache tests. No private audio or Olaf binary needed."""

import json
import tempfile
import unittest
import wave
from collections import Counter
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import fft_baseline as baseline


def sources():
    return [
        dict(id=str(i), indexed=i < 100, sha256=str(i), samples=120 * baseline.RATE)
        for i in range(125)
    ]


class BaselineTests(unittest.TestCase):
    def test_seed_and_balance(self):
        cases = list(baseline.plan(sources(), 1000, 42))
        self.assertEqual(cases, list(baseline.plan(sources(), 1000, 42)))
        self.assertNotEqual(cases, list(baseline.plan(sources(), 1000, 43)))
        self.assertEqual(len({q["seed"] for q in cases}), 1000)
        self.assertEqual(len({(q["kind"], q["id"]) for q in cases}), 1000)
        self.assertEqual(Counter(q["id"] for q in cases), {str(i): 8 for i in range(125)})
        for indexed, n in ((True, 80), (False, 20)):
            counts = Counter(q["kind"] for q in cases if q["indexed"] == indexed)
            self.assertEqual(counts, {k: n for k in baseline.CONDITIONS})

    def test_confusion_matrix(self):
        def result(indexed, hit=None, offset=0):
            q = dict(
                next(baseline.plan(sources(), 5, 42)),
                indexed=indexed,
                file="q000000.wav",
                start=baseline.RATE,
            )
            match = dict(path=hit, match_count=10, query_start=0, reference_start=1 + offset)
            return baseline.score(
                q,
                dict(
                    query_duration_seconds=6, query_fingerprints=12, matches=[match] if hit else []
                ),
            )

        rows = [
            result(True, "0", 0.064),
            result(True, "0", 0.065),
            result(True, "1"),
            result(True),
            result(False),
            result(False, "1"),
        ]
        self.assertEqual([r["outcome"] for r in rows], ["tp", "fn", "fn", "fn", "tn", "fp"])
        stats = baseline.summary(rows)
        self.assertEqual(stats["recall"], 0.25)
        self.assertEqual(stats["recording_recall"], 0.5)
        self.assertEqual(stats["false_positive_rate"], 0.5)
        self.assertEqual((stats["wrong_work"], stats["wrong_offset"], stats["no_hit"]), (1, 1, 1))

    def test_cache_seed_and_integrity(self):
        with tempfile.TemporaryDirectory() as tmp:
            args = SimpleNamespace(
                output=Path(tmp) / "report.json",
                folder=Path(tmp) / "music",
                cache_dir=Path(tmp) / "cache",
                references=1,
                queries=5,
                workers=1,
                seed=7,
                evaluate_only=False,
            )

            def audio(path):
                with wave.open(str(path), "wb") as stream:
                    stream.setparams((1, 2, baseline.RATE, 0, "NONE", ""))
                    stream.writeframes(b"\x01\x00" * 10)
                return dict(file=path.name, samples=10, sha256=baseline.checksum(path))

            def select(folder, cache, seed, references, ffmpeg):
                return [
                    dict(audio(cache / f"s{i}.wav"), id=str(i), indexed=i == 0) for i in range(2)
                ]

            with (
                patch.object(baseline.shutil, "which", side_effect=str),
                patch.object(baseline, "run", return_value=SimpleNamespace(stdout="v1", stderr="")),
                patch.object(baseline, "select", side_effect=select),
                patch.object(
                    baseline, "render", side_effect=lambda q, s, d, t: dict(q, **audio(d))
                ),
            ):
                cache, original = baseline.fixture(args)
            args.evaluate_only = True
            self.assertEqual(baseline.fixture(args), (cache, original))
            args.seed = 8
            with self.assertRaisesRegex(ValueError, "no cached fixture"):
                baseline.fixture(args)
            args.seed = 7
            (cache / "q000000.wav").write_bytes(b"corrupt")
            with self.assertRaisesRegex(ValueError, "invalid cached audio"):
                baseline.fixture(args)

    def test_committed_results(self):
        report = json.loads(Path(__file__).with_name("fft_baseline.json").read_text())
        rows = report["results"]
        self.assertEqual(len(rows), 1000)
        self.assertEqual(report["summary"], baseline.summary(rows))
        self.assertEqual(baseline.compare(report, report), {})
        with self.assertRaisesRegex(ValueError, "refusing"):
            baseline.compare(report, dict(report, fixture="different"))
        for k, group in report["conditions"].items():
            self.assertEqual(group, baseline.summary([r for r in rows if r["kind"] == k]))


if __name__ == "__main__":
    unittest.main()

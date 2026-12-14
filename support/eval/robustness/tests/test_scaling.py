"""Small offline fixtures for lookup selection and aggregate reporting."""
import csv
import json
from pathlib import Path
import tempfile
import unittest

from support.eval.robustness import runner, scale_report


class Scaling(unittest.TestCase):
    def test_selective_lookup_is_robust_only(self):
        for strategy in ("olaf", "olaf-lite", "gabor-triplet", "gabor-pair"):
            self.assertNotIn("robust_lookup", runner.settings(strategy, False, None, "ratio_window"))
        self.assertEqual(runner.settings("robust", False, None, "ratio_window"),
                         dict(preset="robust", robust_lookup="ratio_window"))

    def test_report_separates_cohorts_and_rejects_partial_results(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            state = dict(completed=[5000], rejected=0, items=[{}] * 5000,
                         identity=dict(binary="base", ffmpeg="ffmpeg"))
            (root / "state.json").write_text(json.dumps(state))
            row = dict(n=5000, duration={}, kind={}, indexed={}, all=dict(count=114))
            (root / "stage-5000.json").write_text(json.dumps(row))
            for folder, count in (("comparison-5000-ratio_window-build", 114), ("holdout/build", 404)):
                dest = root / folder
                dest.mkdir(parents=True)
                row.update(lookup="ratio_window", binary="build", all=dict(count=count))
                (dest / "summary.json").write_text(json.dumps(row))
            scale_report.export(scale_report.collect(root), root / "report")
            with (root / "report/performance.csv").open() as source:
                self.assertEqual([(r["cohort"], r["count"]) for r in csv.DictReader(source)],
                                 [("scaling", "114"), ("replay", "114"), ("holdout", "404")])
            row["all"]["count"] -= 1
            (dest / "summary.json").write_text(json.dumps(row))
            with self.assertRaises(ValueError):
                scale_report.collect(root)

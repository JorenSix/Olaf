import argparse
import contextlib
import hashlib
import io
import tempfile
import unittest
from collections import Counter
from pathlib import Path
from unittest.mock import patch

from support.eval.robustness import release as r
from support.eval.robustness import rc_pool


def audit(n):
    rows = [dict(group=str(i), id=hashlib.sha256(str(i).encode()).hexdigest(),
                 path=f"/sources/{i}", samples=r.SAMPLES) for i in range(n)]
    return dict(records=rows, prior="prior", identity=dict(seconds=40, ffmpeg="ffmpeg"))


class Release(unittest.TestCase):
    def test_reservation_excludes_both_sides_of_every_candidate(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            (root / "prior.jsonl").write_text('["/a"]\n')
            (root / "unseen.jsonl").write_text('["/b"]\n["/c"]\n["/d"]\n["/e"]\n')
            cache = root / "screening/sketches"
            cache.mkdir(parents=True)
            for name in "abcde":
                binary = cache / (name+".bin")
                binary.write_bytes(name.encode())
                r.save(cache / (name+".json"), dict(key=name, id="a" if name=="e" else name,
                       path="/"+name, samples=r.SAMPLES, sketch=r.checksum(binary)))
            with patch.object(rc_pool.groups, "candidates", return_value=[(1,2,6,0,0)]):
                result = rc_pool.pool(root, "ffmpeg")
            self.assertEqual([x["id"] for x in result["records"]], ["d"])
            (cache/"b.bin").write_bytes(b"changed")
            with self.assertRaises(ValueError):
                rc_pool.pool(root, "ffmpeg")

    def test_lock_matches_candidate(self):
        lock = r.read(Path(r.__file__).with_name("rc-lock.json"))
        self.assertEqual(lock["config"], r.digest(r.CONFIG))
        self.assertEqual(lock["stages"], list(r.STAGES))
        self.assertEqual((lock["query_count"], lock["record_count"]), (3700, 9375))

    @patch.multiple(r, STAGES=(2, 4), POSITIVES=1, NEGATIVES=1)
    def test_no_substitution_after_reservation(self):
        pool = audit(6)
        planned = r.manifest(pool)
        lock = r.selection_digest(planned)
        with self.assertRaisesRegex(ValueError, "expanded"):
            r.verified_selection(pool, pool, lock)
        reviewed = dict(pool, prior="expanded", records=[
            dict(row, path="/new"+row["path"]) for row in pool["records"]])
        plan = r.verified_selection(pool, reviewed, lock)
        self.assertEqual(lock, r.selection_digest(plan))
        self.assertTrue(all(q["path"].startswith("/new") for q in plan["queries"]))
        for field in ("queries", "records", "config"):
            with self.assertRaisesRegex(ValueError, "changed"):
                r.verified_selection(pool, reviewed, dict(lock, **{field:"bad"}))
        for row in reviewed["records"]:
            row["group"] = "linked"
        with self.assertRaisesRegex(ValueError, "linked"):
            r.verified_selection(pool, reviewed, lock)
        reviewed["records"] = []
        with self.assertRaisesRegex(ValueError, "excluded"):
            r.verified_selection(pool, reviewed, lock)

    def test_selected_configuration(self):
        expected = dict(preset="robust", bands_per_octave=36, filter_size_frequency=13,
                        filter_size_time=32, robust_index_triplets=2, robust_query_triplets=5,
                        robust_lookup="adaptive", min_match_count=6, min_score=0.05)
        self.assertEqual({name:r.CONFIG[name] for name in expected}, expected)
        self.assertEqual(r.CONFIG["target_sample_rate"], 16000)
        self.assertEqual(r.CONFIG["audio_step_size"], 128)
        self.assertEqual(r.CONFIG["min_event_point_magnitude"], 1e-5)
        self.assertTrue(r.CONFIG["diagnostic_candidates"])

    def test_check_settings(self):
        opts = dict(robust_index_triplets=2, min_event_point_magnitude=1e-5,
                    robust_lookup="adaptive", diagnostic_candidates=True)
        actual = ("  robust_index_triplets: 2\n  min_event_point_magnitude: 0.00001\n"
                  "  robust_lookup: adaptive\n  diagnostic_candidates: true\n")
        r.check_settings(actual, opts)
        for invalid in [actual.replace(": 2", ": 5"), actual.replace("true", "1"),
                        actual.replace("adaptive", "broad"), actual.split("\n", 1)[1],
                        actual + "robust_lookup: adaptive\n"]:
            with self.assertRaises(ValueError):
                r.check_settings(invalid, opts)

    def test_schedule(self):
        self.assertEqual(r.STAGES, (5000, 7500))
        with self.assertRaisesRegex(ValueError, "9375"):
            r.manifest(audit(9374))
        data = audit(9375)
        data["records"].append(dict(data["records"][0], path="/copy"))
        plan = r.manifest(data)
        data["records"].reverse()
        self.assertEqual(r.manifest(data)["queries"], plan["queries"])
        self.assertEqual(len(plan["records"]), 9375)
        self.assertEqual(sum(row["indexed"] for row in plan["records"]), 7500)
        first = {row["group"] for row in plan["records"][:5000]}
        indexed = {row["group"] for row in plan["records"][:7500]}
        pos = [q for q in plan["queries"] if q["indexed"]]
        neg = [q for q in plan["queries"] if not q["indexed"]]
        self.assertTrue({q["group"] for q in pos} <= first)
        self.assertFalse({q["group"] for q in neg} & indexed)
        self.assertEqual(len({q["group"] for q in neg}), 1000)
        self.assertEqual(len(pos), 2700)
        self.assertEqual(len({q["group"] for q in pos}), 100)
        for queries, sizes in [(pos, {100}), (neg, {37, 38})]:
            cells = Counter((q["kind"], q["strength"], q["duration"]) for q in queries)
            self.assertEqual(len(cells), 27)
            self.assertEqual(set(cells.values()), sizes)

    def test_screening_required(self):
        for data in (audit(5), dict(audit(5), prior=None), dict(audit(5), identity=dict(seconds=240))):
            with self.assertRaises(ValueError):
                r.manifest(data)
        with self.assertRaises(ValueError):
            r.freeze(argparse.Namespace(work_dir=None, groups=Path("."), development_complete=False))

    def test_binary_integrity(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            binary = root / "olaf"
            binary.write_bytes(b"frozen")
            identity = dict(binary=r.checksum(binary))
            r.save(root / "freeze.json", dict(identity=identity, sha256=r.digest(identity)))
            binary.write_bytes(b"modified")
            with self.assertRaisesRegex(ValueError, "binary changed"):
                r.checked(root)

    def test_gate(self):
        plan = r.manifest(audit(9375))

        def classify(q, offset=.064):
            hit = dict(path=q["id"], reference_offset=q["start"]/r.RATE + offset,
                       score=.05, match_count=6, time_factor=q["a"], pitch_factor=q["p"])
            return dict(q, latency_ms=1, **r.metrics.classify(
                q, [hit] if q["indexed"] else [], .05, 6))

        rows = [classify(q) for q in plan["queries"]]
        self.assertTrue(r.evaluate(plan, rows)["passed"])
        rows[0] = classify(plan["queries"][0], .0641)
        self.assertEqual(rows[0]["outcome"], "mislocalized")
        self.assertFalse(r.evaluate(plan, rows)["passed"])
        with self.assertRaises(ValueError):
            r.evaluate(plan, rows[:-1])

    @patch.multiple(r, STAGES=(2, 4), POSITIVES=1, NEGATIVES=1)
    def test_resume(self):
        with tempfile.TemporaryDirectory() as d, contextlib.redirect_stdout(io.StringIO()):
            root = Path(d)
            plan = r.manifest(audit(5))
            cache = {r.digest(q): dict(sha256=q["id"]) for q in plan["queries"]}
            stores, calls = [], []
            db = root / ".olaf/db/data.mdb"
            db.parent.mkdir(parents=True)

            def store(root, batch, env, ffmpeg):
                stores.extend(item["id"] for item in batch)
                db.write_bytes(bytes(len(stores)))
                return [dict(internal_id=item["id"]) for item in batch]

            def query(root, env, q, info):
                calls.append((len(stores), r.digest(q)))
                if len(calls) == 4:
                    raise RuntimeError("interruption")
                return dict(q, **info, latency_ms=1, **r.metrics.classify(q, [], .05, 6))

            with patch.object(r, "checked", return_value=(plan, {"ffmpeg": "ffmpeg"}, "test")), \
                 patch.object(r, "prepare", return_value=cache), patch.object(r, "store", store), \
                 patch.object(r, "query", query):
                with self.assertRaisesRegex(RuntimeError, "interruption"):
                    r.execute(root)
                self.assertFalse((root / "release.json").exists())
                self.assertFalse(r.execute(root))
                self.assertFalse(r.execute(root))
            self.assertEqual(len(stores), 4)
            self.assertEqual(len(calls), 57)
            self.assertEqual(len(set(calls)), 56)
            self.assertEqual(calls[3], calls[4])
            self.assertEqual([key for _, key in calls[:3] + calls[4:29]],
                             [key for _, key in calls[29:]])

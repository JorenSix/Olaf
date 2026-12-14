import array
import hashlib
import json
import random
import shutil
import subprocess as sp
import sys
import tempfile
import unittest
import wave
from pathlib import Path

from support.eval.robustness import audit_cases, corpus, source_groups as groups


class SourceGroups(unittest.TestCase):
    def test_historical_counts_are_immutable(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            run, audit = root / "holdout/build", root / "audit/build"
            run.mkdir(parents=True)
            audit.mkdir(parents=True)
            totals = dict(count=2, positive=1, within_window=0, false_accepts=1)
            corpus.save(run / "summary.json", dict(binary="build", lookup="adaptive", all=totals))
            common = dict(indexed=False, duration=10, kind="original")
            row = dict(common, correct=False, accepted=True, source="a", sha256="q", hit={})
            corpus.save(run / "q.json", row)
            corpus.save(run / "miss.json", dict(row, indexed=True, accepted=False, sha256="b"))
            with self.assertRaises(FileNotFoundError):
                audit_cases.summarize(run)
            corpus.save(audit / "q.json", dict(common, checks=[dict(similarity=.998, shift=0)]))
            data = audit_cases.summarize(run)
            self.assertEqual(data["high_similarity"]["false_accept"], 1)
            self.assertEqual(data["outcomes"], {"miss": 1, "false_accept": 1})

    def test_group_split(self):
        data = {str(i): [dict(group=str(i)), dict(group=str(i))] for i in range(10)}
        labels = {}
        for name in ("blind", "dev"):
            records = corpus.split_groups(data, 42, name, 0.8, "music", [])["records"]
            for row in records:
                labels.setdefault(row["group"], set()).add((name, row["indexed"]))
        self.assertEqual(len(labels), 10)
        self.assertTrue(all(len(assignments) == 1 for assignments in labels.values()))

    @unittest.skipUnless(shutil.which("ffmpeg"), "missing FFmpeg")
    def test_unresolved_family_is_quarantined(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d).resolve()
            records = []
            for n in range(2):
                path = root / f"{n}.wav"
                self.write(path, self.samples(n))
                raw = groups.decode(path, 8, "ffmpeg")
                records.append(dict(path=str(path), id=hashlib.sha256(raw).hexdigest(),
                                    key=str(n), samples=len(raw)//2))
                (root / f"{n}.bin").write_bytes(
                    b"".join(k.to_bytes(4, "little") for k in range(200)))
            safe, excluded, edges = groups.group(records, set(), root, 8, "ffmpeg")
            self.assertEqual(len(excluded), 2)
            self.assertEqual(safe, [])
            self.assertFalse(edges[0]["confirmed"])

    @staticmethod
    def samples(seed):
        rng = random.Random(seed)
        return array.array("h", (rng.randrange(-15000, 15000)
                                for _ in range(10 * corpus.RATE)))

    @staticmethod
    def write(path, samples):
        with wave.open(str(path), "wb") as stream:
            stream.setparams((1, 2, corpus.RATE, 0, "NONE", "not compressed"))
            stream.writeframes(samples.tobytes())

    @unittest.skipUnless(shutil.which("ffmpeg") and shutil.which("cc"), "missing helper tools")
    def test_shift_gain_reencoding_and_prior(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d).resolve()
            files = [root / f"{i}.wav" for i in range(9)]
            base = self.samples(42)
            self.write(files[0], base)
            self.write(files[1], array.array("h", (-x//2 for x in base[18321:])))
            shutil.copyfile(files[0], files[2])
            self.write(files[3], array.array("h", [0]) * len(base))
            for i in range(4, len(files)):
                self.write(files[i], self.samples(i))
            encoded = root / "encoded.wav"
            sp.run(["ffmpeg", "-v", "error", "-i", files[1], "-c:a", "pcm_mulaw", encoded], check=True)
            files.append(encoded)
            inputs = root / "inputs.jsonl"
            inputs.write_text("".join(json.dumps([str(p)]) + "\n" for p in files))
            command = [sys.executable, "-B", "-m", "support.eval.robustness.source_groups",
                       "--seconds", "8", "--work-dir", root / "work", "--sources", inputs]
            sp.run(command, check=True, capture_output=True)
            report = root / "work/groups.json"
            audit = json.loads(report.read_text())
            families = {r["path"]: r["group"] for r in audit["records"]}
            self.assertEqual(len(families), 9)
            self.assertEqual(len(set(families.values())), 6)
            self.assertEqual(families[str(files[0])], families[str(files[1])])
            self.assertEqual(abs(audit["edges"][0]["offset_samples"]), 18321)
            manifest = corpus.scan(root, None, 42, "ffprobe", "dev", .8, "music", report)
            self.assertEqual(manifest["source_audit"], corpus.digest(audit))
            self.assertEqual(len(manifest["records"]), 3)
            prior = root / "prior.jsonl"
            prior.write_text(json.dumps([str(files[1])]) + "\n")
            sp.run([*command, "--prior", prior], check=True, capture_output=True)
            audit = json.loads(report.read_text())
            self.assertEqual({r["path"] for r in audit["records"]},
                             {str(p) for p in files[4:9]})
            prior.write_text(json.dumps([str(files[3])]) + "\n")
            failed = sp.run([*command, "--prior", prior], capture_output=True)
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn(b"unscreened prior", failed.stderr)

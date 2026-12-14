import unittest
import tempfile
import shutil
import struct
import wave
from pathlib import Path
from support.eval.robustness import corpus, metrics, transforms, calibration


class Benchmark(unittest.TestCase):
    def test_roc(self):
        rows = [
            dict(indexed=i % 2 == 0, score=s, localized=i == 0)
            for i, s in enumerate([4, 3, 2, None])
        ]
        curve, summary = metrics.roc(rows)
        self.assertEqual(summary["auc"], 0.75)
        self.assertEqual(curve[-1]["dir"], 0.5)
        self.assertEqual(curve[-1]["tpr"], 1)
        self.assertEqual(summary["eer"], 0.5)

    def test_scale_and_identity(self):
        q = dict(indexed=True, id="123", a=1.1, p=1, start=16000)
        hit = dict(
            path="123",
            match_count=12,
            query_start=10,
            reference_start=12,
            time_factor=1.1,
        )
        self.assertEqual(metrics.classify(q, [hit], 12)["outcome"], "tp")
        self.assertEqual(metrics.classify(q, [hit], 13)["outcome"], "fn")
        self.assertEqual(
            metrics.classify(q, [dict(hit, path="1234")], 0)["outcome"], "wrong"
        )
        self.assertEqual(
            metrics.classify(q, [dict(hit, time_factor=1)], 0)["outcome"],
            "mislocalized",
        )
        self.assertEqual(
            metrics.classify(dict(q, indexed=False), [], 0)["outcome"], "tn"
        )

    def test_fft_window_target(self):
        q = dict(indexed=True, id="a", a=1, p=1, start=16000)
        rows = []
        for delta in (0.008, 0.064, 0.0640625, 0.101, None):
            hits = [] if delta is None else [dict(
                path="a", match_count=10, query_start=0, reference_start=1,
                reference_offset=1 + delta,
            )]
            rows.append(dict(indexed=True, group="a", latency_ms=1,
                             **metrics.classify(q, hits, 6)))
        stats, _ = metrics.summarize(rows)
        self.assertEqual(stats["dir_8ms"], 1 / 5)
        self.assertEqual(stats["dir_64ms"], 2 / 5)
        self.assertEqual(stats["dir_100ms"], 3 / 5)
        self.assertEqual(stats["dir"], 2 / 5)
        self.assertEqual(stats["top5"], 2 / 5)

    def test_strict_support_and_dir(self):
        q = dict(indexed=True, id="a", a=1, p=1, start=16000)
        hit = dict(path="a", score=.6, match_count=6, reference_offset=1.064)
        sparse = dict(hit, score=.9, match_count=5, path="b")
        exact = metrics.classify(q, [sparse, hit], .5, minimum_support=6)
        late = metrics.classify(q, [dict(hit, reference_offset=1.0641)], .5)
        self.assertEqual(exact["outcome"], "tp")
        self.assertEqual(late["outcome"], "mislocalized")
        self.assertFalse(late["top5"])
        curve, _ = metrics.roc([dict(exact, indexed=True), dict(late, indexed=True),
                                dict(indexed=False, score=None)])
        self.assertEqual(curve[-1]["dir"], .5)

    def test_repeatable_positions(self):
        m = dict(seed=42, records=[dict(id="x", samples=160000)])
        a = list(corpus.excerpts(m, [5, 20]))
        self.assertEqual(len(a), 1)
        self.assertEqual(a, list(corpus.excerpts(m, [5])))
        self.assertEqual(len(list(transforms.variants("primary"))), 39)

    @unittest.skipUnless(shutil.which("ffmpeg"), "ffmpeg unavailable")
    def test_seek_one_sample(self):
        with tempfile.TemporaryDirectory() as d:
            src = Path(d) / "odd.wav"
            out = Path(d) / "excerpt.wav"
            with wave.open(str(src), "wb") as stream:
                stream.setparams((1, 2, corpus.RATE, 0, "NONE", "not compressed"))
                stream.writeframes(b"\x01\x00" + bytes(2 * corpus.RATE))
            q = dict(
                next(transforms.variants("original")),
                path=src,
                duration=1,
                guard=0,
                start=1,
            )
            size = transforms.generate(q, out, "ffmpeg", "ffmpeg", 42)
            self.assertEqual(size, corpus.RATE)
            with wave.open(str(out), "rb") as stream:
                self.assertEqual(stream.readframes(1), b"\x00\x00")

    @unittest.skipUnless(shutil.which("ffmpeg"), "ffmpeg unavailable")
    def test_acoustic_timing_and_repeatability(self):
        rate = corpus.RATE
        with tempfile.TemporaryDirectory() as d:
            src = Path(d) / "impulses.wav"
            samples = bytearray(6 * rate * 2)
            for position in (1.5, 4.5):
                struct.pack_into("<h", samples, 2 * round(position * rate), 28000)
            with wave.open(str(src), "wb") as stream:
                stream.setparams((1, 2, rate, 0, "NONE", "not compressed"))
                stream.writeframes(samples)
            for variant in transforms.variants("acoustic,compound"):
                if not variant["kind"].endswith("acoustic"):
                    continue
                with self.subTest(variant=variant):
                    q = dict(variant, path=src, guard=rate, duration=4, start=rate)
                    outputs = [Path(d) / name for name in ("first.wav", "second.wav")]
                    for out in outputs:
                        n = transforms.generate(q, out, "ffmpeg", "ffmpeg", 42)
                        self.assertEqual(n, round(4 * rate / q["a"]))
                    self.assertEqual(*map(corpus.checksum, outputs))
                    with wave.open(str(outputs[0]), "rb") as stream:
                        values = struct.unpack(f"<{n}h", stream.readframes(n))
                    for t, region in ((0.5, range(n // 2)), (3.5, range(n // 2, n))):
                        peak = max(region, key=lambda i: abs(values[i]))
                        # Allow up to 1 ms of delay from the simulation filters.
                        self.assertLessEqual(abs(peak - t * rate / q["a"]), rate / 1000)

    @unittest.skipUnless(shutil.which("ffmpeg"), "ffmpeg unavailable")
    def test_generator(self):
        with tempfile.TemporaryDirectory() as d:
            data = calibration.calibrate(
                dict(ffmpeg="ffmpeg", transform="ffmpeg"),
                [v for v in transforms.variants("endpoints") if v["kind"] == "speed"],
                Path(d),
            )
            self.assertEqual(len(data), 2)

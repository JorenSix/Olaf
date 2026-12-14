"""Offline acoustic capture tests. No device API may be invoked here."""
import argparse
import array
import json
import math
from pathlib import Path
import random
import shutil
import tempfile
import unittest
from unittest import mock

from support.eval.robustness import ota_capture as ota


def tone(hz=730):
    return array.array("h", (
        round(6500 * math.sin(2 * math.pi * hz * i / ota.RATE))
        for i in range(ota.RATE)
    ))


class Capture(unittest.TestCase):
    def test_acoustic_delay_noise_and_echo(self):
        clip = tone()
        rng = random.Random(42)
        signal = array.array("h", [0]) * 937 + ota.stimulus(clip)
        mic = array.array("h", (
            (x // 5) + (signal[i - 111] // 12 if i >= 111 else 0) + rng.randrange(-40, 41)
            for i, x in enumerate(signal)
        ))
        trimmed, stats = ota.align(mic, clip)
        start = 937 + ota.GAP * 2 + ota.PILOT_LENGTH
        self.assertEqual(trimmed, mic[start:start + len(clip)])
        self.assertEqual(stats["drift_ms"], 0)
        self.assertEqual(stats["warnings"], [])

    def test_bad_timing_or_markers(self):
        clip = tone()
        audio = ota.stimulus(clip)
        silence = array.array("h", [0])
        for damaged in (silence * len(audio), audio[:ota.RATE], audio[:ota.RATE]
                        + silence * 200 + audio[ota.RATE:]):
            with self.assertRaises(ValueError):
                ota.align(damaged, clip)

    def test_suppression_warning_keeps_quiet_query(self):
        clip = tone()
        quiet = array.array("h", (v // 100 for v in clip))
        trimmed, stats = ota.align(ota.stimulus(quiet), clip)
        self.assertEqual(quiet, trimmed)
        self.assertIn("suppression", stats["warnings"][0])

    @unittest.skipUnless(shutil.which("ffmpeg"), "ffmpeg unavailable")
    @mock.patch("builtins.print", new=lambda *args, **kwargs: None)
    @mock.patch.object(ota, "build_helper")
    @mock.patch.object(ota, "record")
    def test_dry_run_resume_and_physical_import(self, record, build):
        def loopback(binary, path, temp, ffmpeg, gain):
            self.assertEqual(gain, .0625)
            return ota.read(path), dict(recording_device="fixture", playback_device="fixture")

        record.side_effect = loopback
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            sources = folder / "read-only"
            sources.mkdir()
            records = []
            for hz, indexed in [(440, True), (880, False)]:
                path = sources / f"tone-{hz}.wav"
                ota.write(path, tone(hz) * 4)
                records.append(dict(path=str(path), id=ota.checksum(path),
                                    samples=4 * ota.RATE, indexed=indexed))
            manifest = dict(records=records, seed=42)
            plan = folder / "manifest.json"
            ota.save(plan, manifest)
            args = argparse.Namespace(
                output=folder / "test", manifest=plan, durations="1", positives=1,
                negatives=1, distortions="original", environment="test", player_gain=.0625,
                ffmpeg="ffmpeg", transform_ffmpeg="ffmpeg", capture=False,
            )
            with self.assertRaises(ValueError):
                ota.session(argparse.Namespace(**dict(vars(args), output=sources / "out")))
            ota.session(args)
            build.assert_not_called()
            record.assert_not_called()
            captures = args.output / "captures.json"
            self.assertFalse(captures.exists())
            saved = args.output / "plan.json"
            plan = json.loads(saved.read_text())
            ota.save(saved, dict(plan, helper="unrecognized"))
            with self.assertRaises(ValueError):
                ota.session(args)
            legacy = dict(plan, helper=ota.FIXED_GAIN_HELPER, driver=ota.FIXED_GAIN_DRIVER)
            ota.save(saved, legacy)
            ota.session(args)
            self.assertEqual(json.loads(saved.read_text()), legacy)
            args.capture = True
            ota.session(args)
            ota.session(args)
            self.assertEqual(record.call_count, 2)
            physical = json.loads(captures.read_text())
            rows = list(ota.queries(manifest, [], [], physical))
            self.assertEqual([q["indexed"] for q in rows], [True, False])
            for q in rows:
                self.assertEqual(q["kind"], "physical")
                info = q["capture"]
                self.assertEqual(
                    ota.read(args.output / info["query"]),
                    ota.read(args.output / info["stimulus"]),
                )
                self.assertEqual(q["id"], ota.checksum(q["path"]))
            (args.output / physical[0]["query"]).write_bytes(b"partial")
            with self.assertRaises(ValueError):
                ota.session(args)
            self.assertEqual(record.call_count, 2)

    def test_paired_transformed_controls(self):
        from support.eval.robustness.ota_compare import pairs

        effects = list(ota.variants("ota-endpoints"))
        self.assertEqual(len(effects), 7)
        self.assertEqual({(q["a"], q["p"]) for q in effects}, {
            (1, 1), (.9, .9), (1.1, 1.1), (.9, 1), (1.1, 1), (1, .9), (1, 1.1),
        })
        records = [dict(id="track", indexed=True, samples=20 * ota.RATE)]
        manifest = dict(records=records, seed=42)
        controls, captures = [], []
        for i, effect in enumerate(effects):
            controls.append(dict(effect, strategy="robust", start=0, duration=20, id="track",
                                 indexed=True, sha256=str(i), query_id=f"d{i}", outcome="tp"))
            captures.append(dict(
                reference_id="track", reference_start=0, duration=20, environment="Mac",
                effect=effect["kind"], time_factor=effect["a"], pitch_factor=effect["p"],
                stimulus_sha256=str(i), quality=dict(drift_ms=2, warnings=[]),
            ))
        rows = [dict(row, strategy="robust", query_id=f"p{i}", outcome="fn")
                for i, row in enumerate(ota.queries(manifest, [], [], captures))]
        self.assertEqual(len(set(q["strength"] for q in rows)), 7)
        matches = list(pairs(rows + controls[::-1]))
        self.assertEqual(len(matches), 7)
        for i, row in enumerate(matches):
            self.assertEqual(row["digital_query"], f"d{i}")
            self.assertEqual(row["physical_query"], f"p{i}")
            self.assertEqual(row["drift_ms"], 2)
        controls[1]["sha256"] = "changed"
        with self.assertRaisesRegex(ValueError, "missing checksummed"):
            list(pairs(rows + controls))
        captures[2]["indexed"] = False
        with self.assertRaisesRegex(ValueError, "disagree"):
            list(ota.queries(manifest, [], [], captures))

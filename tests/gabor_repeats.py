"""Check repeated-passage reporting through the CLI using only generated PCM."""
import json
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import wave


def verify(binary, gap=32768):
    with tempfile.TemporaryDirectory() as home:
        root = Path(home)
        (root / ".olaf").mkdir()
        (root / ".olaf/olaf_config.json").write_text('{"preset":"robust"}')
        noise = random.Random(44).randbytes(262144)
        for filename, data in [("ref.wav", noise + bytes(gap) + noise), ("query.wav", noise)]:
            with wave.open(str(root / filename), "wb") as stream:
                stream.setparams((1, 2, 16000, 0, "NONE", ""))
                stream.writeframes(data)

        def cli(*args):
            return subprocess.check_output([binary, *args], cwd=root,
                                           env=dict(os.environ, HOME=home, USERPROFILE=home))

        cli("store", "ref.wav")
        matches = json.loads(cli("query", "--format", "json", "query.wav"))["matches"]
        assert len(matches) == 1, matches
        match = matches[0]
        assert match["ambiguous"] and match["alternative_score"] >= 0.9 * match["score"]
        separation = abs(match["reference_offset"] - match["alternative_reference_offset"])
        assert abs(separation - (len(noise) + gap) / 32000) < 0.008, match


if __name__ == "__main__":
    verify(Path(sys.argv[1]).resolve())

"""Exercise the installed CFFI extension and LMDB with a private test index."""
import os
from pathlib import Path
import tempfile
from unittest.mock import patch

import numpy as np
from olaf import Olaf, OlafCommand


def main():
    rate = 16000
    offset = 512 * 128
    audio = np.random.default_rng(42).standard_normal(rate * 30, dtype=np.float32)
    excerpt = audio[offset:offset + 20 * rate]
    with tempfile.TemporaryDirectory() as home, patch.dict(os.environ, HOME=home):
        Path(home, ".olaf", "db").mkdir(parents=True)
        assert Olaf(OlafCommand.STORE, "reference").do(y=audio)
        hits = Olaf(OlafCommand.QUERY, "excerpt").do(y=excerpt)
        assert hits and hits[0]["path"] == b"reference", hits
        delta = hits[0]["referenceStart"] - hits[0]["queryStart"]
        assert abs(delta - offset / rate) < 0.1, delta
        assert not Olaf(OlafCommand.QUERY, "silence").do(y=np.zeros_like(excerpt))
        for mode in (OlafCommand.EXTRACT_EVENT_POINTS, OlafCommand.EXTRACT_FINGERPRINTS,
                     OlafCommand.EXTRACT_MAGNITUDES):
            assert len(Olaf(mode, "excerpt").do(y=excerpt)) > 0, mode
    print("Python wrapper smoke test passed")


if __name__ == "__main__":
    main()

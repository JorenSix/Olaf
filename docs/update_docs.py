#!/usr/bin/env python3
"""Build a local preview of the same API documentation published from main."""

from pathlib import Path
import shutil
import subprocess


def main():
    root = Path(__file__).resolve().parents[1]
    if not shutil.which("doxygen"):
        raise SystemExit("Install Doxygen to build the API documentation.")
    subprocess.run(["doxygen", "Doxyfile"], cwd=root, check=True)
    index = root / "docs/api/html/index.html"
    if not index.is_file() or not index.stat().st_size:
        raise SystemExit(f"Doxygen did not generate {index}")
    print(index)


if __name__ == "__main__":
    main()

"""Build via uv sync, or compile the extension directly from the repository root."""
import sys

if __name__ == "__main__" and len(sys.argv) == 1:
    from build_cffi import ffibuilder

    ffibuilder.compile(verbose=True)
else:
    from setuptools import setup

    setup(cffi_modules=["build_cffi.py:ffibuilder"])

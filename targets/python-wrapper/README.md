# Python wrapper

From the repository root, run `make lib`, then `cd targets/python-wrapper` and `uv sync --locked`. This builds the CFFI extension in the local uv environment.

Run `uv run --locked python ../../support/test/python_wrapper_smoke.py` to check the native library with a temporary index.

[Full guide](../../docs/source/python-wrapper.md)

# Python wrapper

After [initializing a checkout](build.md), build the shared C library and use [uv](https://docs.astral.sh/uv/) to install the locked dependencies and compile the CFFI extension. You need Make and a C compiler.

```sh
make lib
cd targets/python-wrapper
uv sync --locked
uv run --locked python ../../support/test/python_wrapper_smoke.py
```

The smoke test uses generated audio and a temporary database. It checks indexing, localization, silence rejection and all three extraction commands. Run it again after changing the C library. If you move the checkout, rebuild the library and run `uv sync --locked --reinstall-package python-wrapper` to refresh the extension's library path.

To plot the spectrum and event points, run `uv run --locked python spectrogram_example.py` from the wrapper directory. The first run downloads a librosa example recording.

![Spectrum and event points](../olaf-power-spectrum.webp)

## Index and query

The wrapper uses FFT fingerprints. Place the [example files](getting-started.md) in the wrapper directory and run `uv run --locked python` there. Replace the filenames below with your own recordings. Create `~/.olaf/db` if needed. Use a separate home for experiments to avoid writing to your regular database.

```python
from olaf import Olaf, OlafCommand

Olaf(OlafCommand.STORE, "1051039.mp3").do()
print(Olaf(OlafCommand.QUERY, "1051039_34s-54s.mp3").do())
```

You can also pass a mono NumPy array of 16 kHz `float32` samples to `.do(y=samples)`. Use `EXTRACT_EVENT_POINTS` for frame and bin coordinates, `EXTRACT_FINGERPRINTS` for hashes and `EXTRACT_MAGNITUDES` for spectra.

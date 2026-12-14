# Python wrapper

Run these commands from the repository root in a virtual environment with a C compiler and FFmpeg available.

```sh
make lib
python -m pip install ./targets/python-wrapper
python targets/python-wrapper/setup.py
export PYTHONPATH="$PWD:$PWD/targets/python-wrapper"
export LD_LIBRARY_PATH="$PWD/bin"
python targets/python-wrapper/spectrogram_example.py
```

On macOS set `DYLD_LIBRARY_PATH` to the same directory. The wrapper uses FFT fingerprints. Supply a filename or a mono NumPy array sampled at 16 kHz.

![Spectrum and event points](../olaf-power-spectrum.webp)

## Index and query

```python
from olaf import Olaf, OlafCommand

Olaf(OlafCommand.STORE, "reference.wav").do()
print(Olaf(OlafCommand.QUERY, "excerpt.wav").do())
```

Use `EXTRACT_EVENT_POINTS` for frame and bin coordinates, `EXTRACT_FINGERPRINTS` for hashes and `EXTRACT_MAGNITUDES` for spectra.

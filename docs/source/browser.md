# Olaf in the browser

Zig compiles Olaf to a small (about 75KB) WebAssembly module, `targets/wasm/js/olaf.wasm`, without extra tooling. The module runs in an [AudioWorklet](https://developer.mozilla.org/en-US/docs/Web/API/AudioWorklet) which resamples the audio to 16kHz with [libsamplerate-js](https://github.com/aolsenjazz/libsamplerate-js) and reports matches to the page. A prebuilt module is included; to rebuild it and try the demos:

```bash
zig build web                        # writes targets/wasm/js/olaf.wasm
python3 -m http.server               # serve the repository root
open "http://localhost:8000/targets/wasm/basic.html"       # match microphone input
open "http://localhost:8000/targets/wasm/spectrogram.html" # spectrogram with event points
open "http://localhost:8000/targets/wasm/test.html"        # automated test with a query from the test dataset
```

With [just](https://github.com/casey/just) installed, `just demo`, `just spectrogram` and `just test-page` build the module, serve the repository and open the page; `just` lists the other tasks (build, tests, benchmarks).

The spectrogram demo shows what Olaf extracts: its own spectra of the resampled audio, drawn with WebGL, with the event points on the time block and frequency bin they were found in. It plays the microphone, the test query or a local audio file.

### Compare recordings in the fingerprint inspector

```sh
zig build web-inspector
python3 -m http.server 8000 --bind 127.0.0.1 --directory zig-out/inspector
```

Open [the inspector](http://127.0.0.1:8000) in a browser with WebGL2. Drop a reference and one or more excerpts. Change the reference or switch among the five desktop presets from the toolbar. Olaf analyzes the files in WebAssembly in a worker and keeps the audio in the browser.

The spectra share the available height and use the full width of the window. Select **Focus** or press **F** to hide the toolbar and timeline. Press **F** again to restore them. If the stack is too tall to read at once, scroll between tracks using the track headers or swipe vertically on a touchscreen.

Drag to pan, scroll to zoom, or use the timeline controls. Click the plot to seek and use Play on a track to hear that source. Cyan points and connections support the displayed match. Hover a point to highlight its counterparts and see its source time and frequency in the bottom bar. Click it to pin the highlight. On a focused plot, use the arrow keys to browse visible points, Enter to pin, and Escape to clear.

Matched tracks share reference time. Unaligned tracks show their source times, and the colored bar above a matched spectrum marks the supporting query interval. Robust mode estimates both tempo and pitch factors. The frequency axis always shows the original frequencies, so a pitch shift remains visible. The inspector handles up to eight files, with ten minutes per file and twenty minutes of audio per session.


`node targets/wasm/olaf_wasm_test.mjs` runs the module outside the browser; `zig build test` includes it. Note that the web version does not use a key value store but a list of hashes stored in a header-file (`src/olaf_fp_ref_mem.h`). See below for more info.

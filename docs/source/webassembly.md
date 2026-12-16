# Build the browser demos

Start with a [source checkout](build.md). The classic demos use an AudioWorklet,
a 16 kHz resampler and the [embedded reference](embedded-esp32.md).
The inspector uses a separate worker and analyzes uploaded tracks with all five presets.

```sh
zig build web web-inspector test-web-inspector
node targets/wasm/olaf_wasm_test.mjs
```

The first target updates `targets/wasm/js/olaf.wasm`. To run the classic demos:

```sh
python3 -m http.server 8000 --bind 127.0.0.1 --directory targets/wasm
```

Open [the sample test](http://127.0.0.1:8000/test.html).
For the [inspector](http://127.0.0.1:8001/), serve its build directory separately:

```sh
python3 -m http.server 8001 --bind 127.0.0.1 --directory zig-out/inspector
```

See [Browser demos](browser.md) for the controls.

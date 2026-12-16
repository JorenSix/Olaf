# Embedded Olaf

The ESP32 matcher and classic browser demo search fingerprints compiled into
`src/olaf_fp_ref_mem.h`. To replace the reference, use a [source build](build.md)
and the [sample recording](getting-started.md) in the repository root.

```sh
make mem
zig-out/bin/olaf to_raw 1051039.mp3
bin/olaf_mem store olaf_audio_1051039.raw 1051039 > reference.h
```

Review `reference.h` before replacing the tracked header. After replacement run
`make mem` again so the query uses the new index, then check it with
`bin/olaf_mem query olaf_audio_1051039.raw 1051039`. Rebuild the sketch or browser module too.

## Check the sketches

Install Arduino CLI and the ESP32 board package. Run `just esp32` from the repository root to compile all three sketches without uploading firmware.

The recipe looks for `arduino-cli` on PATH. Set `ARDUINO_TOOLCHAIN_DIR` to the directory containing it or override the executable with `ARDUINO_CLI`. The executable override takes precedence. The sketches were checked with the `esp32:esp32` board package version 3.1.1.

```sh
ARDUINO_TOOLCHAIN_DIR="$HOME/tools/arduino/bin" just esp32
```

## FFT memory and timing

The microphone matcher keeps its FFT feature workspace in static storage, off the task stack. It includes a ring of 12 maximum rows, a candidate bit per bin, the latest spectrum and the peak and fingerprint buffers. The Arduino ESP32 build checks a 30 KiB ceiling. The workspace occupies 30,216 bytes on ESP32. FFT setup, microphone buffers, matching and database storage have separate costs.

At 16 kHz the 256-sample hop advances by 16 ms. Twelve rows cover a nominal 192 ms. The extractor pairs peaks 1–17 hops apart (16–272 ms).

The matcher groups votes by recording and offset. It requires a one-second span and five runs of query anchor timestamps before reporting a pair match. Consecutive hits with the same anchor count once toward coverage. The 50-hit lookup buffer occupies 400 bytes.

Define `OLAF_PROFILE` when compiling the matcher to print the workspace size, minimum free heap and task stack, peak and fingerprint overflow counts and worst block processing time every 1,000 frames. Compare the worst time with the 16,000 µs hop. Timing includes windowing, FFT, extraction and matching, excluding the microphone read and the profiling print.

## Microphone sketches

Connect an INMP441 digital microphone using the I2S pins in the sketch.
Set the network credentials and receiver IP in `esp32_inmp441_wifi_mic`
to check the raw microphone stream over UDP port 3000.
The `esp32_inmp441_olaf` sketch matches locally and blinks an LED on recognition.

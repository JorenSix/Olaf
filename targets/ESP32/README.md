# ESP32

Run `just esp32` at the repository root to compile the minimal sketch, Wi-Fi microphone and on-device matcher.

[Full guide](../../docs/source/embedded-esp32.md)

The recipe looks for `arduino-cli` on PATH. Set `ARDUINO_TOOLCHAIN_DIR` to the directory containing it or override the executable with `ARDUINO_CLI`. The executable override takes precedence. The sketches were checked with the `esp32:esp32` board package version 3.1.1.

```sh
ARDUINO_TOOLCHAIN_DIR="$HOME/tools/arduino/bin" just esp32
```

# Embedded Olaf

Olaf has been tested on the ESP32 microcontroller. Other, similar microcontrollers might work as well. The embedded version does not use a key value store but a list of hashes stored in a `.h` header file. This header file is the fingerprint index.

The 'index' or header file can be created on a computer to contain fingerprints extracted from audio. To create this header file do the following:

```bash
make mem
olaf to_raw your_audio_file.mp3
bin/olaf_mem store olaf_audio_your_audio_file.raw "arandomidentifier" > your_header_file.h
```

To test and debug this header file, use the `mem` version of Olaf on your computer. The ESP32 version is basically the same as the `mem` version, only the audio comes from microphone input and not from a file.

For debugging there are also two conversion commands: `olaf to_raw [--threads n] audio_files...` converts audio to RAW format (`f32le`, mono, at `target_sample_rate`, 16 kHz by default) in the current directory, and `olaf to_wav [--threads n] audio_files...` converts audio to a single channel wav file next to the input. An existing output is kept (and reported as `SKIPPED`) unless `-f` is given.

## Check the sketches

Install Arduino CLI and the ESP32 board package. Run `just esp32` from the repository root to compile all three sketches without uploading firmware.

The recipe looks for `arduino-cli` on PATH. Set `ARDUINO_TOOLCHAIN_DIR` to the directory containing it or override the executable with `ARDUINO_CLI`. The executable override takes precedence. The sketches were checked with the `esp32:esp32` board package version 3.1.1.

```sh
ARDUINO_TOOLCHAIN_DIR="$HOME/tools/arduino/bin" just esp32
```

## FFT memory and timing

The microphone matcher keeps its FFT feature workspace in static storage, off the task stack. It includes a ring of 12 maximum rows, a candidate bit per bin, the latest spectrum and the peak and fingerprint buffers. The Arduino ESP32 build checks a 30 KiB ceiling. The workspace occupies 30,216 bytes on ESP32. FFT setup, microphone buffers, matching and database storage have separate costs.

At 16 kHz the 256-sample hop advances by 16 ms. Twelve rows cover a nominal 192 ms. The extractor pairs peaks 1–17 hops apart (16–272 ms). Rebuild older reference headers with `make mem` and the store command above. Recompile after replacing the header. The classic browser demo uses the same reference and preset.

The matcher groups votes by recording and offset. It requires a one-second span and five runs of query anchor timestamps before reporting a pair match. Consecutive hits with the same anchor count once toward coverage. The 50-hit lookup buffer occupies 400 bytes.

Define `OLAF_PROFILE` when compiling the matcher to print the workspace size, minimum free heap and task stack, peak and fingerprint overflow counts and worst block processing time every 1,000 frames. Compare the worst time with the 16,000 µs hop. Timing includes windowing, FFT, extraction and matching, excluding the microphone read and the profiling print.

## Hardware

Olaf is designed with embedded devices in mind. It has a low memory use and computational requirements which are compatible with e.g. the ESP32 line of microcontrollers devices. Some compatible devices include the [SparkFun ESP32 Thing](https://www.sparkfun.com/products/13907), the [ESP32 based M5 stick C](https://shop.m5stack.com/products/stick-c) or [Arduino Nano RP2040 Connect](https://docs.arduino.cc/hardware/nano-rp2040-connect).

Olaf also needs access to streaming audio. This can be audio read from an SD-card but, more likely, audio from a microphone. Digital microphones have some great features: a low-noise floor, great at picking up omnidirectional sound and inexpensive. Unfortunately they are a pain to setup correctly. Typically they use an [I2S](https://dronebotworkshop.com/esp32-i2s/) bus and if either the microphone datasheet or the platform you use is not well documented the exact parameters for the I2S bus are sometimes unclear and difficult to find and to debug.

A readily available and easy to use MEMS microphone is the INMP441 MEMS Microphone. This tutorial show [how to use the INMP441 microphone with an ESP32](https://dronebotworkshop.com/esp32-i2s/). This microphone is also used by the Olaf ESP32 examples. There are two examples.

## ESP32 INMP441 WiFi Microphone

This small program sends audio from the microphone over WiFi to a computer to listen to the microphone. This is to make sure that the microphone works as expected and the audio samples are correctly interpreted. It validates the I2S settings like buffer sizes, sample rates, audio formats, stereo or mono settings, ...

Note that the SSID, password and receiving computer IP-address need to be configured.

To listen to the incoming audio an UDP port needs to be read and send to a program that can interpret and play or store audio. With [netcat](https://en.wikipedia.org/wiki/Netcat) UDP data can be captured. With [ffmpeg and ffplay](https://ffmpeg.org) audio can be payed or stored. In practice the receiving computer might run this to hear the microphone:

```bash
#for playback
nc -l -u 3000 | ffplay -f f32le -ar 16000 -ac 1  -

#for capturing the audio
nc -l -u 3000 | ffmpeg -f f32le -ar 16000 -ac 1 -i pipe: microphone.wav
```

## ESP32 INMP441 Olaf

This code shows how to match incoming audio from a INMP441 microphone to fingerprints stored in a header file. The embedded version of Olaf does not use a key value store but a list of hashes stored in a `src/olaf_fp_ref_mem.h` header file. This header file is the fingerprint index.

The 'index' or header file can be created on a computer to contain fingerprints extracted from audio. By default it recognizes 'Let It Go' from the Frozen soundtrack. The program reads audio samples and operates on overlapping blocks of audio. The code in `loop()` makes sure that a full block is read and handed over to Olaf for recognition.

Once audio is recognized a callback is ... called. The `olaf_fp_matcher_callback_esp32` callback starts blinking a led during recognition. The ESP32 stops blinking once recognition ends.

To match another audio file, a header file with fingerprints extracted from that audio file needs to be created. This is done as follows:

```bash
git clone --depth 1 https://github.com/JorenSix/Olaf
cd Olaf
#first install the 'regular' Olaf for 'to_raw' support
make && make install
make clean
#Create the 'in memory' version
make mem
#Convert your audio
olaf to_raw your_audio_file.mp3
#extract the fingerprints and write the header file
bin/olaf_mem store olaf_audio_your_audio_file.raw "arandomidentifier" > src/olaf_fp_ref_mem.h
```

By default the `src/olaf_fp_ref_mem.h` is included in the ESP32 code. To test and debug this header file, query the `mem` version of Olaf on your computer: `bin/olaf_mem query olaf_audio_your_audio_file.raw "arandomidentifier"`. The ESP32 version is basically the same as the `mem` version, only the audio comes from a MEMS microphone input in the ESP32 version and not from a file.

Once your are sure that the `mem` version of Olaf works as expected and the INMP441 microphone is tested, the ESP32 version can be deployed on the ESP32 hardware using the Arduino IDE.

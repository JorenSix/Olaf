<img align="right" src="docs/olaf.svg" width="100" height="100" alt="Olaf acoustic snowflake logo">

# OLAF - Overly Lightweight Acoustic Fingerprinting

![Olaf build and test status](https://github.com/JorenSix/Olaf/actions/workflows/make.yml/badge.svg) [![JOSS Paper](https://joss.theoj.org/papers/f5b4572fd51939c2ab8363e561bdb2b7/status.svg)](https://joss.theoj.org/papers/f5b4572fd51939c2ab8363e561bdb2b7)

Olaf identifies recordings from short audio excerpts. The same portable C core runs on desktops, microcontrollers and in browsers.

[Get started](docs/source/getting-started.md) · [Guides](docs/README.md) · [Try the browser demos](https://jorensix.github.io/Olaf/) · [C API](https://jorensix.github.io/Olaf/doxygen/)

## Why Olaf?

- **Large collections** — The default FFT triplets use fast fixed-offset matching at the original tempo and pitch.
- **Modified recordings** — Opt in to the Gabor-based `robust` preset for speed, tempo or pitch changes. See [measurements and trade-offs](docs/source/olaf-v4.md).
- **Small devices** — Use a compiled fingerprint index on ESP32 or run the matcher locally in WebAssembly.

## How it works

Olaf finds peaks in a spectrogram, combines them into fingerprints and looks up matching hashes. Consistent matches identify the recording and locate the excerpt.

![Acoustic fingerprinting pipeline](docs/general_acoustic_fingerprinting_schema.png)

Please be aware of the patents US7627477 B2 and US6990453 and perhaps others. They describe techniques used in algorithms implemented within Olaf. These patents limit the use of Olaf under various conditions and for several regions. Please make sure to consult your intellectual property rights specialist if you are in doubt about these restrictions. If these restrictions apply, please **respect the patent holders rights**. The main aim of Olaf is to serve as a learning platform on efficient (embedded) acoustic fingerprinting algorithms.

![Olaf components](docs/olaf-architecture.svg)

## Authors and licenses

Joren Six developed Olaf at IPEM, Ghent University. Olaf is available under the [GNU Affero General Public License, version 3 or later](LICENSE).

The desktop CLI includes [FFmpeg 9.1](https://ffmpeg.org/), originally written by Fabrice Bellard and developed by the [FFmpeg contributors](https://github.com/FFmpeg/FFmpeg/commits/n9.1/). Olaf uses `libavformat`, `libavcodec`, `libswresample` and `libavutil` for audio decoding, resampling, metadata and previews. This [FFmpeg build](targets/cli/vendored/ffmpeg/README.md) is licensed under the [GNU Lesser General Public License, version 2.1 or later](targets/cli/vendored/ffmpeg/COPYING.LGPLv2.1). See the [pinned source and upstream license notices](https://github.com/FFmpeg/FFmpeg/blob/74e4393595cf2b5857f0da925c4e0dd74ea306e5/LICENSE.md).

### Other libraries

Olaf vendors [gbr](src/vendored/gbr/UPSTREAM.md), Joren Six’s ANSI C port of the original C++ Gaborator library by Andreas Gustafsson. [Gaborator](https://gaborator.com/) · [Vendored license and attribution](src/vendored/gbr/NOTICE)

* [PFFFT](https://github.com/bungee-audio-stretch/pffft/tree/67a4a6a113179ab4ac398298f46fce8dd60498dc), a BSD-licensed FFT library by [Julien Pommier](https://github.com/julienpommier) and contributors. Olaf vendors revision `67a4a6a` from [Bungee Audio](https://github.com/bungee-audio-stretch)'s mirror and retains two allocation checks in `pffft_new_setup`.
* [LMDB](https://symas.com/lmdb/) [Lightning Memory-Mapped Database](https://en.wikipedia.org/wiki/Lightning_Memory-Mapped_Database), a fast key value store with a permissive software license (the OpenLDAP Public License) by Howard Chu.
* [Hash table](https://github.com/fragglet/c-algorithms) and dequeue by Simon Howard, ISC license
* [libsamplerate-js](https://github.com/aolsenjazz/libsamplerate-js) the browser based version of Olaf uses a WASM build of an audio resampling library [SRC](http://www.mega-nerd.com/SRC/) which is BSD licensed. `libsamplerate-js` is MIT licensed.

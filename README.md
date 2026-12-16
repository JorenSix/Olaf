<img align="right" src="docs/olaf.svg" width="100" height="100" alt="Olaf acoustic snowflake logo">

# OLAF - Overly Lightweight Acoustic Fingerprinting

![Olaf build and test status](https://github.com/JorenSix/Olaf/actions/workflows/make.yml/badge.svg) [![JOSS Paper](https://joss.theoj.org/papers/f5b4572fd51939c2ab8363e561bdb2b7/status.svg)](https://joss.theoj.org/papers/f5b4572fd51939c2ab8363e561bdb2b7)

Olaf identifies recordings from short audio excerpts. The same portable C core runs on desktops, microcontrollers and in browsers.

## Install Olaf on desktop

Olaf is a single executable for macOS, Linux (glibc) and Windows on x86-64 and ARM64.
It decodes audio and mixes it down to mono internally. No separate codecs or runtime are needed.

Run this in Bash on macOS or Linux, or in Git Bash on Windows.

```bash
curl -fsSL https://jorensix.github.io/Olaf/install.sh | bash
```

The [installer](docs/install.sh) puts the latest stable release in `~/.local/bin`.
Run the `export PATH` command if prompted, then check with `olaf help`.
You can also [download and extract a release](https://github.com/JorenSix/Olaf/releases/latest).
In PowerShell, run `.\olaf.exe help` from the extracted folder.

## Get started

In an empty folder, download a recording and a 20-second excerpt from the Panako test dataset.
Index the full recording with `store`, then identify the excerpt with `query`.

```bash
curl -fsSLO https://0110.be/releases/Panako/Panako-test-dataset/reference/1051039.mp3
curl -fsSLO https://0110.be/releases/Panako/Panako-test-dataset/queries/1051039_34s-54s.mp3
olaf store 1051039.mp3
olaf query 1051039_34s-54s.mp3
```

The first match should name `1051039.mp3`. Subtract `query_start` from `reference_start`
to find where the excerpt begins, about **34 seconds** into the recording.

For your own collection, run `olaf store music/` once, then `olaf query excerpt.mp3`
for each clip. Run `olaf` without arguments to browse files interactively.

[Getting started and troubleshooting](docs/source/getting-started.md) · [Command line](docs/source/cli.md) · [Browser demos](https://jorensix.github.io/Olaf/) · [Guides](docs/README.md) · [Build from source](docs/source/build.md) · [C API](https://jorensix.github.io/Olaf/doxygen/)

## Patent advisory

Please be aware of the patents US7627477 B2 and US6990453 and perhaps others. They describe techniques used in algorithms implemented within Olaf. These patents limit the use of Olaf under various conditions and for several regions. Please make sure to consult your intellectual property rights specialist if you are in doubt about these restrictions. If these restrictions apply, please **respect the patent holders rights**. The main aim of Olaf is to serve as a learning platform on efficient (embedded) acoustic fingerprinting algorithms.

## Authors and licenses

Joren Six developed Olaf at IPEM, Ghent University. Olaf is available under the [GNU Affero General Public License, version 3 or later](LICENSE).

The desktop CLI includes [FFmpeg 9.1](https://ffmpeg.org/), originally written by Fabrice Bellard and developed by the [FFmpeg contributors](https://github.com/FFmpeg/FFmpeg/commits/n9.1/). Olaf uses `libavformat`, `libavcodec`, `libswresample` and `libavutil` for audio decoding, resampling, metadata and previews. This [FFmpeg build](targets/cli/vendored/ffmpeg/README.md) is licensed under the [GNU Lesser General Public License, version 2.1 or later](targets/cli/vendored/ffmpeg/COPYING.LGPLv2.1). See the [pinned source and upstream license notices](https://github.com/FFmpeg/FFmpeg/blob/74e4393595cf2b5857f0da925c4e0dd74ea306e5/LICENSE.md).

### Other libraries

Olaf vendors [gbr](src/vendored/gbr/UPSTREAM.md), Joren Six’s ANSI C port of the original C++ Gaborator library by Andreas Gustafsson. [Gaborator](https://gaborator.com/) · [Vendored license and attribution](src/vendored/gbr/NOTICE)

* [PFFFT](https://github.com/bungee-audio-stretch/pffft/tree/67a4a6a113179ab4ac398298f46fce8dd60498dc), a BSD-licensed FFT library by [Julien Pommier](https://github.com/julienpommier) and contributors. Olaf vendors revision `67a4a6a` from [Bungee Audio](https://github.com/bungee-audio-stretch)'s mirror and retains two allocation checks in `pffft_new_setup`.
* [LMDB](https://symas.com/lmdb/) [Lightning Memory-Mapped Database](https://en.wikipedia.org/wiki/Lightning_Memory-Mapped_Database), a fast key value store with a permissive software license (the OpenLDAP Public License) by Howard Chu.
* [Hash table](https://github.com/fragglet/c-algorithms) and dequeue by Simon Howard, ISC license
* [libsamplerate-js](https://github.com/aolsenjazz/libsamplerate-js) the browser based version of Olaf uses a WASM build of an audio resampling library [SRC](http://www.mega-nerd.com/SRC/) which is BSD licensed. `libsamplerate-js` is MIT licensed.

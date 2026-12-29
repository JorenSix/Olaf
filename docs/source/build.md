# Build Olaf from source

To run a prebuilt CLI, follow [Getting started](getting-started.md).
For development, install Git and [Zig 0.17.1](https://ziglang.org/download/).

```sh
git clone --recurse-submodules --shallow-submodules https://github.com/JorenSix/Olaf
cd Olaf
zig build
zig-out/bin/olaf help
```

In an existing checkout run `git submodule update --init --depth 1` before building.
Run development commands from the repository root. To use the local executable
in the [CLI examples](cli.md), run `export PATH="$PWD/zig-out/bin:$PATH"`.

## Build targets

| Command | Result |
| --- | --- |
| `zig build -Doptimize=fast` | Optimized desktop CLI |
| `zig build -Dtarget=x86_64-linux-musl -Dcpu=baseline+avx2 -Doptimize=fast --prefix zig-out/x86_64-avx2` | Linux CLI for x86-64 CPUs with AVX2 |
| `zig build -Dgabor=false` | FFT-only CLI |
| `zig build -Dtarget=x86_64-windows-gnu -Doptimize=small` | Windows executable in `zig-out/bin` |
| `make compile_core` | Standalone raw PCM CLI in `bin/olaf_core` |
| `make lib` | Shared library for [C](c-api.md) and [Python](python-wrapper.md) |
| `make mem` | Header generator for [embedded matching](embedded-esp32.md) |

The last three targets need a host C compiler and Make. See the [WebAssembly builds](webassembly.md)
and [Cosmopolitan launcher](../../targets/ape/README.md) for other targets.

Run `olaf config` to check the active Sven kernels. Baseline x86-64 CLI builds
include both portable and AVX2 implementations of channel mixing and code
comparison. Olaf selects AVX2 at startup when the processor and operating
system support it. Apple silicon uses NEON.

Use `-Dcpu=baseline` for an x86-64 binary that also runs on older machines.
Explicitly targeting AVX2 allows the compiler to use it throughout the program
and requires AVX2 at runtime.

![Olaf components and the portable C core](../olaf-architecture.svg)

## Preview documentation

Edit the Markdown guides in `docs/source/` and the index in `docs/README.md`.
The landing page uses `docs/home.html`. Edit API comments in the C sources.
Install Python 3, Pandoc, Doxygen and just, then run:

```sh
just docs
python3 -m http.server 8000 --bind 127.0.0.1 --directory zig-out/site
```

Open [the local site](http://127.0.0.1:8000/). The HTML in `docs/html/` is generated
from Markdown. Keep rebuilt WebAssembly binaries out of documentation commits.
Pages publishes from `main`.

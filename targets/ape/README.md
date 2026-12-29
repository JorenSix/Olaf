# Experimental Cosmopolitan builds

The [GitHub workflow](../../.github/workflows/cosmopolitan.yml) runs on manual dispatch and through the tag release workflow. Its `olaf-cosmopolitan` artifact contains three tarballs.

* **olaf_cli-cosmopolitan.tar.gz** includes `olaf.com`, the complete Zig CLI.
  Run it from Bash with `./olaf.com help`. Audio decoding is built in. The launcher includes native Linux (static musl), macOS
  and FreeBSD binaries for x86-64 and ARM64, plus Windows, OpenBSD and
  NetBSD for x86-64. The pinned runtime limits ARM64 to the first three
  systems (see cosmocc's `libc/dce.h`). Windows, FreeBSD and NetBSD are
  untested. The BSD builds use the host's dynamic loader and libc.
  All of these share one copy of the network for the `sven` preset, which they
  read from `olaf.com`. Keep that file where it is while Olaf runs.
* **olaf_cli-openbsd-x86_64.tar.gz** contains a native OpenBSD executable with its
  own copy of the network, for programs that need to launch Olaf without a shell.
* **libolaf-cosmopolitan.tar.gz** includes the C headers, two static libraries
  and `cosmo/olaf-core.com`, the directly linked raw audio CLI. Keep
  `lib/.aarch64/libolaf.a` beside `lib/libolaf.a`. Cosmocc selects both
  automatically when linking a program.

## Build and test

Use the repository's Zig 0.17.1, Python 3, Bash and
[cosmocc 4.0.2](https://cosmo.zip/pub/cosmocc/cosmocc-4.0.2.zip).
Unpack the verified toolchain into a directory without spaces and prepend
its bin directory to PATH. The workflow pins the archive SHA-256.

```bash
zig build ape ape-core
zig-out/bin/olaf.com help
cosmocc -Izig-out/cosmo/include example.c zig-out/cosmo/lib/libolaf.a -o example.com

# The functional suite uses the normal Olaf dataset and ffmpeg.
zig build test-ape

# Standalone cache, configuration and raw fingerprint matching checks.
ffmpeg -loglevel error -f lavfi -i 'anoisesrc=r=16000:d=25:seed=123' -f f32le test.raw
bash targets/ape/smoke.sh zig-out test.raw
```

The C executable accepts mono 16 kHz little-endian float32 PCM. Use a
separate database for this experiment. LMDB lock layouts vary between
libcs and Cosmopolitan 4.0.2 lacks robust process-shared mutex recovery.
Avoid concurrent writers and do not share this database with the Zig CLI.

```bash
(
  export HOME="$PWD/cosmo-home"
  mkdir -p "$HOME/.olaf/db"
  zig-out/cosmo/olaf-core.com store test.raw reference.mp3
  zig-out/cosmo/olaf-core.com query test.raw reference.mp3
)
```

## OpenBSD amd64

Use `./olaf.com help` from the default OpenBSD shell or `/bin/sh ./olaf.com help`
from other shells. This works on 7.8 and 8.0 with the system tools. The raw `olaf-core.com` still requires Cosmopolitan's
runtime and is unsupported on these releases.

OpenBSD rejects the pinned APE loader. Before the shell encounters any NUL
bytes, a short header reads a fixed-size shell script from the ZIP comment.
It verifies and runs the uncompressed OpenBSD member using the same cache as
the other platforms. Repacking or editing the ZIP comment breaks this path.
The workflow corrupts the cached program and verifies recovery and audio
matching, also with `sven`, in both OpenBSD guests.

## How the launcher works

Cosmocc links the C launcher with a freestanding Zig SHA-256 function for
each architecture. ARM builds reserve x18 and x28 as required by the
Cosmopolitan ABI. Python appends the nine Zig executables to the APE ZIP.
The loader selects the CPU and the launcher selects the OS at runtime.
The native CLI retains its existing process, thread, socket and terminal
implementations. A direct Zig CLI port would also need to adapt those
interfaces and Zig's startup code.

The launcher verifies the selected executable against its compiled digest
and installs it atomically under `$HOME/.olaf-ape/`. This directory must be
private and allow execution. Old entries can be removed between runs.
`OLAF_APE_PATH` points the CLI at the outer file for help dates and adjacent
configuration. The home configuration continues to take precedence.

Programs spawning an APE directly may need an [APE loader](https://github.com/jart/cosmopolitan/blob/master/tool/cosmocc/README.md).
On Apple Silicon, put the official loader on PATH before running
`zig build test-ape`. Otherwise the self-bootstrapping shell stub invokes
the system compiler and can fail when the suite explicitly empties TMPDIR.

```bash
mkdir -p .zig-cache/ape-loader
cc -w -O -o .zig-cache/ape-loader/ape "$(dirname "$(command -v cosmocc)")/ape-m1.c"
export PATH="$PWD/.zig-cache/ape-loader:$PATH"
```

On OrbStack with Rosetta, the x86-64 loader can crash before main. Use an
ARM64 Linux build of qemu-x86_64-static and the toolchain's x86-64 loader
inside Linux for the emulated smoke test.

```bash
bash targets/ape/smoke.sh zig-out test.raw qemu-x86_64-static /path/to/ape-x86_64.elf
```

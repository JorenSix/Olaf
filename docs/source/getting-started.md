# Getting started

The desktop CLI is written in Zig. It parses command arguments, loads [runtime settings](configuration.md) and invokes FFmpeg to decode and resample files. The portable C core extracts and matches fingerprints. Install both `ffmpeg` and `ffprobe` on PATH. Fragmented queries use `ffprobe` for durations.

To install ffmpeg on a Debian like system: `apt-get install ffmpeg`. On macOS `ffmpeg` can be installed with [homebrew](https://brew.sh/) by calling `brew install ffmpeg`.


### Compilation

To compile Olaf for traditional computers, [Zig 0.17.1](https://ziglang.org/download/) is used: the default `make` target simply calls `zig build`. Make sure Zig and `ffmpeg` are installed. Compilation and installation:

```bash
#sudo apt-get install ffmpeg

git clone https://github.com/JorenSix/Olaf
cd Olaf
make
sudo make install
```

By default, a directory named `.olaf` is created in the current user home directory. The command line binary is installed to `/usr/local/bin/olaf`, which is assumed to be on the user's path.

The Makefile additionally contains `gcc` based targets (C11 standard) for special purposes: `make compile_core` builds the standalone C core binary `bin/olaf_core`, `make lib` builds the shared library used by the python wrapper, `make mem` builds the in-memory version `bin/olaf_mem` used to generate embedded fingerprint headers and `make web` builds the browser WebAssembly module (via `zig build web`). Note that `zig build` compiles the C core with stricter flags (`-Wextra -Werror=return-type -fPIC`) than the gcc targets (`-W -Wall -pedantic`).

### Upgrading to Olaf 3.4.0

Olaf now embeds [LMDB 1.0.4](https://git.openldap.org/openldap/openldap/-/tree/LMDB_1.0.4/libraries/liblmdb).
The [on-disk format changed](http://www.lmdb.tech/doc/upgrading.html). This affects the CLI, REST server, Python wrapper and Cosmopolitan builds that use LMDB. The fingerprint algorithm and in-memory indexes are unchanged.

Stop all readers and writers and back up the entire database directory. Keep your old binary and database together for rollback. Use a fresh directory or Docker volume for the new index. Never share a database between the two versions.

**Reindex from audio** by setting `db_folder` to an empty directory in `olaf_config.json` and running `olaf store` with the original references and fingerprint settings.

**To retain an existing index**, use LMDB 0.9's `mdb_dump` and LMDB 1.0's `mdb_load` on the same host. The example uses the default database location. Adjust the tool paths and directory for your installation. Run these commands in a shell that stops on errors.

```sh
set -e
old="$HOME/.olaf/db"
new="$HOME/.olaf/db-1.0"
mkdir "$new"
dump=$(mktemp)
/path/to/lmdb-0.9/mdb_dump -a -f "$dump" "$old"
/path/to/lmdb-1.0/mdb_load -f "$dump" "$new"
```

The `-a` option exports both named databases. Set `db_folder` to the new directory, then check `olaf stats` and query a known recording before resuming service. Keep the backup until you have verified the results. For Docker, migrate the volume's `/data/db` directory offline and mount the new volume at `/data`.

### Compilation with Zig

Zig can also be invoked directly. Zig is a programming language which also ships with a c compiler. In this project Zig is employed as an easy to use cross-compiler.

`build.zig` defines the build steps. The package manifest `build.zig.zon` records the Olaf version, minimum Zig version, packaged paths and pinned dependencies. Choose the algorithm at runtime through [Olaf configuration](configuration.md). On an Apple Silicon Mac, a native build looks like this.

```bash
zig build
file zig-out/bin/olaf # Mach-O 64-bit executable arm64
```

The power of Zig is, however, more obvious when an other target is provided. For a list of platforms, please consult the output of `zig targets`. To build a windows executable run the following commands.

```bash
zig build -Dtarget=x86_64-windows-gnu -Doptimize=small
file zig-out/bin/olaf.exe # PE32+ executable (console) x86-64, for MS Windows
```

Download [olaf.com](https://github.com/JorenSix/Olaf/releases/latest/download/olaf.com) for the experimental single-file CLI. On Unix, run `chmod +x olaf.com` and `./olaf.com help`. It caches the native CLI in `~/.olaf-ape/` and requires FFmpeg for audio decoding. See [Cosmopolitan builds](../../targets/ape/README.md) for platforms and build instructions.

Zig also supports WebAssembly as a target platform. The browser module, with the memory db, is built with `zig build web` (see [Olaf in the browser](browser.md)). Passing a WebAssembly target installs the same module:

```bash
zig build -Dtarget=wasm32-wasi-musl
file zig-out/bin/olaf.wasm #WebAssembly (wasm) binary module version 0x1 (MVP)
```


Olaf has been designed with a UNIX like environment in mind but also works on Windows thanks to the Zig cross compilation. It is less tested on Windows.

Next, [index and query recordings](cli.md).

# Working on Olaf

Olaf identifies recordings from audio excerpts. Start with the [guides](docs/README.md)
and the README in the target you are changing. Run commands from the repository root.

## Architecture and compatibility

- Keep the shared core in `src/` portable C11 and memory-efficient on 32-bit devices.
  Use per-instance state, explicit ownership and paired `_new` / `_destroy` calls.
  Keep file-level parallelism in Zig. Document public C interfaces with Doxygen.
- Name first-party C structures `Olaf_Concept` or `Olaf_Subsystem_Concept`, including
  private helpers. Keep private structures out of the public Doxygen index.
- The desktop CLI lives in `targets/cli/`. See [runtime selection](docs/source/configuration.md).
  `olaf_cli_config.zig` resolves presets and overrides. `olaf_cli_core.zig` maps C settings.
  `olaf_cli_session.zig` checks extraction profiles and dispatches to the C pipelines.
- Preserve the default FFT triplets and legacy pair hashes. The FFT path uses
  `olaf_stream_processor.c`. Gabor presets use `olaf_gabor.c` and `olaf_geometry.c`.
  Both paths share PFFFT. Third-party code lives in `src/vendored/`
  (LMDB, PFFFT, c-algorithms, gbr): keep pinned files and attribution, and add new
  include dirs to every build listed in its README.
- Check database and cache compatibility before changing extraction or packing.
  Update defaults, CLI mapping, JSON schema, example and parity tests together.
  Desktop uses LMDB. Embedded and classic browser matching use in-memory fingerprints.
- Register commands in `targets/cli/olaf_cli.zig` and follow the existing
  `olaf_cli_commands/` modules. Keep `rest/` independent of the CLI and C core.
  Keep the optional REST UI in `ui/` and the browser inspector in `targets/wasm/inspector/`.
- Preserve license notices and the [README](README.md) patent advisory.

## Build and verification

Prefer Zig 0.17.1 for build changes. Keep Make targets working and update
`build.zig.zon`, workflows and packaging when moving files. Run `just` for shortcuts.

| Change | Checks |
| --- | --- |
| Core or CLI | `zig build`, `zig build test --summary all` |
| C pipeline | `make test`, `make mem`, `zig build -Dgabor=false`, `python3 support/test/run_v4_tests.py` |
| Browser | `zig build web web-inspector test-web-inspector`, `node targets/wasm/olaf_wasm_test.mjs` |
| Embedded | `just esp32` compiles all sketches. See [toolchain settings](targets/ESP32/README.md). |
| Python | `make lib`, then use `uv sync --locked` and the smoke test in the [wrapper guide](docs/source/python-wrapper.md) |
| Documentation | `just docs` builds the Pages artifact in `zig-out/site/` with Pandoc, Doxygen and Zig |

Use an isolated HOME for manual store and query tests. The Zig suite downloads
fixtures into `dataset/`. Check for skips when FFmpeg, ffprobe, Node or fixtures
are missing. Review [test instructions](support/test/README.md) before updating
goldens. Keep external datasets read-only and experiment outputs outside Git.

Edit guides in `docs/source/` and the homepage in `docs/home.html`. Keep generated
site files out of commits. Pages deploys from `main` through GitHub Actions.

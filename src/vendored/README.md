# Vendored dependencies

Third-party C code that Olaf compiles in. Doxygen skips this directory, so do
not add Olaf documentation here. Olaf's own code includes these headers by name
(`#include "pffft.h"`): each build adds `src/vendored/lmdb`, `src/vendored/pffft`
and `src/vendored/c-algorithms` to the include path, and `src/vendored/gbr/src`
for Gabor builds. Those builds are `build.zig`, the `Makefile`,
`targets/ape/core.sh`, `targets/python-wrapper/build_cffi.py`,
`targets/ESP32/setup_arduino_patch.py` and the scripts in `support/test/`.

| Directory | Upstream | Pinned version | Local changes |
| --- | --- | --- | --- |
| `lmdb/` | [LMDB](https://git.openldap.org/openldap/openldap/-/tree/LMDB_1.0.4/libraries/liblmdb) (`mdb.c`, `midl.c`) | tag `LMDB_1.0.4` | `olaf.patch`: Cosmopolitan support in `mdb.c` |
| `pffft/` | [PFFFT](https://github.com/bungee-audio-stretch/pffft/tree/67a4a6a113179ab4ac398298f46fce8dd60498dc) | commit `67a4a6a` | `olaf.patch`: allocation failure checks in `pffft_new_setup` |
| `c-algorithms/` | [c-algorithms](https://github.com/fragglet/c-algorithms) by Simon Howard (`hash-table`, `queue`) | before the December 2024 reformat | Doxygen comments on struct fields, explicit casts |
| `gbr/` | [gbr](https://github.com/JorenSix/gbr) | `v0.1.1` | None. Verify against the hashes in `gbr/UPSTREAM.md` |

Licenses: LMDB uses the OpenLDAP Public License (`lmdb/LMDB-LICENSE`,
`lmdb/LMDB-COPYRIGHT`). PFFFT uses the FFTPACK BSD-style license in `pffft/pffft.h`.
c-algorithms uses the ISC-style license in each file. gbr: see `gbr/LICENSE` and
`gbr/NOTICE`.

LMDB is only used by desktop builds. Embedded and browser builds use the
in-memory fingerprint store. gbr is only compiled for Gabor builds
(`-Dgabor=true`, the desktop default) and uses Olaf's PFFFT.

## Updating

1. Check upstream for a newer tag or commit than the pinned version above.
2. Replace the files with the upstream ones, then run `patch -p1 < olaf.patch`
   inside the directory. If it no longer applies, port the change by hand and
   regenerate the patch with `diff -u`.
3. Run the build and test checks in `AGENTS.md` and update the table above.

Last checked on 2026-12-14. LMDB, PFFFT and gbr were on their latest upstream
versions. c-algorithms upstream has since been reformatted and gained a test
hook for other value types, with no fixes that matter for Olaf's `void *` use,
so it was not updated.

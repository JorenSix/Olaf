#!/usr/bin/env python3
"""Vendor the pinned gbr release from a local checkout, or verify it offline."""

import argparse
import hashlib
from pathlib import Path

DEST = Path(__file__).resolve().parents[1] / "vendor" / "gbr"
VERSION = "v0.1.1"
COMMIT = "9532a3fdca5bea90eaf0c6c8d0aa5548e2be5477"
TREE = "77310a0335f03ee738c7c55a3aac826bffedca9a"
LICENSES = {
    "LICENSE": "be3f7b28e564e7dd05eaf59d64adba1a4065ac0e",
    "NOTICE": "f3d2c0fc8435950c5264bd582b90f2a794242112",
}
MODULES = "analyze analyzer fft grid kernel math olaf_fft resample scale vector".split()
FILES = sorted(["src/gbr.h", "src/gbr_config.h"] + [
    f"src/gbr_{module}.{ext}" for module in MODULES for ext in ("c", "h")
])


def git_id(kind, data):
    return hashlib.sha1(f"{kind} {len(data)}\0".encode() + data).digest()


def read_release(root):
    # A release branch may have a different commit ID from the tagged merge.
    # Check every byte against the actual Git tree and license blob identities.
    data = {}
    for path in [*LICENSES, *FILES]:
        file = root / path
        if not file.is_file() or file.is_symlink():
            raise SystemExit(f"Missing regular file: {file}")
        data[path] = file.read_bytes()
    for path, digest in LICENSES.items():
        if git_id("blob", data[path]).hex() != digest:
            raise SystemExit(f"Unexpected {root / path}")
    tree = b"".join(
        b"100644 " + Path(path).name.encode() + b"\0" + git_id("blob", data[path])
        for path in FILES
    )
    if git_id("tree", tree).hex() != TREE:
        raise SystemExit(f"{root}/src differs from gbr {VERSION}")
    return data


def provenance(data):
    sums = "".join(f"{hashlib.sha256(data[p]).hexdigest()}  {p}\n" for p in sorted(data))
    return f"""# gbr {VERSION}

The [upstream release](https://github.com/JorenSix/gbr/tree/{COMMIT}) is pinned to
commit `{COMMIT}` and source tree `{TREE}`.
All 22 sources and headers plus LICENSE and NOTICE are unmodified. Olaf supplies
PFFFT. The upstream vendor directory, build products and examples are excluded.

Verify offline from the Olaf root with `python3 scripts/update_gbr.py --check`.
To refresh from a matching checkout run
`python3 scripts/update_gbr.py --source ../cgaborator --version {VERSION}`.
A version upgrade requires reviewing the allowlist and Git identities in the script.

## SHA-256

```text
{sums}```
""".encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--source", type=Path)
    parser.add_argument("--version", choices=[VERSION], default=VERSION)
    args = parser.parse_args()
    data = read_release(DEST if args.check else args.source)
    data["UPSTREAM.md"] = provenance(data)
    for path in DEST.rglob("*"):
        if path.is_symlink() or (path.is_file() and path.relative_to(DEST).as_posix() not in data):
            raise SystemExit(f"Unexpected vendored path: {path}")
    if args.check:
        if (DEST / "UPSTREAM.md").read_bytes() != data["UPSTREAM.md"]:
            raise SystemExit("Incorrect gbr provenance or SHA-256 checksums")
    else:
        for path in data:
            dest = DEST / path
            if dest.exists() and dest.read_bytes() != data[path]:
                raise SystemExit(f"Review existing changes before replacing {dest}")
        (DEST / "src").mkdir(parents=True, exist_ok=True)
        for path, content in data.items():
            (DEST / path).write_bytes(content)
    print(f"Verified gbr {VERSION} ({len(data)-1} upstream files)")


if __name__ == "__main__":
    main()

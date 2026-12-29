"""Pack native Zig executables into one Cosmopolitan launcher."""
import hashlib
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

Path = pathlib.Path


# OpenBSD ksh rejects NULs even in the APE's initial quoted string. Execute
# the fixed-size ZIP comment before ksh reads any binary data. Keep the APE
# signature, PE pointer at byte 60 and all loader offsets unchanged.
OPENBSD = 'payload/openbsd-x86_64'
PREFIX = b"""MZqFpD=''
eval "${SH_VERSION:+$(tail -c1024 "$0")}"
:<<J
"""


def openbsd_bootstrap(exe, archive):
    info = archive.getinfo(OPENBSD)
    end = info.header_offset + len(info.FileHeader()) + info.file_size
    digest = hashlib.sha256(archive.read(info)).hexdigest()
    # Read a prefix and keep its last bytes. OpenBSD 7.8 lacks head -c.
    script = f'''if [ "$(uname -s)" = OpenBSD ]; then
set -e
o=$(realpath "$0")
d=${{HOME:?}}/.olaf-ape
h={digest}
p=$d/$h
(umask 077; mkdir -p "$d")
[ ! -L "$d" ] && [ "$(stat -f %u:%Lp "$d")" = "$(id -u):700" ] || exit 126
if [ ! -x "$p" ] || [ -L "$p" ] || [ "$(sha256 -q "$p")" != "$h" ]; then
    t=$(mktemp "$d/.tmp.XXXXXXXX")
    trap 'rm -f "$t"' EXIT
    dd if="$o" bs={end} count=1 2>/dev/null | tail -c {info.file_size} > "$t"
    [ "$(sha256 -q "$t")" = "$h" ] || exit 126
    chmod 700 "$t"
    mv -f "$t" "$p"
fi
export OLAF_APE_PATH="$o"
exec "$p" "$@"
fi
'''.encode()
    if len(script) > 1024 or len(PREFIX) > 60 or info.compress_type != zipfile.ZIP_STORED:
        raise ValueError('Unexpected OpenBSD bootstrap size or compression')
    archive.comment = script.ljust(1024)
    with exe.open('r+b') as out:
        header = out.read(528)
        # apelink derives the six-character heredoc suffix from the build.
        marker = header[45:58]
        if (not header.startswith(b"MZqFpD='")
                or not re.fullmatch(rb'justine[0-9a-z]{6}', marker)
                or header[40:60] != b"' <<'" + marker + b"'\n"
                or header[512:527] != b'\n' + marker + b'\n'):
            raise ValueError('Unexpected cosmocc header layout')
        out.seek(0)
        out.write(PREFIX.ljust(60))
        out.seek(512)
        out.write(b'\nJ\n'.ljust(15))


def main(zig, launcher, digest, output, model, *args):
    payloads = dict(zip(args[::2], map(Path, args[1::2])))
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        # cosmocc consumes paired ELF objects from . and .aarch64/.
        for arch, folder in [('x86_64', work), ('aarch64', work / '.aarch64')]:
            folder.mkdir(exist_ok=True)
            # Match cosmocc's reserved platform and TLS registers on ARM.
            cpu = ['-mcpu=baseline+reserve_x18+reserve_x28'] if arch == 'aarch64' else []
            subprocess.run([zig, 'build-obj', *cpu, digest, '-target', arch + '-freestanding',
                            '-O', 'small', '-fPIC', '-fno-stack-protector',
                            '-femit-bin=' + str(folder / 'digest.o')], check=True)

        with (work / 'payloads.h').open('w') as header:
            for name, path in payloads.items():
                data = path.read_bytes()
                sha = hashlib.sha256(data).hexdigest()
                print(f'{{"{name}", "{sha}", {len(data)}}},', file=header)
        exe = work / 'olaf.com'
        subprocess.run(['cosmocc', '-Os', '-Wall', '-I' + tmp, launcher,
                        str(work / 'digest.o'), '-o', str(exe)], check=True)
        with zipfile.ZipFile(exe, 'a', compression=zipfile.ZIP_DEFLATED) as archive:
            for name, path in payloads.items():
                member = 'payload/' + name
                archive.write(path, member, compress_type=zipfile.ZIP_STORED if member == OPENBSD else None)
            # All programs read this copy, see targets/cli/olaf_cli_sven_model.zig.
            archive.write(model, 'payload/olaf_sven.model', compress_type=zipfile.ZIP_STORED)
            openbsd_bootstrap(exe, archive)
        shutil.copy2(exe, output)


if __name__ == '__main__':
    main(*sys.argv[1:])

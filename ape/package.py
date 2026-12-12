"""Pack native Zig executables into one Cosmopolitan launcher."""
import hashlib
import pathlib
import shutil
import subprocess
import sys
import tempfile
import zipfile

Path = pathlib.Path


def main(zig, launcher, digest, output, *args):
    payloads = dict(zip(args[::2], map(Path, args[1::2])))
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        # cosmocc consumes paired ELF objects from . and .aarch64/.
        for arch, folder in [('x86_64', work), ('aarch64', work / '.aarch64')]:
            folder.mkdir(exist_ok=True)
            # Match cosmocc's reserved platform and TLS registers on ARM.
            cpu = ['-mcpu=baseline+reserve_x18+reserve_x28'] if arch == 'aarch64' else []
            subprocess.run([zig, 'build-obj', *cpu, digest, '-target', arch + '-freestanding',
                            '-O', 'ReleaseSmall', '-fPIC', '-fno-stack-protector',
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
                archive.write(path, 'payload/' + name)
        shutil.copy2(exe, output)


if __name__ == '__main__':
    main(*sys.argv[1:])

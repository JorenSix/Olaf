# FFmpeg for the desktop CLI

Olaf statically links the audio subset of [FFmpeg n9.1](https://github.com/FFmpeg/FFmpeg/tree/74e4393595cf2b5857f0da925c4e0dd74ea306e5)
from the official Git submodule. FFmpeg is the work of Fabrice Bellard and the
[FFmpeg contributors](https://github.com/FFmpeg/FFmpeg/commits/n9.1/).
This build uses the GNU Lesser General Public License version 2.1 or later.
See COPYING.LGPLv2.1 and the [upstream notices](https://github.com/FFmpeg/FFmpeg/blob/n9.1/LICENSE.md).
This profile enables no GPL, nonfree or external codecs.

From the Olaf checkout, use Zig 0.17.1.

    git submodule update --init --depth 1
    zig build
    zig build check-ffmpeg
    zig build -Dtarget=x86_64-linux-gnu -Doptimize=fast

The optional probe writes mono 16 kHz f32le to stdout. Only the desktop
executable and its tests use these libraries. The C library, Python wrapper,
browser and ESP32 still receive decoded samples.

## Updating

Advance the gitlink to a reviewed upstream tag. Check the upstream component
dependencies and object lists against sources.zig, the profile headers and
registration tables together. These are build inputs. The Zig recipe supplies
platform flags and selects ARM64 NEON on macOS and portable C elsewhere.
It needs no external assembler. Recheck every release target and update
the version in the snapshot test.

The lists in profile/libavformat and profile/libavcodec define supported
containers and codecs. Only the file protocol is linked. Memory inputs are
seekable and cannot open additional files. Pipes are sequential. Inputs
that need backward seeks such as some MP4 files should be supplied as files
or uploads. A midstream rate or channel layout change fails the decoder.

Before updating the pin, compare PCM, ordered timestamps and hashes, and
retrieval on existing indexes with the previous release. See
[speed and compatibility checks](../../../../support/eval/acceleration/README.md).

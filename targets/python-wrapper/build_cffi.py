"""Build the CFFI extension against the shared library from make lib."""
from pathlib import Path
import re
from cffi import FFI

root = Path(__file__).resolve().parents[2]
bin_dir = str(root / "bin")
ffibuilder = FFI()
headers = sorted((root / "src").glob("*.h"))
includes = [f'#include "{header.name}"' for header in headers]
ffibuilder.set_source("olaf_cffi", "\n".join(includes),
    # Olaf headers include vendored ones by name; see src/vendored/README.md.
    include_dirs=[str(root / "src")] + [str(root / "src/vendored" / d) for d in ("lmdb", "pffft", "c-algorithms")],
    libraries=["c", "m", "olaf"],
    library_dirs=[bin_dir],
    runtime_library_dirs=[bin_dir])

# Headers to parse for CFFI
supported_headers = [
    "./src/olaf_config.h",
    "./src/olaf_resource_meta_data.h",
    "./src/olaf_ep_extractor.h",
    "./src/olaf_fp_extractor.h",
    "./src/olaf_features.h",
    "./src/olaf_db.h",
    "./src/olaf_fp_matcher.h",
    "./src/olaf_fp_db_writer.h",
    "./src/olaf_fft.h"
]

# Read and preprocess headers
data = ""
for header_file in supported_headers:
    with open(root / header_file) as f:
        content = f.read()

        # Remove preprocessor directives
        content = re.sub(r'^\s*#.*$', '', content, flags=re.MULTILINE)

        # Remove comments (both // and /* */)
        content = re.sub(r'//.*$', '', content, flags=re.MULTILINE)
        content = re.sub(r'/\*.*?\*/', '', content, flags=re.DOTALL)

        # Remove header guards and empty lines
        content = re.sub(r'^\s*$\n', '', content, flags=re.MULTILINE)

        data += content + "\n"

# Add necessary type definitions and the Python callback
cffi_header = """
// Standard types that CFFI needs defined
typedef ... FILE;
typedef unsigned char bool;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;
typedef unsigned short uint16_t;
typedef unsigned char uint8_t;
typedef int int32_t;
typedef long long int64_t;
typedef short int16_t;
typedef signed char int8_t;
typedef unsigned long size_t;

// Python callback for results
extern "Python" void olaf_python_wrapper_handle_result(
    int matchCount,
    float queryStart,
    float queryStop,
    const char* path,
    uint32_t matchIdentifier,
    float referenceStart,
    float referenceStop
);

"""

# Combine everything
final_cdef = cffi_header + data

ffibuilder.cdef(final_cdef)

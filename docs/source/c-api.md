# Extract FFT features in C

The [C API reference](https://jorensix.github.io/Olaf/doxygen/) describes the recording
pipeline. Use the feature reader when your application already produces spectra.

Each frame holds 1,024 packed PFFFT floats, or 512 magnitudes when `power` is true.
Supply amplitudes instead of powers if `sqrtMagnitude` is enabled. Set `query` before
initialization to use query-time triplet selection.

## Process a finite span

Save this as `features.c`. The example uses 24 silent frames so it needs no audio file.
It checks that every frame was consumed before releasing the workspace.

```c
#include "olaf_features.h"
#include <stdlib.h>

int main(void) {
    static const float power[24][512] = {0};
    Olaf_Config *config = olaf_config_default();
    if (!config) return 1;

    Olaf_Feature_Reader reader = {
        .frames = power[0], .count = 24, .power = true, .closed = true
    };
    size_t bytes = olaf_features_bytes(config);
    void *memory = bytes ? malloc(bytes) : NULL;
    Olaf_Features *stream = olaf_features_bind(memory, bytes, config, &reader);
    int result = 1;
    if (stream) {
        Olaf_Status status;
        Olaf_Feature_Batch batch;
        while ((status = olaf_features_next(stream, &batch)) == OLAF_READY) {
            // Consume batch.peaks and batch.fingerprints before the next pull.
        }
        if (status == OLAF_EOF && olaf_features_totals(stream)->frames == 24)
            result = 0;
    }
    free(memory);
    olaf_config_destroy(config);
    return result;
}
```

From the repository root on Linux or macOS:

```sh
make lib
cc -std=c11 -Isrc features.c -Lbin -lolaf -Wl,-rpath,"$PWD/bin" -o features
./features
```

## Embedded and live input

For static storage, include `olaf_features_storage.h`, use `olaf_config_esp_32()`
and replace the allocation and bind calls with the following. Omit `free(memory)`.

```c
static Olaf_Feature_Stream storage;
Olaf_Features *stream = olaf_features_init(&storage, config, &reader);
```

Use one workspace per stream. Desktop defaults exceed the static capacity.
For live input, leave `closed` false. On `OLAF_NEED_INPUT` refill the reader,
keeping its buffer alive until consumed. Mark the final span closed or set
`failed` on error. EOF and errors persist until `olaf_features_reset`.

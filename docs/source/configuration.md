# Configure Olaf

Olaf reads its configuration at runtime from a JSON file: `~/.olaf/olaf_config.json`, or else `olaf_config.json` next to the `olaf` executable. Without either file the built-in defaults are used. `targets/cli/olaf_config.example.json` is an annotated starting point and `targets/cli/olaf_config.schema.json` describes every setting, its type, default and bounds (editors can use it for completion and validation). An unknown key is reported as a warning, a value of the wrong type or out of range is an error.

The configuration includes the location of the database and cache folders, the accepted audio file extensions, the amount of fingerprints extracted, matching parameters, ... Changing the fingerprint extraction settings (for example `target_sample_rate`) makes an existing index incompatible with new queries: re-index after such a change.

For FFT pairs, `min_pair_frame_runs` sets how many runs of query anchor timestamps must support the same offset. Consecutive hits with the same timestamp count as one run. The desktop default is 1 and the embedded preset uses 5. Values from 1 through 5 are supported. Changing this matcher setting alone requires no reindexing.

To print the configuration in use, and which file it came from, use `olaf config`.

The `olaf rest serve` commands use the `rest_` settings described in the [REST guide](rest.md). The `microphone` command uses two more settings: `microphone_input_format` (the `ffmpeg` input format) and `microphone_device` (the device passed to `ffmpeg -i`). Their defaults depend on the platform: `avfoundation` / `:default` on macOS and `alsa` / `default` on Linux.

## How Olaf selects an algorithm

Start with a minimal configuration in `~/.olaf/olaf_config.json`. Use a fresh index and cache when changing presets.

```json
{"preset":"robust"}
```

```text
olaf_config.json or built-in defaults
                |
                v
Zig resolvePreset
  preset + explicit overrides -> validate supported combination
                |
                v
Session.init -> C settings + extraction profile
                |
                v
Session.run -> create runner, check database profile when present
                |
       +--------+---------+
       |                  |
       v                  v
FFT stream processor    olaf_gabor_run
  olaf-lite  pair         gabor-pair     pair
  olaf       triplet      gabor-triplet  triplet
       |                  robust         invariant triplet
       |                     |
       +----------+----------+
                  |
        store hashes or query
```

The preset supplies defaults for `spectral_backend`, `fingerprint_strategy` and `matching_strategy`. Explicit fields win. The CLI maps the resulting combination back to one of the [five supported presets](olaf-v4.md). For example, setting only `spectral_backend` to `gabor` keeps the default triplet and offset matcher, selecting `gabor-triplet`. Setting only `matching_strategy` to `affine` fails because it requires Gabor invariant triplets. Legacy `number_of_eps_per_fp` can select pairs or triplets when no preset or fingerprint strategy is supplied. Contradictory counts fail validation.

The FFT path uses the peak count to select pairs or triplets. Both FFT presets and both conventional Gabor presets look for a consistent time offset. The robust path uses 36 bands per octave, stores up to two triplets per anchor and probes up to five per query anchor. It estimates time scale, offset and pitch shift. The CLI chooses the processing path before it feeds audio.

The extraction profile hashes the settings used to build the index. Changing the indexed triplet count requires a separate index. Changing the query triplet count or score threshold can reuse it. Check the effective settings with `olaf config`. An FFT-only build (`zig build -Dgabor=false`) rejects Gabor sessions.

For implementation details, see [preset resolution](../../targets/cli/olaf_cli_config.zig) and [session dispatch](../../targets/cli/olaf_cli_session.zig).

## FFT triplet selection

The `olaf` preset keeps the two strongest triplets per anchor for indexing, caching, deletion and `print`. Queries try up to four. Both paths use the existing fingerprint buffer and respect `max_fingerprints`. The reuse setting `max_event_point_usages` applies to FFT pairs only.

The CLI, Python wrapper and browser inspector select the role automatically. C callers set the frame reader's `query` flag before initializing the stream. The original `olaf_fp_extractor_new` and `olaf_fp_extractor_query_new` entry points remain available.

## Pull FFT features in C

The reader borrows contiguous frames. Each frame contains 1,024 ordered PFFFT floats, or 512 power values when `power` is true. In amplitude mode supply amplitudes instead of power. The stream computes the conversion itself for packed input.

```c
#include "olaf_features_storage.h"

// One static workspace per stream. Use the ESP32 capacities here.
static Olaf_Feature_Stream storage;

bool extract(const Olaf_Config *config, const float *power, size_t frames) {
    Olaf_Feature_Reader reader = {
        .frames = power, .count = frames, .power = true, .closed = true
    };
    Olaf_Features *stream = olaf_features_init(&storage, config, &reader);
    if (!stream) return false;

    Olaf_Status status;
    Olaf_Feature_Batch batch;
    while ((status = olaf_features_next(stream, &batch)) == OLAF_READY) {
        // Read batch.peaks and batch.fingerprints before the next pull.
        // Either span may be empty. Stop early by returning here.
    }
    return status == OLAF_EOF;
}
```

For live input, leave `closed` false. On `OLAF_NEED_INPUT`, refill `frames` and `count` and pull again. A silent frame counts as audio. Mark the final span closed, or set `failed` to report an input error. The stream makes the last combination pass exactly once. EOF and errors persist until `olaf_features_reset` starts another recording with a fresh reader. Reset discards pending peaks. Keep the configuration unchanged and the input span alive until consumed.

The static type fits 512 bins, 24 frames, 50 event points and 30 fingerprints. For larger desktop presets, check `olaf_features_bytes(config)` for a nonzero result, allocate that many bytes once and call `olaf_features_bind(memory, bytes, config, &reader)`. Free the allocation after use. Both initialization paths reject insufficient capacity. The stream owns its counters, history and output spans. `olaf_features_totals` reports accepted peaks, emitted fingerprints and separate overflow counts. A fingerprint overflow records a capacity hit during combination, so it does not estimate how many distinct hashes were lost.

The input clock controls when an anchor can be combined. The newest peak controls expiry. Even temporal windows retain the original one-hop difference between the hash timestamp and the displayed center. The frequency filter, pair and triplet distances, hash layout and index profile are unchanged. Gabor uses its own peak detector.

## FFT frequency limits

For `olaf` and `olaf-lite`, `min_frequency_bin` selects the lowest candidate bin (default 9). The perceptual filter starts at bin 9 even if the configured minimum is lower. The inclusive `max_frequency_bin` defaults to 470. It accepts 9 through 511 and must be at least the configured minimum. Bins above this limit cannot produce event points or suppress lower peaks. Gabor presets use `minimum_frequency` and `maximum_frequency` in Hz instead.

Multiply the bin number by the sample rate and divide by 1024 to get Hz. At 16 kHz the default upper limit is 7,343.75 Hz. For a 6 kHz cutoff use

```json
{"min_frequency_bin": 9, "max_frequency_bin": 384}
```

The C field is `Olaf_Config.maxFrequencyBin`. Set it before constructing an extractor. Use the same cutoff for indexing and querying. After upgrading to v4 or changing the cutoff, select fresh database and cache directories, then rebuild from source audio. Regenerate custom embedded or browser reference headers with the same settings.

FFT bins 9–81 use perceptual windows with exclusive upper bounds. From bin 82 onward, each window spans 51 bins on either side, clipped at the upper cutoff. The fixed-width pass uses two 103-float stack arrays. Keep fixed-window filtering allocation-free and use portable loops so embedded builds require no SIMD support.

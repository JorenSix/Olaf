# Configure Olaf

Olaf reads its configuration at runtime from a JSON file: `~/.olaf/olaf_config.json`, or else `olaf_config.json` next to the `olaf` executable. Without either file the built-in defaults are used. `targets/cli/olaf_config.example.json` is an annotated starting point and `targets/cli/olaf_config.schema.json` describes every setting, its type, default and bounds (editors can use it for completion and validation). An unknown key is reported as a warning, a value of the wrong type or out of range is an error.

The configuration includes the location of the database and cache folders, the accepted audio file extensions, the amount of fingerprints extracted, matching parameters, ... Changing the fingerprint extraction settings (for example `target_sample_rate`) makes an existing index incompatible with new queries: re-index after such a change.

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

C callers use `olaf_fp_extractor_new` to build an index and `olaf_fp_extractor_query_new` to generate query fingerprints. Both use `olaf_fp_extractor_destroy`. The CLI, Python wrapper and browser inspector select the role automatically.

## FFT frequency limits

For `olaf` and `olaf-lite`, `min_frequency_bin` selects the lowest candidate bin (default 9). The perceptual filter starts at bin 9 even if the configured minimum is lower. The inclusive `max_frequency_bin` defaults to 470. It accepts 9 through 511 and must be at least the configured minimum. Bins above this limit cannot produce event points or suppress lower peaks. Gabor presets use `minimum_frequency` and `maximum_frequency` in Hz instead.

Multiply the bin number by the sample rate and divide by 1024 to get Hz. At 16 kHz the default upper limit is 7,343.75 Hz. For a 6 kHz cutoff use

```json
{"min_frequency_bin": 9, "max_frequency_bin": 384}
```

The C field is `Olaf_Config.maxFrequencyBin`. Set it before constructing an extractor. Use the same cutoff for indexing and querying. After upgrading to v4 or changing the cutoff, select fresh database and cache directories, then rebuild from source audio. Regenerate custom embedded or browser reference headers with the same settings.

FFT bins 9–81 use perceptual windows with exclusive upper bounds. From bin 82 onward, each window spans 51 bins on either side, clipped at the upper cutoff. The fixed-width pass uses two 103-float stack arrays. Keep fixed-window filtering allocation-free and use portable loops so embedded builds require no SIMD support.

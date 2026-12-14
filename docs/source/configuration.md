# Configure Olaf

Olaf reads its configuration at runtime from a JSON file: `~/.olaf/olaf_config.json`, or else `olaf_config.json` next to the `olaf` executable. Without either file the built-in defaults are used. `targets/cli/olaf_config.example.json` is an annotated starting point and `targets/cli/olaf_config.schema.json` describes every setting, its type, default and bounds (editors can use it for completion and validation). An unknown key is reported as a warning, a value of the wrong type or out of range is an error.

The configuration includes the location of the database and cache folders, the accepted audio file extensions, the amount of fingerprints extracted, matching parameters, ... Changing the fingerprint extraction settings (for example `target_sample_rate`) makes an existing index incompatible with new queries: re-index after such a change.

To print the configuration in use, and which file it came from, use `olaf config`.

The `olaf rest serve` commands use the `rest_` settings described in the [REST guide](rest.md). The `microphone` command uses two more settings: `microphone_input_format` (the `ffmpeg` input format) and `microphone_device` (the device passed to `ffmpeg -i`). Their defaults depend on the platform: `avfoundation` / `:default` on macOS and `alsa` / `default` on Linux.

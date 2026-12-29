# Configure Olaf

Run `olaf config` to see effective values and their source. Olaf looks first for
`~/.olaf/olaf_config.json`, then `olaf_config.json` beside the executable.
If neither exists it uses built-in defaults. Unknown keys produce warnings.
Values of the wrong type or outside the allowed range are errors.

Use the [schema](../../targets/cli/olaf_config.schema.json) for types and limits.
The [full example](../../targets/cli/olaf_config.example.json) sets many FFT values
explicitly. Start with a minimal file when choosing a different preset.

## Select a preset

The default `olaf` works well for unchanged recordings. To search across speed and
pitch changes, use a separate index and cache:

```json
{
  "preset": "robust",
  "db_folder": "~/.olaf/robust/db/",
  "cache_folder": "~/.olaf/robust/cache/"
}
```

For noisy or changed excerpts in a large collection, use `"preset": "sven"` in the same way,
again with folders of its own.

Choose among the [presets](olaf-v4.md) before indexing. Explicit settings for
`spectral_backend`, `fingerprint_strategy` and `matching_strategy` override the preset.
Only combinations corresponding to a supported preset are valid. For instance,
`spectral_backend` set to `gabor` alone selects `gabor-triplet`.
Without an explicit preset or fingerprint strategy, `number_of_eps_per_fp` can select pairs or triplets.

## When to rebuild

- **Reindex from audio** with fresh database and cache directories after upgrading
  from v3, moving an FFT index from v4.0 to v4.1, or changing extraction settings such as sample rate, frequency limits or
  `robust_index_triplets`. Regenerate any compiled reference headers too.
- **Reuse the index** for matcher changes such as `min_match_count`, `min_score`
  or `robust_query_triplets`. For FFT pairs, `min_pair_frame_runs` accepts 1–5
  runs of query anchor timestamps. Consecutive hits at one timestamp count once.
- **Sven** has no extraction settings. Its index belongs to the trained network in the
  program, and Olaf refuses an index from another network.

## Frequency limits

For FFT presets the default candidate bins are 9 through 470 inclusive.
The perceptual filter starts at 9. The upper limit must be at least the minimum
and between 9 and 511. Higher bins cannot suppress lower peaks.

Multiply the bin by the sample rate and divide by 1,024 to get Hz.
At 16 kHz, `{"max_frequency_bin": 384}` sets a 6 kHz cutoff.
Gabor presets use `minimum_frequency` and `maximum_frequency` directly in Hz.

See [CLI inputs and fragments](cli.md) and [REST server settings](rest.md).

## Portable music directories

Set `music_dir` to the local root of a collection. Start with a fresh index
and cache. For example, on the indexing computer use

```json
{
  "preset": "sven",
  "music_dir": "/home/joren/Music",
  "db_folder": "~/.olaf/sven/db/",
  "cache_folder": "~/.olaf/sven/cache/"
}
```

Run `olaf store --threads 4 ~/Music`. All desktop presets store paths inside
the root relative to it. Files outside it keep absolute paths. Explicit IDs
remain labels. An empty or omitted root keeps the traditional absolute paths.
Changing this setting does not convert an existing absolute-path index.

To transfer a Sven index, stop all writers, close the destination database
and copy only `data.mdb` to a **fresh** folder. For example, on the destination
computer with a compatible 64-bit build and the same Sven model, run

```sh
mkdir -p ~/.olaf/sven/db
rsync -avP luna:~/.olaf/sven/db/data.mdb ~/.olaf/sven/db/
```

Keep the same directory structure beneath the new root and set `music_dir`
to its local path, for example `/Volumes/Music`. Run `olaf stats --files --limit 5`
and check a known excerpt. Each computer can now update its own copy.
Never transfer `lock.mdb`. Matching still works with the music drive offline.

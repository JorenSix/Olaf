# Choose a fingerprinting preset

Start with `olaf` for files at their original speed and pitch. Choose `robust`
when playback or recording conditions change the sound.

| What are you matching? | Start with | Why |
| --- | --- | --- |
| A large archive, duplicate files or excerpts from broadcasts | `olaf` (default) | FFT triplets keep the index compact and search fast when the timing is unchanged. |
| A speaker recorded through a microphone, against a small collection | `robust` | It found more correct positions in the [over-the-air test](#measured-retrieval). Try it with [live monitoring](rest.md#monitor-a-microphone). |
| Music played faster, slower or in a different key | `robust` | It estimates tempo and pitch changes independently. The extra search work costs time on large indexes. |
| A single reference on an ESP32 | [Embedded matcher](embedded-esp32.md) | The sketch uses FFT pairs and a compiled reference that fits in memory. |

## Switch presets

The default needs no configuration. To try `robust`, use the
[separate index and cache example](configuration.md#select-a-preset).
Run `olaf store` again with the new preset and use that same preset for queries.

For a quick comparison, drop a recording and an excerpt into the
[browser inspector](browser.md#fingerprint-inspector) and switch presets.
Try a clip from outside your collection too, to check for false matches.

The other desktop presets are useful for comparisons. `olaf-lite` uses classic
FFT pairs, which can produce more false matches. `gabor-pair` and
`gabor-triplet` use logarithmic frequency bands but still assume fixed speed
and pitch.

## Measured retrieval

- **Microphone.** In a mix of unchanged and modified clips played through a
  speaker, `robust` located 51 of 142 recordings and `olaf` located 18.
  Test with your own microphone, room and playback level. [Playback chart](../v4-physical-playback.svg)
- **Digital changes.** `robust` located 2,398 of 2,700 excerpts within 64 ms.
  [Results by transformation](../v4-recognition.svg)
- **Scale.** In one `robust` trial, 5,000 four-minute recordings used 1.84 GB.
  The matcher processed 5.31 queries per second and accepted 3 of 1,000
  queries from outside the index. [Latency by index size](../v4-query-scaling.svg)

[How matching works](introduction.md) · [Compare presets on your own audio](../../support/eval/preset_comparison/README.md)

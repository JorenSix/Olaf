# Choose a fingerprinting preset

Start with `olaf` for files at their original speed and pitch. Choose `sven` or `robust`
when playback or recording conditions change the sound.

| What are you matching? | Start with | Why |
| --- | --- | --- |
| A large archive, duplicate files or excerpts from broadcasts | `olaf` (default) | FFT triplets keep the index compact and search fast when the timing is unchanged. |
| Changed or noisy excerpts in a large collection | `sven` | A small neural network recognizes music that is faster, slower, higher, lower or noisy. It has been tested with 200,000 tracks. See [Use Sven](#use-sven). |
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

## Use Sven

[Select `sven`](configuration.md#select-a-preset) with an index of its own. The trained
network is part of the program. A release with another network needs a new index.

- **Use it for** excerpts of at least 4 seconds, or about 10 seconds when the sound is damaged.
- **Live versions and remixes** of a recording can match too.
- **Audio is read at 8 kHz**, so nothing above 4 kHz counts.
- **Commands, switches and output** are the same as for the other presets.
- **`score`** tells how much more a match resembles the query than other recordings do.
  `match_count` is the same number in hundredths: 47 for a score of 0.47.
  Both depend a little on the other recordings in the index. Raise `min_score`
  from 0.13 to 0.16 for fewer false matches, or use `olaf has --threshold 16`.

[How `sven` differs from `olaf` and `robust`](introduction.md#three-ways-to-recognize-a-recording)

## Measured retrieval

### Sven

| Test with 200,000 tracks in the index | Recognized |
| --- | ---: |
| Tempo, pitch or speed changed by 1 to 11%, 10 s | 98-100% |
| Unchanged excerpts of 2 s, and of 4 s or longer | 88%, 100% |
| Damaged excerpts of 4 s and of 10 s | 84%, 97% |
| Noise, echoes, filters and compression, three sets of 800 queries | 98.6-99.6% |
| Phone recordings of a loudspeaker, 10 s | 51% |
| The same phone recordings, changed by 5% | 33% |

Of these tracks 32,000 are real recordings. The others are the same music at very different
speeds, to fill the index. Of the queries for a song outside the index, 1.0% still got a
match. The strongest of these were other releases or live versions of the same song. The
position is typically within 30 ms, or 50 ms for damaged audio. The phone recordings were
all made with one phone and one laptop, and helped to choose some settings. Expect other
results with your own phone, loudspeaker and room.

The index took 6.7 GB and a query of 10 seconds about 0.8 s on one core of an Apple
M3 Pro. [How Sven was trained and tested](../../support/eval/embedding/README.md)

### Olaf and robust

- **Microphone.** In a mix of unchanged and modified clips played through a
  speaker, `robust` located 51 of 142 recordings and `olaf` located 18.
  Test with your own microphone, room and playback level. [Playback chart](../v4-physical-playback.svg)
- **Digital changes.** `robust` located 2,398 of 2,700 excerpts within 64 ms.
  [Results by transformation](../v4-recognition.svg)
- **Scale.** In one `robust` trial, 5,000 four-minute recordings used 1.84 GB.
  The matcher processed 5.31 queries per second and accepted 3 of 1,000
  queries from outside the index. [Latency by index size](../v4-query-scaling.svg)

[How matching works](introduction.md) · [Compare presets on your own audio](../../support/eval/preset_comparison/README.md)

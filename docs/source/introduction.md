# How acoustic fingerprinting works

A **reference** is a recording you want to recognize. A **query** is the sound you have.
Olaf can find the same recorded performance even if the excerpt starts halfway through a song.
A different performance of the same composition usually has different fingerprints.

![Olaf turns an excerpt into peaks and fingerprint keys. Matching keys at 2 seconds in the excerpt and 36 seconds in the recording suggest a 34-second offset.](../explain-fingerprint.svg)

1. **Analyze the sound.** The desktop application decodes the selected audio stream,
   mixes it down to mono and resamples it to 16 kHz by default.
2. **Find peaks.** Each analysis frame describes the energy in different frequency bands.
   A peak stands out from nearby times and frequencies.
3. **Build fingerprints.** Olaf combines two or three peaks into a compact key.
   Storing a reference adds these keys, their times and a recording identifier to the index.
4. **Match an excerpt.** The same key can occur in many recordings. A group of keys that
   agree on where the excerpt fits provides stronger evidence than a single hit.

With the default preset, a peak at second 2 of a query and second 36 of a reference
votes for a 34-second offset. If the playback speed changes, the offset drifts.

## Three ways to recognize a recording

The main presets answer the same question, but describe the sound differently. That
decides which changes they can handle and how much work a search takes.

| | `olaf` | `robust` | `sven` |
| --- | --- | --- | --- |
| Describes | Exact distances between three peaks | Ratios between three peaks | A second of sound as a whole |
| Handles changes of speed and pitch | Hardly | Yes | Yes, up to about 11% |
| Work for a search | Least | More | Most |

**`olaf` compares constellations.** Three nearby peaks and the distances between them form
one key. An unchanged excerpt gives mostly the same keys, so a search is a fast lookup. When
the music plays faster or higher, the distances change and most keys no longer match.

**`robust` compares proportions.** It places peaks on a musical frequency scale and stores
ratios instead of distances. These stay almost the same when the whole piece is stretched or
moved to another key. A search has to allow small differences, look further and then work out
which change of tempo and pitch fits best.

![Three connected peaks in two spectrograms. In the faster version the time between the peaks changes, but the ratio stays the same](../explain-peaks.svg)

**`sven` compares impressions.** Sven stands for Small Vector Encoding Network. A small neural
network listens to one second at a time and turns it into a code of 32 bytes, two for each
second of a recording. It learned from examples to give a clean recording and a noisy or
slightly changed copy nearly the same code. No single peak has to survive.

![A window of one second slides over a waveform. A small network turns every position into a code](../explain-sven-window.svg)

A search looks for similar codes instead of equal ones, for 33 pitches between -12% and +12%.
It then lines up the whole query with the best recordings to find the position and the speed.

![The most similar codes of an excerpt and a recording form a slanted line, which gives the position and the speed](../explain-sven-search.svg)

The drawings are illustrations, not measurements.

Similar is not the same. Because Sven compares how music sounds, it can also match a live
version or a remix. The peaks of the other presets are stricter about that.

[Choose a preset](olaf-v4.md) · [Configure a preset](configuration.md) · [Ideas and papers behind the implementation](research.md)

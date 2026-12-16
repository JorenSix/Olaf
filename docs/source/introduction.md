# How acoustic fingerprinting works

A **reference** is a recording you want to recognize. A **query** is the sound you have.
Olaf can find the same recorded performance even if the excerpt starts halfway through a song.
A different performance of the same composition usually has different fingerprints.

![From a recording to a fingerprint lookup](../general_acoustic_fingerprinting_schema.png)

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
The `robust` preset can also estimate changes in time scale and pitch.

[Compare the algorithms](olaf-v4.md) · [Configure a preset](configuration.md)

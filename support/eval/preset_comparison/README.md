# Paired retrieval comparison

Run from the repository root with Python 3.10+, FFmpeg and a C compiler on a
little-endian host. Use two release CLI builds, the corresponding src trees,
a digital regression cache and physical capture sessions. Each captures.json
must have its manifest.json one directory above its session directory. Keep
the original reference files accessible. Use the same session order and a
fresh work directory for each experiment.

```sh
work=$(mktemp -d)
sessions=(/path/to/first/captures.json /path/to/second/captures.json)
python3 -B -m support.eval.preset_comparison.desktop \
  --before /path/to/old/olaf --after zig-out/bin/olaf \
  --cache /path/to/digital-cache --work "$work" --captures "${sessions[@]}"
python3 -B -m support.eval.preset_comparison.replay \
  --before /path/to/old/src --after src --work "$work" --captures "${sessions[@]}"
python3 -B -m support.eval.preset_comparison.report "$work" zig-out/preset-comparison
```

Open zig-out/preset-comparison/index.html. The accompanying comparison.json
contains aggregate results. The work directory holds per-query outcomes and
two host binaries. Desktop runs use isolated homes, one index per session and
preset, and the query order in each manifest. The default runs two jobs with
three threads each. Use --jobs 1 for less timing interference. Reuse the
same digital manifest to preserve its seeded cases.

## Scoring and limits

A positive requires the top result to identify the recording and localize its
start within 64 ms. FN includes a miss, wrong song or incorrect offset. FP
counts a response on held-out audio. Effects can have different denominators.
Tempo and speed changes can move a correct song outside the offset tolerance.

The host uses the sketch's pair settings, FFT, static feature stream, sorted
single-song memory database, periodic callbacks and five-vote LED gate.
It rebuilds the reference for each extraction profile. Each positive has its
own reference. Each negative gets one indexed reference by capture ordinal
modulo the sorted indexed IDs. The evaluator starts fresh on every query.
The first qualifying callback determines the LED outcome. Ever and median
latency include later correctly localized callbacks. Serial counts include
all nonzero callbacks, once per query, regardless of offset.

The input is recorded microphone PCM. The replay omits I2S, the sketch's
microphone gain and physical LED scheduling. The speed estimate uses host
CPU time for shared extraction plus one matcher, with timing overhead.
The workspace is sizeof(Olaf_Feature_Stream) on the host. Collision bytes
exclude the candidate table, FFT, stack and other memory. Batch hits count
discarded combinations across both streams including replayed references.
Reference kB/min uses unique tested songs per session at eight bytes per print.

The sweep combines hops 128 and 256, minimum votes 4–6, caps 25/50/100
and radii 2–5. It repeats the 256-hop grid at bin 350, then tries reuse 10
or an event point threshold of 15 at each cutoff with default search settings.
The fingerprint batch capacity stays at 30 throughout. The harness expects
the default settings to be represented in the grid. A before/after mismatch
in default decisions, first triggers or fingerprint counts is reported in
changed_replays. Validate promising settings on the actual device and a
separate set of recordings before changing defaults.

## Hop and temporal window comparison

Run the four fixed geometries on the current source tree with the same
sessions used above.

```sh
python3 -B -m support.eval.preset_comparison.hops \
  --captures "${sessions[@]}" --out zig-out/preset-comparison/hops.json
```

The extractor compares exactly filterSizeTime rows. The comparison uses
256/24 and 128/24 with pair distances 2–33, then 256/13 and 256/12 with
distances 1–17. The last case preserves 24 × 8 ms of nominal filter length.
The offset buckets still cover four hops. The matcher settings stay fixed.
The common median uses only captures correctly localized at some point by
all four profiles. The host workspace stays statically sized for 24 rows.
Required bytes describe a right-sized host layout, not actual device RAM.

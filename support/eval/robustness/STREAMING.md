# Gabor streaming and long references

Paths below use `$DATASETS` for the local dataset root.

Run the deterministic test with `python3 tests/gabor_streaming.py zig-out/bin/olaf`.
It uses an isolated home, seeded PCM and the WAV demuxer as a stand-in for a
microphone. No physical capture device is used. To also index a long reference,
allow at least 64 KB of temporary PCM per second of source audio plus space for
the index and temporary fingerprint cache.

```sh
python3 tests/gabor_streaming.py zig-out/bin/olaf --full \
  --source $DATASETS/dataset-longaudio/0044324.mp3
```

The geometric matcher retains up to 3,750 hops (30 seconds at the default
8 ms hop) and 65,536 correspondences. File queries evaluate overlapping
windows every 1,875 hops after the first window, then evaluate the EOF tail.
They retain the best window per reference within the configured result limit.
Live input uses the configured report interval (default three seconds). Two
arrays of at most `max_results` entries retain current and preceding reports.
An overlapping identification with the same ID, consistent local timing and
pitch is emitted once. The live callback reports the first accepted interval.
Use the offline or fragmented query to obtain later positions.

For a fragment, the match model uses query time relative to that fragment.
The offset for time zero of the complete query equals
`reference_offset - time_factor * query_offset`.

## Local measurements

One macOS Zig debug build with the robust preset and a single reference
produced the following smoke results. The 600-second excerpt was decoded as
16 kHz mono WAV first. The longer run indexed the complete MP3.

| Input seconds | Fingerprints | Index disk usage | Reported store CPU seconds | Peak child RSS |
|---:|---:|---:|---:|---:|
| 600 | 26,847 | 1.1 MiB | 4.056 | 34.9 MiB |
| 8,526 | 718,849 | 26 MiB | 52.285 | 47.1 MiB |

Disk usage was measured with `du -sh` on the isolated database. RSS came from
Python's `resource.getrusage(resource.RUSAGE_CHILDREN)` after each store
invocation in a fresh process. This includes decoder and index effects.
These measurements do not establish a bound on total process memory or disk
usage. The fixed bounds above apply to matching state.

Twenty-second queries against the full index returned reference offsets
10, 514, 4250.000393 and 8504.999909 seconds for cuts starting at 10, 514,
4250 and 8505 seconds. The 514-second cut crossed the memory database's
16-bit boundary. This test exercises desktop LMDB only.

The 600-second run also localized four cuts at 10, 290, 514 and 580 seconds.
A 65-second query beginning at 500 seconds yielded one live identification
and three fragment offsets of 500, 530 and 560 seconds. Appending 35 seconds
of unrelated noise after the first 30 seconds preserved the early match.
Both the generated and ten-minute streaming fixtures passed. This is a
positioning and lifecycle check on one recording, with no blind accuracy claim.

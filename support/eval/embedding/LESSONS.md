# Lessons for the `olaf` and `robust` presets

Side results from comparing Olaf with POLARIS and neural codes, measured at commit
8f64d14 in December 2026. These are development experiments on small indexes. Nothing
here has changed the presets. "Identified" means the right recording ranks first with
a score above all but 1% of queries from withheld recordings.

| Set | Indexed | Queries (withheld) |
|---|---:|---:|
| Seeded fixtures, seeds 42 and 43 | 100 | 1,000 each (200) |
| ±5% speed, tempo and pitch, from seed 43 | 100 | 300 (120) |
| SD-RR phone re-recordings, every fifth reference withheld | 396 | 1,488 (300) |

## Worth trying

**Query several resampled variants against the unchanged `olaf` index.** Keep each
recording's best vote count over all variants. One row of resampled variants covers
speed, pitch and tempo, because the triplets tolerate the tempo error that remains.

| Variants | ±5% identified | ±5% within 64 ms | Seed 43 identified | Seed 43 withheld with 6+ votes |
|---|---:|---:|---:|---:|
| 1 (today) | 47.8% | 18.9% | 94.8% | 1/200 |
| 3, steps of 3% | 81.7% | 28.9% | 97.5% | 1/200 |
| 5, steps of 2% | 88.9% | 37.8% | 96.2% | 3/200 |
| 11, steps of 1% | 97.8% | 39.4% | 97.1% | 3/200 |

- Eleven variants took about 50 ms of search per query in total on an M3 Pro.
- `robust` identified 99.4% of the ±5% queries in one pass, 97.2% within 64 ms. It
  remains the better choice when the position matters.
- More variants give false matches more chances. Test at 5,000 recordings before adopting.
- Resampling needs only libswresample, which the bundled FFmpeg includes. Rubber Band
  and libavfilter are both disabled in that build and are not needed.

### How query variants could be implemented

Not planned at the moment. `olaf` stays as it is. This sketch records the smallest change.

1. Add a query-only setting such as `query_speed_variants` (default 1, then 3, 5 or 11)
   to `olaf_cli_config.zig`, the JSON schema, the example and the parity tests. It must
   stay out of `extractionProfile` in `olaf_cli_session.zig`, because the stored
   fingerprints do not change and existing indexes remain valid.
2. Decode a file query once to 16 kHz. For each factor f, feed the FFT path a resampled
   copy through the existing `pcmRead` callback. Resampling by f undoes a query that was
   played f times too fast. No C core change is needed. `Session.run` can be called once
   per variant, each with its own matcher.
3. Merge in Zig before results are printed. Keep the variant with the most votes per
   recording. Do not add votes over variants, because neighboring variants find the same
   evidence twice.
4. Multiply the reported query times by f to return to the original query clock, and
   report f. Reference times need no correction.
5. Apply the vote threshold after merging. Raise it if a larger index shows more false
   matches. In the seed 43 test, 5 and 11 variants needed one extra vote.
6. Live input needs one resampler and matcher per variant, so its cost grows linearly.
   Start with files only. `robust`, the embedded matcher and the browser are unaffected.

The offsets of pitch-only and tempo-only matches drift, because the variant corrects both
together. That explains the low share within 64 ms.

**Remove the spectral background before picking peaks.** POLARIS selects peaks that
stand out from their local surroundings. A rough imitation, applied to the audio before
an unmodified `olaf`, helped on phone recordings. It has not been tested on the seeded
fixtures.

| `olaf` on phone recordings | Right one first | Identified |
|---|---:|---:|
| Today | 28.5% | 9.6% |
| Four sub-hop query shifts | 31.7% | 13.2% |
| Background removed | 31.3% | 16.9% |
| Background removed and four shifts | 35.6% | 23.1% |

Background removal increased the index from 107 to 148 MB. Results for today's preset
vary with the input: 13.2% identified from the original files, 9.6% after conversion to
16 kHz WAV for this experiment.

**Compare the best score with the runners-up.** Dividing by the mean of ranks 2–10
raised POLARIS on phone recordings from 35.4% to 74.9%. For `olaf` the gain was small,
from 13.2% to 15.4%, and its fixture results barely moved (94.8% to 95.1%). The rule was
chosen on these same queries.

## Not worth adopting alone

**A narrower band.** POLARIS uses 780–5,470 Hz. In `olaf` this cut the phone index from
107 to 40 MB and raised identification from 9.6% to 13.0%, but the seeded fixtures fell
from about 95% to 73–77%. A band of 300–5,470 Hz gave 86–87%.

## Check the documentation

`docs/source/olaf-v4.md` recommends `robust` for microphone recordings, based on 142
clips. On SD-RR it ranked the right recording first for 2% of queries against 29% for
`olaf`, while clean excerpts from the same index matched 24 of 24. Find out why before
repeating that advice.

## Still unexplained

All changes above leave `olaf` far behind POLARIS on phone recordings (85.8% first).
Untested differences are its Delaunay grouping, coarser hash steps with neighbor probes
in all five fields, 64 ms windows, and lower weight for common hashes.

The scripts behind these experiments are no longer in the tree. Find them in commit `6cb139f`,
and run `bake_off.py --help` for the shared harness.

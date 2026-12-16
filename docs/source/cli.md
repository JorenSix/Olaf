# Store and query audio

Run `olaf help` to list commands. Use `store` to index reference recordings and `query` to find excerpts in that index.

![Olaf interaction](../olaf_interaction.svg)

In a more copy-paste friendly way the following demonstrates example use of Olaf. In the example, Olaf is built and the test dataset is downloaded (by `zig build test`), then all audio files in a folder are indexed and a query is matched against them. Finally statistics about the index are printed.

```bash
git clone https://github.com/JorenSix/Olaf
cd Olaf
make && sudo make install
zig build test

#store all audio in a folder and execute a query
olaf store dataset/ref
olaf query dataset/queries/1051039_34s-54s.mp3

#print statistics of the index:
olaf stats
```

Running `olaf` without arguments opens an interactive terminal browser: pick an audio file and press `s` to store it, `m` to match (query) it or `f` for a fragmented query, and `q` to quit; the database statistics are shown next to it. On Linux and macOS, messages from ffmpeg and the core go to `~/.olaf/olaf_tui.log` instead of the screen.

### Store fingerprints

The store command extracts fingerprints from an audio file and stores them in a reference database. Olaf uses built-in FFmpeg 9.1 to decode the selected audio stream. It downmixes stereo and surround sound to mono and resamples to the configured sample rate (16 kHz by default) before fingerprinting. File workers stream the mono PCM samples into the extractor. Only fingerprint records are staged on disk before the database transaction.

The CLI accepts 70 file extensions by default, including MP3, FLAC, WAV, AIFF, AAC, Opus, AMR, AC-3, DTS and TrueHD. It can also read audio from containers such as MP4, Matroska and WebM when the audio codec is supported. Run `olaf config` to see the active `allowed_audio_file_extensions` list. An explicit list in your [configuration](configuration.md) replaces the defaults. Remove that setting to pick up the expanded list.

```bash
olaf store [-f] [--threads n] [--format <human|csv|json>] audio_item...
olaf store --with-ids audio_item identifier [audio_item identifier ...]
```

Audio items that are already in the index are skipped, so re-running `olaf store` on a folder only indexes new files. This is governed by `skip_duplicates` in the configuration (default `true`).

**-f, --force** stores audio items again even when they are already indexed.

**--threads n** uses multiple threads to extract fingerprints in parallel.

**--format \<human|csv|json>** sets the per-file summary format printed on stderr (default: `human`).

**--with-ids** lets you provide your own identifier for each audio item instead of relying on the automatically generated hash. Items are given as `audio_item identifier` pairs.

The `audio_item` can be:

1. An audio file: `olaf store audio.mp3`, if the audio file contains multiple channels they are mixed to a mono.
2. A video file. The **first audio stream** is extracted from the video container and used as input: `olaf store video.mkv`
3. A folder name: Olaf attempts to **recursively** find all audio files within the folder. It does this with a limited allowlist of known audio file name extensions. `olaf store /home/user/Music`
4. A list file (`.txt`, `.csv` or `.tsv`): one audio item per line, either a file name or `identifier file_name`. The identifier comes first and is separated from the file name by a tab, a comma or spaces; lines starting with `#` are ignored and bad lines are reported and skipped.

The following commands recursively finds all mp3 within the current directory and subsequently stores them in the reference database.

```bash
find . -name "*.mp3" > list.txt
olaf store list.txt
```

A list file can also give each file its own identifier, as with `--with-ids`. The same list works for `olaf query`, `olaf delete`, etc.

```
# identifier,file
173050,/music/a.flac
my-song,/music/b.flac
/music/c.flac
```

Internally each audio stream is given an identifier using a one time [Jenkins Hash](https://en.wikipedia.org/wiki/Jenkins_hash_function) function of its canonical absolute path (symlinks resolved), so the same file gets the same identifier however it is referenced. This identifier is returned when a match is found. A list connecting these identifiers to file names is also stored automatically.

### Query fingerprints

The query command extracts fingerprints and matches them with the database:

```bash
olaf query [--threads n] [--fragmented] [--no-identity-match] [--format <csv|json>] query.opus
```

The query command has several options.

**--threads n** tells Olaf to use multiple threads to query the index. This can significantly speed up matching if multiple cores are available on your system.

**--fragmented** this chops the query into fragments of `fragment_duration_in_seconds` (default 30 seconds) and matches each fragment with the reference database separately. The overlap defaults to five seconds. With 30-second windows the offsets are 0, 25, 50 and so on. The decoder reads once and retains only the overlap for replay. Set `fragment_overlap_in_seconds` to zero for adjacent windows. Storage always processes the recording once. The first fragment is matched and matches are reported, then it goes on with the next fragment and so forth. Each result reports the fragment start as `query_offset`. This is practical if an unsegmented audio file needs to be matched with the reference database.

**--no-identity-match** If the query is present in the index it obviously matches itself. This option prevents identity matches to be reported. This is useful for deduplication.

**--format \<csv|json>** sets the output format (default: `csv`).

### Audio from standard input

Use a single dash for a compressed stream. Store and cache require a stable identifier.

```sh
olaf query - < song.mp3
olaf print - < song.flac
olaf store --with-ids - track-42 < song.mp3
olaf cache --with-ids - track-42 < song.mp3
# Optional external microphone capture on macOS, with the default 16 kHz preset
ffmpeg -f avfoundation -i :default -ac 1 -ar 16000 -f f32le - | olaf query --stdin-format f32le -
```

External capture replaces the former microphone command. Raw stdin must be mono at the configured sample rate. Unfragmented raw CSV queries report live. Use files for containers that need random access. Nonseekable compressed streams can differ in end padding.

### Delete fingerprints

Deletion of fingerprints is similar to adding prints:

```bash
olaf delete item.mp3
olaf delete --with-ids item.mp3 identifier
```

Use **--with-ids** to delete by explicit identifier (the same identifier used during `olaf store --with-ids`), given as `audio_item identifier` pairs.

Note that it is currently unclear what the performance implications are when adding and removing many items to the db. In other words: how balanced the B+ tree remains with many leaves removed. To make sure the tree remains balanced it is always an option to clear the database and re-index the audio:

```bash
olaf clear
```

The clear command deletes the database and optionally clears the folder with cached fingerprints. It requests permission before deleting. To force deletion the `-f` flag can be used: `olaf clear -f`.

### Deduplicate a collection

This command finds duplicate audio content in a folder. First each audio file is stored in the reference database. Next each file is used as a query and matched with the reference database. The file should, evidently, match itself but self-matches are ignored, leaving only duplicates.

A duplicate means that audio from the original is found in another file. The start and stop times of the found fragment are reported. If the match reports a start of nearly zero and a duration similar to the duration of the original audio file then a 'full duplicate' is found: it is almost certainly the same exact track. If only a couple of seconds are reported it means that only a couple of seconds of the original audio are found in the duplicate.

```bash
olaf dedup [-f] [--threads n] [--fragmented] [--skip-store] [--format <human|csv|json>] field_recordings/archive
```

**--threads n** tells Olaf to use multiple threads, for both the store and the query step. This can significantly speed up indexing if multiple cores are available on your system.

**--format** sets the format of the store records (on stderr, as with `store`) and of the query results (`csv` for `human`, or `json`). **-f** stores files again that are already indexed.

**--fragmented** this tells Olaf to chop each query into fragments of `fragment_duration_in_seconds` (default 30 seconds) during matching. The overlap defaults to five seconds. With 30-second windows the offsets are 0, 25, 50 and so on. The decoder reads once and retains only the overlap for replay. Set `fragment_overlap_in_seconds` to zero for adjacent windows. Storage always processes the recording once. The first fragment is matched with the reference database and matches are reported, then it goes on with the next fragment and so forth. This is practical for partial matches with the reference database.

**--skip-store** skips the store step. Use this when the index already contains the folder, so dedup only runs the query phase.


### Cache fingerprints and store cached fingerprints

Caching prints can be practical to speed up indexing. Olaf is single threaded mainly for use on embedded platforms. Additionally, the data storage of Olaf only allows one write thread (multiple readers are allowed). However, on more powerful computing machinery it might be of interest to use multiple cores to extract fingerprints. This can speed up indexing significantly.

The way around this is to cache fingerprints to a file with all available cores - or multiple machines - and later store all prints in the index.

```bash
olaf cache [--threads n] *.mp3
olaf store_cached
```

Also a default is the storage place for cached items: `~/.olaf/cache`. The configuration can be found at the top.


### Is this audio indexed?

`olaf has` answers, per file, whether it is in the database. Each file is queried in fragments of `fragment_duration_in_seconds`, as with `query --fragmented`. It is a match when the best match has at least `has_min_match_count` (20) matching fingerprints, or `--threshold n`. Output is one JSON line per file. When the matched identifier is the path of an audio file on this machine, the line includes that file's tags, read from the container. `--format text` prints one plain line per file instead, without tags.

```bash
olaf has recording.mp3
{"query_path":"/rec/recording.mp3","match":true,"match_count":172,"threshold":20,"fragments_matched":1,"fragments_total":1,
 "reference":{"path":"/music/11266.mp3","match_identifier":488372097,"query_offset":0.000,"reference_start":70.864,"reference_stop":88.232,
              "tags":{"title":"Politik/Affektif - position 3","artist":"SAMi",...}}}
olaf has --format text unknown.mp3
/rec/unknown.mp3: no match (best match_count 0 < 20)
```

`olaf rest has [url] ...` does the same through a REST endpoint, with the same output (see below).

### Database stats

To get statistics on the database use `stats`. It prints information on the b-tree structure backing the storage.

```bash
olaf stats
```

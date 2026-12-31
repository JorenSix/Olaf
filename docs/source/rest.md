# REST API

Run `olaf rest serve` in one terminal. The default listener is `127.0.0.1:8920`.
The API has no authentication. Keep it on loopback unless access is restricted.

By default the server uses a database named after its address under `db_folder`,
for example `~/.olaf/db/127-0-0-1_8920/`. Set `rest_append_db_path_with_addr` to
`false` to use the local CLI database directly.

## Send audio

In another terminal, use the [example recordings](getting-started.md).
The client defaults to `rest_listen`. An explicit URL goes before the file arguments.

```sh
olaf rest store --with-ids 1051039.mp3 track
olaf rest query 1051039_34s-54s.mp3
olaf rest has http://127.0.0.1:8920 1051039_34s-54s.mp3
```

Or send the audio bytes directly. Store requires an identifier.
The optional query parameters include `fragmented` and `no_identity_match`.

```sh
curl -fsS --data-binary @1051039.mp3 'http://127.0.0.1:8920/api/store?identifier=track'
curl -fsS --data-binary @1051039_34s-54s.mp3 http://127.0.0.1:8920/api/query
curl -fsS http://127.0.0.1:8920/api/stats
curl -fsS http://127.0.0.1:8920/api/healthz
```

Responses contain per-database `results` and a combined `summary`.
A failed endpoint returns `error` instead of `data`. Invalid requests return
HTTP 4xx with a top-level error. Defaults allow 512 MB per upload
(`rest_max_body_mb`) and four concurrent jobs (`rest_workers`).

## Browser interface

Use the browser to compare an excerpt with the indexed recording by ear.
The browser sends audio to your Olaf server. Keep the server on loopback.
Anyone who can reach it can see recording paths and hear reference clips.

### Set up a local collection

The interface is off by default. Add `"rest_ui": true` to your
[configuration](configuration.md). If you have no configuration file, create
`~/.olaf/olaf_config.json` with these contents.

```json
{
  "rest_ui": true
}
```

Restart `olaf rest serve` to apply the change. In a second terminal on the
same computer, go to the folder with the [sample recordings](getting-started.md)
and index the full recording.

```sh
olaf rest store 1051039.mp3
```

Leave the file in place. The server uses its path to play the reference.
A label such as `track` in the earlier API example allows matching but gives
the player no file to open. If you already indexed your collection with
`olaf store`, set `rest_append_db_path_with_addr` to `false` before starting
the server to search that index instead.

### Compare an excerpt

1. Open [Olaf query](http://127.0.0.1:8920/ui). Drop `1051039_34s-54s.mp3`
   on the page or click **Choose a file**.
2. Select a match. The first result for the sample places the start of the
   query about **33.9 seconds** into the reference. The match count tells you
   how many fingerprints support that alignment.
3. Click **Play** and move the slider from **Query** to **Match** to compare
   the two recordings in sync. Click either lane to seek. Press **Space**
   to pause or resume. Choose **New query** to try another clip.

The results page includes the query audio and available reference clips.
Short excerpts keep the page small. If a match has no audio, check that the
server can still read the file at the displayed path.

### Monitor a microphone

Open [Olaf query](http://127.0.0.1:8920/ui), click **Start listening** and
allow microphone access. Use HTTPS or localhost. The old `/ui_live` address
opens the same page.

The first search uses four seconds of microphone audio. Every second the
browser sends the latest audio to the server and updates the matches in place.
The window grows to **10 seconds** by default. Choose **15 s** or **20 s**
under **Window** at any time. Up to four searches can run at once. If all four are busy, the next
search uses the newest audio as soon as a slot opens. Late replies cannot
replace newer results.

The microphone panel pulses and shows **Sent #** when a request leaves the
browser. The result number identifies the window currently on screen.
The counter still updates with reduced motion enabled.

The query and results pages show the active preset. For presets that estimate
tempo and pitch, each match shows both changes relative to the reference.
Positive values mean the query sounds faster or higher. **Likely speed change**
means both ratios differ from the original by at least 2% and agree within
one percentage point. This is an inference. Independent tempo and pitch
adjustments can produce the same result.

Enable **Play matching audio in sync**
to hear the reference. Use headphones to prevent feedback. Click **Stop**
to release the microphone and leave the last results on screen.

## Multiple databases

Stop the single server first. Run each command in its own terminal, in order.

```sh
olaf rest serve -n 2
olaf rest serve-lb
olaf rest query http://127.0.0.1:9920 1051039_34s-54s.mp3
```

The first command starts two independent databases on ports 8920 and 8921.
The load balancer listens on `rest_lb_listen` and contacts `rest_lb_backends`.
It sends each store to one backend, randomly by default. Choose `hash` for
`rest_lb_store_strategy` to route repeated identifiers consistently.
Queries, statistics and health checks contact all backends. Use the same
extraction and scoring settings across them. The load balancer has no browser UI.

## Portable paths across computers

Set [music_dir](configuration.md#portable-music-directories) on each computer
to its own copy of the collection. Use `rest_append_db_path_with_addr: false`
to serve an index built by the local CLI. The REST CLI sends library paths
as slash-separated identifiers with `library_path=true`. Use the same Olaf
version across the client, load balancer and backends. Ordinary API labels
continue to work without the flag.

For library matches the API returns the server's `path` and an additional
`relative_path`. The browser plays the server's copy. `olaf rest query` and
`olaf rest has` display the client's local path when configured, otherwise the
server path. Use `--relative` to print the portable path. Tag lookup uses
the local audio file even when printing relative paths.

# REST API and load balancer

`olaf rest serve` serves the database over HTTP, on the `rest_listen` address (default `127.0.0.1:8920`). `--listen` overrides it with `host:port` or a port alone, which listens on `127.0.0.1`: `--listen 0.0.0.0:8920` makes the API reachable from other machines. The server keeps its database in a subfolder of `db_folder` named after its address, e.g. `~/.olaf/db/127-0-0-1_8920/`, so servers on one machine never share a database. Set `"rest_append_db_path_with_addr": false` to serve `db_folder` itself, the database that the local `olaf store` fills. Audio goes in the request body, in a supported audio format decoded directly from memory. Parameters go in the query string and are named like the CLI options:

```bash
olaf rest serve [--listen host:port|port] [-n count] &
curl --data-binary @song.mp3 'localhost:8920/api/store?identifier=song'   # also: &force
curl --data-binary @fragment.mp3 'localhost:8920/api/query'               # also: ?identifier=label&no_identity_match&fragmented
curl localhost:8920/api/stats
curl localhost:8920/api/healthz
```

`olaf rest serve-lb` offers the same API on `rest_lb_listen` (default `127.0.0.1:9920`), but it answers from the `olaf rest serve` instances listed in `rest_lb_backends`. These can run locally or on other machines, each with its own database. A store goes to one backend, chosen at random or, with `"rest_lb_store_strategy": "hash"`, by identifier. With `hash`, storing the same audio again is skipped instead of being indexed twice. A backend that cannot be reached is skipped for stores. Query, stats and health go to all backends at once. `olaf rest serve -n 2` starts two servers in one process, on consecutive ports (8920 and 8921), each with its own database. These are the default `rest_lb_backends`, so the following is a working setup on one machine:

```bash
olaf rest serve -n 2 &     # prints the rest_lb_backends for its instances
olaf rest serve-lb &       # on 127.0.0.1:9920, checks every backend at startup
olaf rest store http://127.0.0.1:9920 --threads 4 songs/*.mp3
```

Backends on other machines are listed the same way:

```json
{ "rest_lb_listen": "0.0.0.0:9920", "rest_lb_backends": ["http://10.0.0.1:8920", "http://10.0.0.2:8920"] }
```

Everything is logged through one chain: `olaf rest serve` as `olaf_rest`, starting with the database it serves, and `olaf rest serve-lb` as `olaf_rest_lb`, starting with a check of every backend. Each answered request is logged with what the databases answered. A backend that fails gets a warning line of its own:

```
info(olaf_rest): database: /home/me/.olaf/db/127-0-0-1_8920/ (db_folder /home/me/.olaf/db/ + 127-0-0-1_8920/, rest_append_db_path_with_addr)
info(olaf_rest): olaf rest serve listening on http://127.0.0.1:8920

info(olaf_rest_lb): 2 backends, store strategy random
info(olaf_rest_lb): backend http://127.0.0.1:8921: ok
warning(olaf_rest_lb): backend http://127.0.0.1:8920: backend unreachable: ConnectionRefused
info(olaf_rest_lb): olaf rest serve-lb listening on http://127.0.0.1:9920
info(olaf_rest_lb): POST /api/store identifier=song.mp3 2.1 MB -> 200 in 364 ms: stored on http://127.0.0.1:8921 (internal_id 2438215205)
info(olaf_rest_lb): POST /api/query 314 KB -> 200 in 99 ms: 1/2 endpoints ok, 39 matches, best song.mp3 (match_count 93) on http://127.0.0.1:8921
warning(olaf_rest_lb): http://127.0.0.1:8920: 502 backend unreachable: ConnectionRefused
```

Every response has the same shape, even when a single database answers. `results` has one entry per database (`endpoint` is `local`, or the backend's URL). `summary` combines them:

- query: all matches, best first, tagged with their endpoint
- stats: totals over all databases
- store: where the audio was stored
- health: `ok`, `degraded` or `down`

```json
{ "ok": true, "endpoint_count": 1, "endpoints_ok": 1,
  "results": [ { "endpoint": "local", "ok": true, "status": 200, "data": { "queries": [ { "query_path": "upload", "matches": [...] } ] } } ],
  "summary": { "match_count": 1, "matches": [ { "endpoint": "local", "match_count": 104, "path": "song", ... } ] } }
```

**Web page.** With `"rest_ui": true` in the configuration, `olaf rest serve` also serves a page at `/ui` (e.g. http://127.0.0.1:8920/ui). Drop an audio file there, or pick one, and the results page lists every match with its match count and shows the verified part in green on the query timeline. It plays the query and the selected match in sync from the start of the query, with a slider that fades from only the query to only the match. All audio is inside the page (AAC in MP4, base64), so nothing else is shared, but the page grows with the query length and the number of matches. Clips are encoded in memory from the files the database records, so items stored with an explicit identifier (`--with-ids`, `/api/store`) are listed without audio. The page plays excerpts of the indexed audio to anyone who can reach the port, so it is off by default. It is not available on `olaf rest serve-lb`. The page lives in `targets/cli/ui/` and plugs into the server as an optional extension.

**Live monitoring.** The same `rest_ui` setting enables `/ui_live`. Click **Start monitoring** to recognize microphone audio continuously and automatically play the reference in sync. The page sends rolling WAV windows (up to 15 seconds) via XMLHttpRequest every 2.5 seconds, giving matches from the newest five seconds priority. Reference clips cover five seconds before through 25 seconds after the matched current position, and are replaced with a short crossfade. Capture frame timestamps and a shared AudioContext clock compensate for request and decoding delays. Playback fades after ten seconds without recent confirmation. Both web pages omit matches shorter than 0.75 seconds. Microphone access requires HTTPS or localhost; headphones avoid feeding the reference playback back into the microphone. All live HTML, CSS, JavaScript, and AudioWorklet code lives in `targets/cli/ui/olaf_ui_live.html`.


`olaf rest store`, `olaf rest query` and `olaf rest has` do the same work through a REST endpoint instead of the local database. They take the arguments of `olaf store`, `olaf query` and `olaf has` and print the same records and result rows, so scripts don't need to change. The endpoint is the URL given as the first argument, or else the `olaf rest serve` on `rest_listen` (default `http://127.0.0.1:8920`; a `0.0.0.0` address is reached on `127.0.0.1`). The client talks to that one endpoint. To use several databases, point it at an `olaf rest serve-lb`, which combines their results and returns at most `max_results` matches per query, as one database would.

```bash
olaf rest store http://10.0.0.5:9920 --threads 4 songs/*.mp3
olaf rest query --fragmented recording.mp3        # uses rest_listen
```

A failed endpoint has `error` instead of `data`. A rejected request, such as a missing `identifier`, gets an HTTP 4xx status, no results and a top-level `error`. A server owns its port: when another program already listens on it, `olaf rest serve` stops with "already in use". The API has no authentication, so listen on `0.0.0.0` only on a trusted network. The other `rest_` settings are uploads up to `rest_max_body_mb` (512 MB) and at most `rest_workers` (4) stores or queries processed at the same time.

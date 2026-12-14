# Docker

From the repository root, run `docker compose -f targets/docker/compose.yml build`, then `docker compose -f targets/docker/compose.yml run --rm olaf help`. Set `OLAF_MUSIC_DIR` to an absolute path for the read-only music mount. The named volume keeps the index across runs.

[Full guide](../../docs/source/docker.md)

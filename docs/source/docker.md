# Run Olaf in Docker

Use the [example recordings](getting-started.md) from the current directory.
The image includes Olaf for Linux on x86-64 and ARM64.

```sh
IMAGE=ghcr.io/jorensix/olaf:latest
docker volume create olaf-data
docker run --rm -v olaf-data:/data -v "$PWD:/music:ro" "$IMAGE" store /music/1051039.mp3
docker run --rm -v olaf-data:/data -v "$PWD:/music:ro" "$IMAGE" query /music/1051039_34s-54s.mp3
docker run --rm -v olaf-data:/data "$IMAGE" stats
```

Pin a release tag instead of `latest` for reproducibility. Keep music paths stable.
The database and cache live in `/data/db` and `/data/cache`. For a bind mount,
allow UID/GID 65532 to write there. Mount custom settings at `/data/.olaf/olaf_config.json`.
Conversions require write access to the output directory.

## Serve locally

```sh
docker run --rm -p 127.0.0.1:8920:8920 -v olaf-data:/data -v "$PWD:/music:ro" "$IMAGE" rest serve --listen 0.0.0.0:8920
```

See [REST database selection](rest.md) before using a local index.

## Compose

```sh
export OLAF_MUSIC_DIR="$PWD"
docker compose -f targets/docker/compose.yml run --rm olaf stats
```

Run Compose from a checkout. For local builds see the [container README](../../targets/docker/README.md).

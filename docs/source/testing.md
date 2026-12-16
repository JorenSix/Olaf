# Testing and evaluation

After [building from source](build.md), run the tests from the repository root.

```sh
zig build test --summary all
make test
python3 support/test/run_v4_tests.py
```

The Zig suite downloads fixtures to `dataset/` and runs the CLI with isolated databases.
Check the summary for skips. See the [test guide](../../support/test/README.md)
for dependencies, snapshots, database safety and sanitizers.

## Check the algorithms

```sh
zig build -Doptimize=fast
python3 support/test/fft_baseline.py zig-out/bin/olaf
python3 -B support/test/diagnostics.py zig-out/bin/olaf
python3 support/test/olaf_v4_smoke.py zig-out/bin/olaf
python3 -B -m unittest discover -s support/eval/robustness/tests
```

The transformation smoke test needs FFmpeg with Rubber Band to prepare test audio.
Use `--transform-ffmpeg /path/to/ffmpeg` for a separate installation.

## Measure performance

Use the [evaluation guide](../../support/eval/README.md) for recognition and throughput
benchmarks. Record the preset, hardware, corpus and build mode with each result.
See [published measurements](olaf-v4.md) for example workloads.

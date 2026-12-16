# Recognize your first recording

## Install Olaf

Olaf runs as a single executable on macOS, Linux (glibc) and Windows.
Audio decoding is built in. No separate runtime or codec installation is needed.

For the installer, use Bash with `curl` and `tar` on macOS or Linux, or Git Bash
with `curl` and `unzip` on Windows.

```bash
curl -fsSL https://jorensix.github.io/Olaf/install.sh | bash
```

The [installer](../install.sh) downloads the latest stable release into `~/.local/bin`.
If it prints an `export PATH` command, run that in your shell. Repeat the installation to update Olaf.
Set `OLAF_INSTALL_DIR` before running the installer to choose a different directory.

The installer prefers a native x86-64 or ARM64 binary and tries the experimental
Cosmopolitan build if necessary. You can also [download an archive](https://github.com/JorenSix/Olaf/releases/latest)
and extract it directly. In PowerShell, run `.\olaf.exe help` in the extracted folder.
For the example below, use Bash or replace `curl` with `curl.exe` and `olaf` with
`.\olaf.exe` in PowerShell.

## Match a 20-second excerpt

Download one reference recording and an excerpt from the Panako test dataset
into a folder that doesn't already contain these files.

```bash
curl -fsSLO https://0110.be/releases/Panako/Panako-test-dataset/reference/1051039.mp3
curl -fsSLO https://0110.be/releases/Panako/Panako-test-dataset/queries/1051039_34s-54s.mp3
```

Add the recording to your local index, then search for the excerpt.

```bash
olaf store 1051039.mp3
olaf query 1051039_34s-54s.mp3
olaf stats
```

Several rows can point to the same recording at different offsets.
Each row is a possible alignment. For this example, the first row has the most
matching fingerprints (`match_count`) and its `path` ends in `1051039.mp3`.
Subtract `query_start` from `reference_start` to locate the beginning of the excerpt.
For example, 34.624 − 0.696 gives **33.928 seconds**, close to the original cut at 34 seconds.

[Watch the terminal recording](../match.cast) for a shorter view of the same result.
It names the recording `track` and selects four columns from the first match.

```text
match_count, path, reference_start, reference_stop
209, track, 34.624, 53.368
```

The index persists under `~/.olaf/db` by default. Try `olaf store music/` with your
own collection, or run `olaf` without arguments to browse files interactively.

## Clean up

To remove just the sample from the index, run `olaf delete 1051039.mp3` in the
same folder **before** moving or deleting the downloaded files. Olaf needs the
original recording to recompute its fingerprints. The query clip was never indexed.

To uninstall Olaf, remove only `olaf` (Windows: `olaf.exe`) from the installation
folder, usually `~/.local/bin`. This preserves your index, cache and settings.

## Troubleshooting

- **Command not found.** Run `~/.local/bin/olaf help` in Bash. If that works,
  add the installer's `export PATH` line to your shell startup file so new terminals can find Olaf.
- **No match.** A CSV row with `match_count` set to zero means Olaf found no match.
  Run `olaf stats --verbose` to check that the full recording is indexed.
  Try an excerpt from the same recording. A different performance of the same song
  usually produces different fingerprints.

[Command line](cli.md) · [How matching works](introduction.md) · [Build from source](build.md)

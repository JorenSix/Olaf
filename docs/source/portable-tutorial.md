# Move your first recording without reindexing

In this exercise you will build a one-song Sven index, move the music folder
and find the same recording again. Use Bash on Linux or macOS with `olaf`
on your PATH and the two files from [your first match](getting-started.md#match-a-20-second-excerpt)
in the current directory.

## Start a practice library

Keep this shell open throughout the exercise. The `demo` function gives Olaf
a temporary home so your own index and configuration stay untouched.

```bash
work=$(mktemp -d)
mkdir -p "$work/.olaf" "$work/Music/Live"
cp 1051039.mp3 "$work/Music/Live/"
demo() { HOME="$work" olaf "$@"; }
echo '{"preset":"sven","music_dir":"~/Music"}' > "$work/.olaf/olaf_config.json"
demo sync --dry-run
```

Look for one addition and zero removals. Now index the file and inspect it.

```bash
demo sync
demo stats --files --relative
demo query 1051039_34s-54s.mp3
```

The file list shows `Live/1051039.mp3`. Note the recording ID. The query
shows the full path under `Music` and an offset near 34 seconds.

## Change the root

Move the practice folder and tell Olaf where it went. Leave the database in place.

```bash
mv "$work/Music" "$work/Archive"
echo '{"preset":"sven","music_dir":"~/Archive"}' > "$work/.olaf/olaf_config.json"
demo query 1051039_34s-54s.mp3
demo stats --files --relative
demo sync --dry-run
```

The match now points into `Archive`. The ID and relative path are unchanged.
The preview should report zero additions and zero removals.

Run `echo "$work"` to see the practice directory. You can discard that
directory when you finish. To move the database too, follow
[Copy a Sven index to another computer](portable-transfer.md).

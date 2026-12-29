# Copy a Sven index to another computer

Use this procedure when both computers have independent copies of the same
music tree. Use compatible 64-bit builds with the same Sven model. The example
uses an SSH host named `source-host` and a dedicated database directory.

## 1. Check the source index

On the source computer, run `olaf config` and check `music_dir` and `db_folder`.
Run `olaf stats --files --relative --limit 5`. For tracks inside the collection
you should see paths such as `Live/1051039.mp3`.

If the index predates portable paths, [configure a fresh database and cache](configuration.md#portable-music-directories)
and run `olaf sync --threads 4` on the source first. Record the song count
from `olaf stats` and the result of a known query.

## 2. Copy the closed database

Stop writers on the source, including REST servers that accept uploads.
Keep them stopped until the copy finishes. On the destination, replace
`source-host` and the source path below. The final `mkdir` deliberately fails
if the destination directory already exists.

```bash
mkdir -p ~/.olaf/sven &&
mkdir ~/.olaf/sven/imported &&
rsync -avP source-host:.olaf/sven/db/data.mdb ~/.olaf/sven/imported/
```

Copy only `data.mdb`. Olaf creates its own `lock.mdb` on each computer.
Keep the previous destination database until you have verified the new one.

## 3. Point Olaf at the destination music

Stop any running destination server. Set these fields in
`~/.olaf/olaf_config.json`, preserving your other settings. Adjust the music
path to the local copy. Keep the same subdirectories and file names.

```json
{
  "preset": "sven",
  "music_dir": "/Volumes/Music",
  "db_folder": "~/.olaf/sven/imported/",
  "cache_folder": "~/.olaf/sven/imported-cache/"
}
```

## 4. Verify before updating

```bash
olaf stats --files --limit 5
olaf query excerpt.mp3
olaf sync --dry-run
```

Compare the count and recording ID with the source. Check that the paths
use the destination root. If you see unexpected removals, check the mount,
folder layout and filename case before proceeding. For identical trees the
preview should show no changes.

Each copy can now be [synchronized independently](cli.md#synchronize-a-sven-index).
For server access, see [REST path settings](rest.md#portable-paths-across-computers).

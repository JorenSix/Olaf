# How Olaf identifies a recording across computers

A match needs two things from the index. Fingerprints identify the recording
and the position of the excerpt. Metadata tells Olaf what to call that recording
and where the local audio might be. This is why a query can succeed with a
music drive disconnected while playback and tag lookup need the file.

## What changes when the music root moves?

Suppose a recording lives at `/home/sam/Music/Live/set.flac`. With
`music_dir` set to `/home/sam/Music`, Olaf stores the library path
`Live/set.flac`. A second computer with the same index and a root of
`/Volumes/Audio` displays `/Volumes/Audio/Live/set.flac`. The recording ID
stays in the copied database. Changing the root only changes how Olaf
resolves the stored path.

| Input when indexing | Stored identity | Effect of changing the root |
| --- | --- | --- |
| File inside the root | Relative library path | Resolves under the new root |
| File outside the root | Absolute path | Keeps the original location |
| Explicit identifier from `--with-ids` | User label | Keeps the label |

An older index may contain a label that looks exactly like a file path.
Olaf cannot reliably tell which entries it should manage. Sync leaves
unmarked entries alone. A fresh index gives Olaf that distinction.

## Why a rename differs from an edit

Sync compares paths. Renaming a file inside the tree removes one path and
introduces another, so Olaf indexes the new name and removes the old entry.
Replacing audio at the same path leaves the name unchanged. Use
`olaf store -f` to refresh that recording.

Sven keeps enough information to remove a recording by its ID after the
file disappears. Other presets still need the audio to recreate the
fingerprints for deletion. This is why [sync and audio-free deletion](cli.md#remove-data)
are specific to Sven, while portable paths work with every desktop preset.

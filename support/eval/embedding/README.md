# Sven: training and evaluation

Sven is the Small Vector Encoding Network behind the `sven` preset. It turns audio into two
32-byte codes per second. The C code is in `src/olaf_sven*.c`. This folder holds what is
needed to train the network, build its model file and measure recognition.

| File | Purpose |
|---|---|
| [sven_net.py](sven_net.py) | The network and its input. The C code runs the same steps |
| [sven_train.py](sven_train.py) | Trains it to reproduce the codes of a larger network |
| [encode.py](encode.py) | Fits the cell centers and encodes many tracks on a GPU |
| [export.py](export.py) | Writes `targets/cli/olaf_sven.model` |
| [load_index.py](load_index.py), [sven_load.c](sven_load.c) | Load many encoded tracks into an index at once |
| [sven_extract.c](sven_extract.c), [sven_tool.c](sven_tool.c) | Compare the C code with Python, and search prepared codes |
| [final_set.py](final_set.py), [final_queries.py](final_queries.py), [final_run.py](final_run.py) | The final test through the real program |
| [nmfp.py](nmfp.py) | The larger network, [NMFP](https://github.com/raraz15/neural-music-fp) |
| [bake_off.py](bake_off.py), [scale.py](scale.py), [codes.py](codes.py), [search_c.py](search_c.py) | Earlier comparisons with other methods and storage formats |
| [prepare.py](prepare.py), [prepare_codes.py](prepare_codes.py), [overlap.py](overlap.py) | Prepare music collections |

The scripts need Python 3.11, PyTorch, NumPy, SciPy and SoundFile. Keep music, codes and
results outside the repository.

## Make a model

1. Convert the NMFP checkpoint with `nmfp.py convert`, which also checks the port. Encode a
   music collection with `prepare_codes.py`.
2. Cache the same tracks as 8 kHz mono 16-bit files named after their identifier.
3. Train with `sven_train.py`. Damaged audio needs recordings of rooms, microphones and noise,
   for example from the [NMFP dataset](https://zenodo.org/records/15736620) (CC BY 4.0). Every
   twelfth track is kept apart for tests. Exclude other test recordings with `--exclude`.
   Continue from a finished network with `--start`, for example to add new kinds of damage.
   It then stays close to the codes of that network.
4. Fit the cells with `encode.py cells`, then run
   `export.py NET CENTERS targets/cli/olaf_sven.model` and rebuild Olaf.

A model file starts with `SVEN-MODEL-0001`, a newline and the SHA-256 of the rest: the weights
and the cell centers. The digest also identifies the settings of an index, so an index only
works with the model it was made with. **Changing the model means indexing everything again.**

## Check the C code

`python3 support/test/run_v4_tests.py --sanitize` tests the parts and the complete path. The
portable and Apple silicon versions have to give the same results. `sven_extract` reads audio
and writes codes, for a comparison with `encode.py`.

## Credits

- **Music.** About 32,000 recordings in many styles, from classical and jazz to pop, rock and
  electronic music. Some 29,000 were used for training. The others were kept apart for tests.
  No audio is included.
- **Teacher.** The network learned from the weights of NMFP by R. Oguz Araz and others
  ([paper](https://arxiv.org/abs/2506.22661), [weights](https://zenodo.org/records/15719945)),
  available under GPL-3.0-or-later.
- **Damage.** Rooms, microphones and background noise come from the training part of the
  [NMFP dataset](https://zenodo.org/records/15736620), CC BY 4.0. It was made from
  [OpenAIR](https://www.openair.hosted.york.ac.uk/), the Aachen Impulse Response Database, the
  [MIT reverberation survey](https://mcdermottlab.mit.edu/Reverb/IR_Survey.html), a set of
  [microphone responses](https://zenodo.org/records/4633508) and
  [TUT Acoustic Scenes 2016](https://dcase-repo.github.io/dcase_datalist/datasets/scenes/tut_asc_2016_eval.html).
  Check the terms of these sources before other uses.
- **Phone recordings.** SD-RR, described in the [POLARIS paper](https://arxiv.org/abs/2609.14820),
  was only used for tests and to choose settings. It has one phone and one loudspeaker setup.

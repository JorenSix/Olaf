# Limitations and further reading

A noisy or short excerpt may produce too few matching peaks. Repeated passages can
match at several positions. The default matcher assumes fixed playback speed.
[Sven](introduction.md#three-ways-to-recognize-a-recording) can confuse a recording with a live version or remix of it.

Collection size, audio content and the matching strategy affect query speed. See [measurements for the presets](olaf-v4.md) and [benchmarking instructions](testing.md).

## Ideas behind the implementation

Where the main ideas come from, or which work is closely related, and where to find them
in the code. The numbers refer to the reading list below.

| Idea | Reference | Code |
| --- | --- | --- |
| Combine spectral peaks into fingerprints and look for matches with the same time offset | Wang (1) | [`olaf_fp_extractor.c`](../../src/olaf_fp_extractor.c), [`olaf_fp_matcher.c`](../../src/olaf_fp_matcher.c) |
| Describe three peaks by ratios that survive changes of tempo and pitch (`robust`) | Six and Leman (2), Sonnleitner and Widmer (7, 8) | [`olaf_geometry.c`](../../src/olaf_geometry.c) |
| Train a network so that clean and damaged versions of a second of audio get similar codes (`sven`) | Chang and others (9) | [`sven_train.py`](../../support/eval/embedding/sven_train.py) |
| Damage the training audio with recorded rooms, microphones and background noise | Araz and others (10) | [`sven_train.py`](../../support/eval/embedding/sven_train.py) |
| Let a small network learn from the output of a large one | Hinton and others (11) | [`sven_train.py`](../../support/eval/embedding/sven_train.py) |
| Split a convolution in a filter per channel and a mix of channels, which needs far fewer calculations | Howard and others (12) | [`olaf_sven_network.c`](../../src/olaf_sven_network.c) |
| Add the input of a block to its output, which makes deep networks easier to train | He and others (13) | [`olaf_sven_network.c`](../../src/olaf_sven_network.c) |
| Group similar codes in cells and search only the nearest cells, with a precise query and compact stored codes | Jégou and others (14) | [`olaf_sven_index.c`](../../src/olaf_sven_index.c), [`olaf_sven_search.c`](../../src/olaf_sven_search.c) |
| Store one or a few bits for each dimension of a code | Gao and Long (15) | [`olaf_sven_code.c`](../../src/olaf_sven_code.c) |
| Find candidates with single codes, then compare the whole sequence | Agüera y Arcas and others (16) | [`olaf_sven_search.c`](../../src/olaf_sven_search.c) |

## Further Reading

Some relevant reading material about (landmark based) acoustic fingerprinting. The order gives an idea of relevance to the Olaf project.

1. Wang, Avery L. **An Industrial-Strength Audio Search Algorithm** (2003)
2. Six, Joren and Leman, Marc **[Panako - A Scalable Acoustic Fingerprinting System Handling Time-Scale and Pitch Modification](http://www.terasoft.com.tw/conf/ismir2014/proceedings/T048_122_Paper.pdf)** (2014)
3. Cano, Pedro and Batlle, Eloi and Kalker, Ton and Haitsma, Jaap **A Review of Audio Fingerprinting** (2005)
4. Arzt, Andreas and Bock, Sebastian and Widmer, Gerhard **Fast Identification of Piece and Score Position via Symbolic Fingerprinting** (2012)
5. Fenet, Sebastien and Richard, Gael and Grenier, Yves **A Scalable Audio Fingerprint Method with Robustness to Pitch-Shifting** (2011)
6. Ellis, Dan and Whitman, Brian and Porter, Alastair **Echoprint - An Open Music Identification Service** (2011)
7. Sonnleitner, Reinhard and Widmer, Gerhard **Quad-based Audio Fingerprinting Robust To Time And Frequency Scaling** (2014)
8. Sonnleitner, Reinhard and Widmer, Gerhard **[Robust Quad-Based Audio Fingerprinting](http://dx.doi.org/10.1109/TASLP.2015.2509248)** (2015)
9. Chang, Sungkyun and Lee, Donmoon and Park, Jeongsoo and Lim, Hyungui and Lee, Kyogu and Ko, Karam and Han, Yoonchang **[Neural Audio Fingerprint for High-Specific Audio Retrieval Based on Contrastive Learning](https://doi.org/10.1109/icassp39728.2021.9414337)** (2021)
10. Araz, R. Oguz and Cortès-Sebastià, Guillem and Molina, Emilio and Serrà, Joan and Serra, Xavier and Mitsufuji, Yuki and Bogdanov, Dmitry **[Enhancing Neural Audio Fingerprint Robustness to Audio Degradation for Music Identification](https://arxiv.org/abs/2506.22661)** (2025)
11. Hinton, Geoffrey and Vinyals, Oriol and Dean, Jeff **[Distilling the Knowledge in a Neural Network](https://arxiv.org/abs/1503.02531)** (2015)
12. Howard, Andrew G. and others **[MobileNets: Efficient Convolutional Neural Networks for Mobile Vision Applications](https://arxiv.org/abs/1704.04861)** (2017)
13. He, Kaiming and Zhang, Xiangyu and Ren, Shaoqing and Sun, Jian **[Deep Residual Learning for Image Recognition](https://arxiv.org/abs/1512.03385)** (2015)
14. Jégou, Hervé and Douze, Matthijs and Schmid, Cordelia **[Product Quantization for Nearest Neighbor Search](https://doi.org/10.1109/TPAMI.2010.57)** (2011)
15. Gao, Jianyang and Long, Cheng **[RaBitQ: Quantizing High-Dimensional Vectors with a Theoretical Error Bound for Approximate Nearest Neighbor Search](https://arxiv.org/abs/2405.12497)** (2024)
16. Agüera y Arcas, Blaise and others **[Now Playing: Continuous Low-Power Music Recognition](https://arxiv.org/abs/1711.10958)** (2017)
17. Li, Jiheng **[POLARIS: Training-Free Audio Fingerprinting with Saliency-Based Landmarks and Delaunay Grouping](https://arxiv.org/abs/2609.14820)** (2026). Includes the phone recordings used to test Sven.

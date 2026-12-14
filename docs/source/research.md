# Limitations and further reading

## Limitations of Olaf

- The desktop Zig CLI invokes FFmpeg to decode and resample audio. Applications embedding the C core supply PCM samples.
- The CLI can process multiple files in parallel with `--threads`. LMDB allows concurrent readers and serializes write transactions.
- An index must use a consistent extraction profile. Use separate database and cache directories for different profiles.
- Collection size, audio content and the matching strategy affect query speed. See [measurements for the five presets](olaf-v4.md) and [benchmarking instructions](testing.md).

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

The programming style of Olaf attempts to use an OOP inspired way to organize code and divide responsibilities and interfaces. For more information see on this style consult this document about [OOP in C](https://www.state-machine.com/doc/AN_OOP_in_C.pdf). Also of interest is the [Modern C book by Jens Gustedt](https://modernc.gforge.inria.fr/).

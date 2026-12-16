// Olaf: Overly Lightweight Acoustic Fingerprinting
// Copyright (C) 2019-2025  Joren Six

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.

// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

/**
 * @file olaf_reader.h
 * @brief Read raw mono float PCM as fresh samples or overlapping blocks.
 */

#ifndef OLAF_READER_H
#define OLAF_READER_H

    #include "olaf_config.h"

    /** @struct Olaf_Reader
 * @brief Input stream and sample counter for one recording.
 * @see olaf_reader_new, olaf_reader_destroy
 */
/** @typedef Olaf_Reader
 *  Handle returned by @ref olaf_reader_new.
 */
typedef struct Olaf_Reader Olaf_Reader;

    /**
     * @param config Borrowed audio settings, valid until the reader is destroyed.
     * @param source Raw PCM file path, or NULL to read standard input.
     * @return A new reader, or NULL on failure.
     */
    Olaf_Reader * olaf_reader_new(Olaf_Config * config,const char * source);

    /**
     * Shift the previous block by one hop and zero-pad any short read.
     * @param olaf_reader Input stream.
     * @param[in,out] block Reuse the same audioBlockSize floats, initially zero.
     * @return Number of fresh samples, excluding overlap and padding.
     */
    size_t olaf_reader_read(Olaf_Reader * olaf_reader,float * block);

    /**
     * Read fresh PCM into a caller buffer of at least audioStepSize samples.
     * @return Number of valid samples, without overlap or end padding.
     */
    size_t olaf_reader_read_samples(Olaf_Reader *reader, float *samples);

    /** Whether the last read encountered an I/O error. */
    bool olaf_reader_failed(Olaf_Reader *reader);
    /** @return Total input samples read across both read methods. */
    size_t olaf_reader_total_samples_read(Olaf_Reader * olaf_reader);

    /** Close the input stream, including standard input if selected, and free the reader. */
    void olaf_reader_destroy(Olaf_Reader * olaf_reader);


#endif // OLAF_READER_H

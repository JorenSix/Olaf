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
 * @file olaf_sven.h
 *
 * @brief Recognize recordings with Sven, the Small Vector Encoding Network.
 *
 * Audio goes through a spectrum and a small neural network, which gives two codes per
 * second. Extract a recording and store it in an index, or search an index with a query.
 *
 * Nothing in the Sven files allocates memory, apart from LMDB. The structures are large, do
 * not place them on the stack. Use one Olaf_Sven per thread.
 */

#ifndef OLAF_SVEN_H
#define OLAF_SVEN_H

	#include "olaf_sven_index.h"
	#include "olaf_sven_network.h"
	#include "olaf_sven_search.h"
	#include "olaf_sven_spectrum.h"

	enum {
		OLAF_SVEN_FRAMES_PER_STEP = 4, /**< Spectral frames between query vectors. */
		OLAF_SVEN_FRAMES_PER_CODE = 16, /**< Spectral frames between stored codes. */
		OLAF_SVEN_MAX_FRAMES = (OLAF_SVEN_MAX_STEPS - 1) * OLAF_SVEN_FRAMES_PER_STEP + OLAF_SVEN_FRAMES, /**< Frames in the longest query. */
		OLAF_SVEN_MAX_CODES = 1 << 17, /**< Longest recording, 18 hours. */
		OLAF_SVEN_READ_SIZE = 2048 /**< Samples to read at once. */
	};

	enum {
		OLAF_SVEN_MODEL_MAGIC_SIZE = 16, /**< Text that starts a model file. */
		OLAF_SVEN_MODEL_DIGEST_SIZE = 64 /**< Text that identifies the trained numbers. */
	};

	/** The trained numbers. The pointers borrow memory from the caller. */
	typedef struct Olaf_Sven_Model {
		const float * weights; /**< Weights of the network. */
		const int8_t * centers; /**< Centers of the cells. */
	} Olaf_Sven_Model;

	/** The codes of a recording. */
	typedef struct Olaf_Sven_Recording {
		float duration; /**< Duration in seconds. */
		uint32_t count; /**< Number of codes. */
		Olaf_Sven_Code codes[OLAF_SVEN_MAX_CODES]; /**< Codes in time order. */
		uint16_t cells[OLAF_SVEN_MAX_CODES]; /**< The cell of each code. */
	} Olaf_Sven_Recording;

	/**
	 * Read mono audio of OLAF_SVEN_SAMPLE_RATE Hz.
	 * @param context The context given with the callback.
	 * @param samples Receives the samples.
	 * @param count The number of samples to read.
	 * @return The number of samples, less than count at the end, negative after an error.
	 */
	typedef int (*Olaf_Sven_Read_Callback)(void * context, float * samples, int count);

	/** Working memory, owned by the caller. */
	typedef struct Olaf_Sven {
		Olaf_Sven_Spectrum spectrum; /**< Audio to band levels. */
		Olaf_Sven_Network network; /**< Band levels to vectors. */
		Olaf_Sven_Search search; /**< Vectors to matches. */
		float levels[OLAF_SVEN_MAX_FRAMES][OLAF_SVEN_BANDS]; /**< Band levels of recent frames. */
		int frame_count; /**< Number of frames in levels. */
		float samples[OLAF_SVEN_READ_SIZE]; /**< Audio that was read. */
		const float * unused; /**< The first sample that is not used yet. */
		size_t unused_count; /**< Number of samples that are not used yet. */
		size_t sample_count; /**< Samples read from the stream, excluding padding. */
		size_t padding_count; /**< Silent samples added to complete the first vector. */
		Olaf_Sven_Read_Callback read_callback; /**< Source of audio. */
		void * read_context; /**< Argument for read_callback. */
		bool stream_ended; /**< There is no more audio to read. */
		bool stream_failed; /**< Reading failed. */
	} Olaf_Sven;

	/**
	 * Find the parts of a model file in memory.
	 * @param sven_model Receives the pointers.
	 * @param data The contents of the file, aligned to 4 bytes.
	 * @param size The size in bytes.
	 * @return False if this is not a model for this version.
	 */
	bool olaf_sven_model_init(Olaf_Sven_Model * sven_model, const void * data, size_t size);

	/**
	 * Prepare the working memory.
	 * @param sven The memory to initialize.
	 * @param sven_model The model, its data has to outlive sven.
	 * @param fft A real PFFFT setup for OLAF_SVEN_BLOCK_SIZE samples that outlives sven.
	 */
	void olaf_sven_init(Olaf_Sven * sven, const Olaf_Sven_Model * sven_model, struct PFFFT_Setup * fft);

	/** Start with a new audio stream. */
	void olaf_sven_open(Olaf_Sven * sven, Olaf_Sven_Read_Callback read_callback, void * context);

	/**
	 * Calculate the codes of the whole stream.
	 * @param sven The working memory with an open stream.
	 * @param recording Receives the codes.
	 * @return False if reading fails, or if the recording is empty or too long.
	 */
	bool olaf_sven_extract(Olaf_Sven * sven, Olaf_Sven_Recording * recording);

	/**
	 * Search an index with the next part of the stream, at most 20 seconds.
	 * @param sven The working memory with an open stream.
	 * @param sven_index The index to search.
	 * @param query_start Receives the start of this part in seconds.
	 * @param query_stop Receives the end of this part in seconds, the start when there is no more audio.
	 * @return The number of matches in sven->search.matches, from best to worst.
	 */
	size_t olaf_sven_match(Olaf_Sven * sven, Olaf_Sven_Index * sven_index, float * query_start, float * query_stop);

	/** @return How much higher the pitch of the query is than that of the recording. */
	float olaf_sven_pitch_factor(const Olaf_Sven_Match * match);

#endif // OLAF_SVEN_H

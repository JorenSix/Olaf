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
 * @file olaf_sven_search.h
 *
 * @brief Find the recordings that contain a query.
 *
 * First, codes of the query are looked up one by one and similar codes in the index vote
 * for a recording and a position. Then the whole query slides along the recordings with
 * most votes, for a range of playback speeds.
 *
 * Vectors are requested through a callback, only when the search needs them.
 */

#ifndef OLAF_SVEN_SEARCH_H
#define OLAF_SVEN_SEARCH_H

	#include "olaf_sven_code.h"
	#include "olaf_sven_index.h"

	enum {
		OLAF_SVEN_CELLS = 65536, /**< Cells in an index. */
		OLAF_SVEN_STEPS_PER_SECOND = 8, /**< Query vectors per second. An index has two codes per second. */
		OLAF_SVEN_MAX_STEPS = 160, /**< Longest query, 20 seconds. */
		OLAF_SVEN_MAX_PITCHES = 33, /**< Most pitch variants of a query. */
		OLAF_SVEN_MAX_PROBES = 64, /**< Cells to read for each query code. */
		OLAF_SVEN_MAX_NEIGHBORS = 200, /**< Similar codes that vote, for each query code. */
		OLAF_SVEN_MAX_CANDIDATES = 200, /**< Recordings to align with the query. */
		OLAF_SVEN_VOTE_SLOTS = 1 << 20, /**< Size of the hash table with votes. */
		OLAF_SVEN_WINDOW = 56 /**< Most codes of a recording next to a query. */
	};

	/** A recording that resembles the query. */
	typedef struct Olaf_Sven_Match {
		uint32_t audio_id; /**< Audio identifier. */
		float score; /**< How much the similarity stands out from other recordings. */
		float similarity; /**< Average similarity of the aligned codes. */
		float offset; /**< Position of the start of the query in the recording, in seconds. */
		float time_factor; /**< Seconds of the recording per second of the query. */
		int pitch; /**< Best pitch variant. */
	} Olaf_Sven_Match;

	/** Votes for a position in a recording. */
	typedef struct Olaf_Sven_Vote {
		uint32_t track; /**< Number of the first code of the recording. */
		uint16_t second; /**< Position of the middle of the query, in seconds. */
		int8_t pitch; /**< Pitch variant. */
		int8_t used; /**< Zero for a free slot. */
		float score; /**< Sum of the similarities. */
	} Olaf_Sven_Vote;

	/** A cell or code with its similarity, used to keep the best ones. */
	typedef struct Olaf_Sven_Ranked {
		int32_t rank; /**< Larger is more similar. */
		uint32_t item; /**< The cell, or the first code of a recording. */
		uint32_t position; /**< Position of a code in the recording. */
	} Olaf_Sven_Ranked;

	/**
	 * Calculate a vector of the query.
	 * @param context The context given to the search.
	 * @param pitch The pitch variant.
	 * @param step The start of the vector, in steps.
	 * @param vector Receives OLAF_SVEN_DIMENSIONS values of unit length.
	 */
	typedef void (*Olaf_Sven_Vector_Callback)(void * context, int pitch, int step, float * vector);

	/** Working memory for one search at a time, owned by the caller. */
	typedef struct Olaf_Sven_Search {
		const int8_t * centers; /**< Borrowed centers of the cells. */
		Olaf_Sven_Vector_Callback vector_callback; /**< Source of query vectors. */
		void * context; /**< Argument for vector_callback. */
		Olaf_Sven_Query queries[OLAF_SVEN_MAX_PITCHES][OLAF_SVEN_MAX_STEPS]; /**< Query vectors. */
		bool query_ready[OLAF_SVEN_MAX_PITCHES][OLAF_SVEN_MAX_STEPS]; /**< Vectors calculated so far. */
		const Olaf_Sven_Query * current; /**< The query code to look up. */
		int32_t sums[OLAF_SVEN_CELLS]; /**< Similarities with cells or entries. */
		Olaf_Sven_Ranked cells[OLAF_SVEN_MAX_PROBES]; /**< The most similar cells. */
		size_t cell_count; /**< Number of cells. */
		Olaf_Sven_Ranked neighbors[OLAF_SVEN_MAX_NEIGHBORS]; /**< The most similar codes. */
		size_t neighbor_count; /**< Number of codes. */
		Olaf_Sven_Vote votes[OLAF_SVEN_VOTE_SLOTS]; /**< Hash table with votes. */
		Olaf_Sven_Vote candidates[OLAF_SVEN_MAX_CANDIDATES]; /**< Best vote per recording. */
		size_t candidate_count; /**< Number of candidates. */
		float similarities[OLAF_SVEN_WINDOW][OLAF_SVEN_MAX_STEPS]; /**< Codes compared with query vectors. */
		Olaf_Sven_Match matches[OLAF_SVEN_MAX_CANDIDATES]; /**< Aligned candidates. */
	} Olaf_Sven_Search;

	/**
	 * Prepare the working memory.
	 * @param sven_search The memory to initialize.
	 * @param centers OLAF_SVEN_CELLS vectors of OLAF_SVEN_DIMENSIONS bytes that outlive it.
	 *                An index only works with the centers it was made with.
	 */
	void olaf_sven_search_init(Olaf_Sven_Search * sven_search, const int8_t * centers);

	/** @return The cell in which to store a vector. */
	uint16_t olaf_sven_search_cell(Olaf_Sven_Search * sven_search, const float * vector);

	/**
	 * Search an index.
	 * @param sven_search The working memory.
	 * @param sven_index The index.
	 * @param vector_callback Calculates vectors of the query.
	 * @param context Argument for the callback.
	 * @param pitch_count Number of pitch variants.
	 * @param step_count Number of steps in the query.
	 * @return The number of matches, sorted from best to worst in sven_search->matches. Check
	 *         olaf_sven_index_error() when it is zero.
	 */
	size_t olaf_sven_search_run(Olaf_Sven_Search * sven_search, Olaf_Sven_Index * sven_index, Olaf_Sven_Vector_Callback vector_callback, void * context, int pitch_count, int step_count);

#endif // OLAF_SVEN_SEARCH_H

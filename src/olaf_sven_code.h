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
 * @file olaf_sven_code.h
 *
 * @brief Pack and compare the codes of Sven, the Small Vector Encoding Network.
 *
 * A code describes about one second of audio with 128 numbers of two bits. The first
 * half holds the signs and doubles as a sketch for a quick first comparison.
 *
 * The comparisons have a portable version in olaf_sven_compare.c and one for Apple
 * silicon in olaf_sven_compare_neon.c. Link exactly one of them, they return the same values.
 */

#ifndef OLAF_SVEN_CODE_H
#define OLAF_SVEN_CODE_H

	#include <stddef.h>
	#include <stdint.h>

	enum {
		OLAF_SVEN_DIMENSIONS = 128, /**< Numbers in a vector from the network. */
		OLAF_SVEN_SKETCH_BYTES = OLAF_SVEN_DIMENSIONS / 8 /**< Size of the sign bits. */
	};

	/** A stored code. Bit d % 8 of byte d / 8 belongs to dimension d. */
	typedef struct Olaf_Sven_Code {
		uint8_t sign[OLAF_SVEN_SKETCH_BYTES]; /**< Set for positive values. */
		uint8_t large[OLAF_SVEN_SKETCH_BYTES]; /**< Set for values far from zero. */
	} Olaf_Sven_Code;

	/** A query vector prepared for many comparisons, in whole numbers. */
	typedef struct Olaf_Sven_Query {
		int8_t value[OLAF_SVEN_DIMENSIONS]; /**< Vector scaled to -127..127. */
		int16_t subset[OLAF_SVEN_DIMENSIONS / 4][16]; /**< Sums of every selection of four values. */
		int32_t total; /**< Sum of all values. */
		float scale; /**< Converts whole numbers back to vector units. */
	} Olaf_Sven_Query;

	/**
	 * Pack a vector.
	 * @param vector A vector of unit length from the network.
	 * @param code Receives the packed vector.
	 */
	void olaf_sven_code_pack(const float * vector, Olaf_Sven_Code * code);

	/**
	 * Prepare a vector for comparisons.
	 * @param query The query to fill.
	 * @param vector A vector of unit length from the network.
	 */
	void olaf_sven_query_init(Olaf_Sven_Query * query, const float * vector);

	/** @return Factor from a sketch sum to an approximate cosine similarity. */
	float olaf_sven_query_sketch_scale(const Olaf_Sven_Query * query);

	/**
	 * Finish a comparison from its sums. Shared by the versions of olaf_sven_compare_code().
	 * @param query The prepared query.
	 * @param positive Sum of the query values where the code is positive.
	 * @param large Sum of the query values where the code is large.
	 * @param both Sum of the query values where the code is positive and large.
	 * @param large_count Number of large values in the code.
	 * @return Approximate cosine similarity.
	 */
	float olaf_sven_query_similarity(const Olaf_Sven_Query * query, int32_t positive, int32_t large, int32_t both, int large_count);

	/** @return Approximate cosine similarity between a query and a stored code. */
	float olaf_sven_compare_code(const Olaf_Sven_Query * query, const Olaf_Sven_Code * code);

	/**
	 * Compare a query with many sketches, the innermost loop of a search.
	 * @param query The prepared query.
	 * @param sketches The first sketch, followed by others every stride bytes.
	 * @param stride Distance between sketches in bytes.
	 * @param count Number of sketches.
	 * @param sums Receives a whole number per sketch, larger is more similar.
	 */
	void olaf_sven_compare_sketches(const Olaf_Sven_Query * query, const uint8_t * sketches, size_t stride, size_t count, int32_t * sums);

	/**
	 * Compare a query with vectors of one byte per dimension.
	 * @param query The prepared query.
	 * @param centers Vectors of OLAF_SVEN_DIMENSIONS bytes with a common scale.
	 * @param count Number of vectors.
	 * @param sums Receives a whole number per vector, larger is more similar.
	 */
	void olaf_sven_compare_centers(const Olaf_Sven_Query * query, const int8_t * centers, size_t count, int32_t * sums);

#endif // OLAF_SVEN_CODE_H

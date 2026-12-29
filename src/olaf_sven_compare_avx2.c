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
 * @file olaf_sven_compare_avx2.c
 * @brief Compare Sven codes, sketches and cell centers using AVX2.
 */

#include <immintrin.h>
#include <string.h>

#include "olaf_sven_code.h"

_Static_assert(OLAF_SVEN_DIMENSIONS == 128, "AVX2 comparisons expect 128 dimensions");

static inline int32_t sum_lanes(__m256i sums){
	__m128i total = _mm_add_epi32(_mm256_castsi256_si128(sums), _mm256_extracti128_si256(sums, 1));
	total = _mm_add_epi32(total, _mm_srli_si128(total, 8));
	return _mm_cvtsi128_si32(_mm_add_epi32(total, _mm_srli_si128(total, 4)));
}

//Expand four bytes into 32 unsigned 0/1 values in dimension order.
static inline __m256i expand_bits(const uint8_t * bytes){
	int bits;
	memcpy(&bits, bytes, sizeof(bits));
	const __m256i select = _mm256_set_epi64x(0x0303030303030303LL, 0x0202020202020202LL, 0x0101010101010101LL, 0);
	const __m256i mask = _mm256_set1_epi64x(0x8040201008040201ULL);
	const __m256i repeated = _mm256_shuffle_epi8(_mm256_set1_epi32(bits), select);
	return _mm256_and_si256(_mm256_cmpeq_epi8(_mm256_and_si256(repeated, mask), mask), _mm256_set1_epi8(1));
}

//Each lane adds at most eight signed query bytes, safely within 16 bits.
static inline int32_t selected_sum(const Olaf_Sven_Query * query, const uint8_t * bits){
	__m256i sums = _mm256_setzero_si256();
	for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d += 32){
		const __m256i values = _mm256_loadu_si256((const __m256i *) (query->value + d));
		sums = _mm256_add_epi16(sums, _mm256_maddubs_epi16(expand_bits(bits + d / 8), values));
	}
	return sum_lanes(_mm256_madd_epi16(sums, _mm256_set1_epi16(1)));
}

float olaf_sven_compare_code(const Olaf_Sven_Query * query, const Olaf_Sven_Code * code){
	uint8_t both[OLAF_SVEN_SKETCH_BYTES];
	int count = 0;
	for(int i = 0 ; i < OLAF_SVEN_SKETCH_BYTES ; i++){
		both[i] = code->sign[i] & code->large[i];
		count += __builtin_popcount(code->large[i]);
	}
	return olaf_sven_query_similarity(query, selected_sum(query, code->sign), selected_sum(query, code->large), selected_sum(query, both), count);
}

void olaf_sven_compare_sketches(const Olaf_Sven_Query * query, const uint8_t * sketches, size_t stride, size_t count, int32_t * sums){
	for(size_t i = 0 ; i < count ; i++){
		sums[i] = 2 * selected_sum(query, sketches + i * stride) - query->total;
	}
}

void olaf_sven_compare_centers(const Olaf_Sven_Query * query, const int8_t * centers, size_t count, int32_t * sums){
	//Widen both signed inputs before multiplication to avoid saturating pairwise sums.
	__m256i values[OLAF_SVEN_DIMENSIONS / 16];
	for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d += 16){
		values[d / 16] = _mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *) (query->value + d)));
	}
	for(size_t i = 0 ; i < count ; i++){
		const int8_t * center = centers + i * OLAF_SVEN_DIMENSIONS;
		__m256i sum = _mm256_setzero_si256();
		for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d += 16){
			const __m256i part = _mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *) (center + d)));
			sum = _mm256_add_epi32(sum, _mm256_madd_epi16(values[d / 16], part));
		}
		sums[i] = sum_lanes(sum);
	}
}

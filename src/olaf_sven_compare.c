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
 * @file olaf_sven_compare.c
 *
 * @brief Portable comparison of Sven codes, four dimensions per table lookup.
 */

#include "olaf_sven_code.h"

static const uint8_t bits_set[16] = {0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4};

float olaf_sven_compare_code(const Olaf_Sven_Query * query, const Olaf_Sven_Code * code){
	int32_t positive = 0, large = 0, both = 0;
	int large_count = 0;

	for(int i = 0 ; i < OLAF_SVEN_SKETCH_BYTES ; i++){
		const int16_t * low = query->subset[2 * i];
		const int16_t * high = query->subset[2 * i + 1];
		const unsigned s = code->sign[i];
		const unsigned l = code->large[i];
		const unsigned b = s & l;

		positive += low[s & 15] + high[s >> 4];
		large += low[l & 15] + high[l >> 4];
		both += low[b & 15] + high[b >> 4];
		large_count += bits_set[l & 15] + bits_set[l >> 4];
	}
	return olaf_sven_query_similarity(query, positive, large, both, large_count);
}

void olaf_sven_compare_sketches(const Olaf_Sven_Query * query, const uint8_t * sketches, size_t stride, size_t count, int32_t * sums){
	for(size_t i = 0 ; i < count ; i++){
		const uint8_t * sign = sketches + i * stride;
		int32_t positive = 0;
		for(int j = 0 ; j < OLAF_SVEN_SKETCH_BYTES ; j++){
			positive += query->subset[2 * j][sign[j] & 15] + query->subset[2 * j + 1][sign[j] >> 4];
		}
		sums[i] = 2 * positive - query->total;
	}
}

void olaf_sven_compare_centers(const Olaf_Sven_Query * query, const int8_t * centers, size_t count, int32_t * sums){
	for(size_t i = 0 ; i < count ; i++){
		const int8_t * center = centers + i * OLAF_SVEN_DIMENSIONS;
		int32_t sum = 0;
		for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d++){
			sum += query->value[d] * center[d];
		}
		sums[i] = sum;
	}
}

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
 * @file olaf_sven_code.c
 *
 * @brief Packs Sven vectors into two bits per dimension and prepares queries.
 */

#include <math.h>
#include <string.h>

#include "olaf_sven_code.h"

// The values of a vector of unit length are close to a normal distribution with
// variance 1/128. These are the best two bit levels for a normal distribution,
// expressed in its standard deviation.
#define SVEN_DEVIATION 0.08838834764831845f
#define SVEN_LIMIT (0.9815988f * SVEN_DEVIATION)
#define SVEN_SMALL (0.4527859f * SVEN_DEVIATION)
#define SVEN_LARGE (1.5104099f * SVEN_DEVIATION)

void olaf_sven_code_pack(const float * vector, Olaf_Sven_Code * code){
	memset(code, 0, sizeof(Olaf_Sven_Code));
	for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d++){
		const uint8_t bit = (uint8_t) (1u << (d % 8));
		if(vector[d] > 0) code->sign[d / 8] |= bit;
		if(fabsf(vector[d]) > SVEN_LIMIT) code->large[d / 8] |= bit;
	}
}

void olaf_sven_query_init(Olaf_Sven_Query * query, const float * vector){
	float peak = 0;
	for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d++){
		if(fabsf(vector[d]) > peak) peak = fabsf(vector[d]);
	}

	query->scale = peak / 127;
	query->total = 0;
	for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d++){
		query->value[d] = peak > 0 ? (int8_t) lrintf(vector[d] / query->scale) : 0;
		query->total += query->value[d];
	}

	//Four bits of a code select one of 16 sums, this replaces four additions by a lookup.
	for(int row = 0 ; row < OLAF_SVEN_DIMENSIONS / 4 ; row++){
		const int8_t * value = query->value + 4 * row;
		for(int i = 0 ; i < 16 ; i++){
			int sum = 0;
			for(int bit = 0 ; bit < 4 ; bit++){
				if(i & (1 << bit)) sum += value[bit];
			}
			query->subset[row][i] = (int16_t) sum;
		}
	}
}

float olaf_sven_query_sketch_scale(const Olaf_Sven_Query * query){
	//A sketch stands for 128 values of equal size
	return query->scale * SVEN_DEVIATION;
}

float olaf_sven_query_similarity(const Olaf_Sven_Query * query, int32_t positive, int32_t large, int32_t both, int large_count){
	//Counting the positive half twice and removing the total applies the signs.
	const float all = (float) (2 * positive - query->total);
	const float extra = (float) (2 * both - large);

	//The length of a packed vector only depends on its number of large values.
	const float squared_length = large_count * SVEN_LARGE * SVEN_LARGE + (OLAF_SVEN_DIMENSIONS - large_count) * SVEN_SMALL * SVEN_SMALL;

	return query->scale * (SVEN_SMALL * all + (SVEN_LARGE - SVEN_SMALL) * extra) / sqrtf(squared_length);
}

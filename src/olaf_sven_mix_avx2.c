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
 * @file olaf_sven_mix_avx2.c
 * @brief Mix four output channels over sixteen positions at a time on x86.
 */

#include <immintrin.h>

#include "olaf_sven_network.h"

enum { GROUP = 4, VALUES = 16 };

void olaf_sven_mix(const float * weights, const float * bias, const float * in, float * out, int in_channels, int out_channels, int size){
	for(int o = 0 ; o < out_channels ; o += GROUP){
		for(int start = 0 ; start < size ; start += VALUES){
			__m256 first[GROUP], second[GROUP];
			for(int g = 0 ; g < GROUP ; g++) first[g] = second[g] = _mm256_set1_ps(bias[o + g]);

			for(int i = 0 ; i < in_channels ; i++){
				const float * values = in + i * size + start;
				const __m256 a = _mm256_loadu_ps(values);
				const __m256 b = _mm256_loadu_ps(values + 8);
				for(int g = 0 ; g < GROUP ; g++){
					const __m256 w = _mm256_set1_ps(weights[(o + g) * in_channels + i]);
					first[g] = _mm256_add_ps(first[g], _mm256_mul_ps(w, a));
					second[g] = _mm256_add_ps(second[g], _mm256_mul_ps(w, b));
				}
			}
			for(int g = 0 ; g < GROUP ; g++){
				float * result = out + (o + g) * size + start;
				_mm256_storeu_ps(result, first[g]);
				_mm256_storeu_ps(result + 8, second[g]);
			}
		}
	}
}

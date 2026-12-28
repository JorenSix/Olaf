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
 * @file olaf_sven_mix.c
 *
 * @brief Portable channel mixing for the Sven network.
 */

#include <string.h>

#include "olaf_sven_network.h"

enum { LANES = 8, GROUP = 4 };

//The inner loops have a fixed length, so compilers can use the SIMD instructions of any target.
void olaf_sven_mix(const float * weights, const float * bias, const float * in, float * out, int in_channels, int out_channels, int size){
	for(int start = 0 ; start < size ; start += LANES){
		for(int o = 0 ; o < out_channels ; o += GROUP){
			float sum[GROUP][LANES];
			for(int g = 0 ; g < GROUP ; g++){
				for(int lane = 0 ; lane < LANES ; lane++) sum[g][lane] = bias[o + g];
			}
			for(int i = 0 ; i < in_channels ; i++){
				const float * values = in + i * size + start;
				for(int g = 0 ; g < GROUP ; g++){
					const float weight = weights[(o + g) * in_channels + i];
					for(int lane = 0 ; lane < LANES ; lane++) sum[g][lane] += weight * values[lane];
				}
			}
			for(int g = 0 ; g < GROUP ; g++){
				memcpy(out + (o + g) * size + start, sum[g], sizeof(sum[g]));
			}
		}
	}
}

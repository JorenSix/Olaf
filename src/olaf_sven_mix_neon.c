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
 * @file olaf_sven_mix_neon.c
 *
 * @brief Channel mixing for the Sven network on Apple silicon, in half precision.
 *
 * Half precision handles twice as many values per instruction. About two of a thousand bits
 * in a code then differ from the portable version, which has no effect on recognition.
 */

#include <arm_neon.h>

#include "olaf_sven_network.h"

//Outputs are calculated in blocks of 16 values for 8 channels, so all sums fit in registers.
enum { VALUES = 16, CHANNELS = 8, MOST_IN_CHANNELS = 384 };

static void to_half(const float * in, float16_t * out, int count){
	for(int i = 0 ; i < count ; i++) out[i] = (float16_t) in[i];
}

//The weights are ordered by input channel, with one weight for every output channel.
static void mix_block(const float16_t * weights, const float * bias, const float16_t * in, float * out, int in_channels, int size){
	float16x8_t first[CHANNELS], second[CHANNELS];
	for(int c = 0 ; c < CHANNELS ; c++) first[c] = second[c] = vdupq_n_f16(0);

	for(int i = 0 ; i < in_channels ; i++){
		const float16x8_t a = vld1q_f16(in + i * size);
		const float16x8_t b = vld1q_f16(in + i * size + 8);
		for(int c = 0 ; c < CHANNELS ; c++){
			first[c] = vfmaq_n_f16(first[c], a, weights[i * CHANNELS + c]);
			second[c] = vfmaq_n_f16(second[c], b, weights[i * CHANNELS + c]);
		}
	}

	for(int c = 0 ; c < CHANNELS ; c++){
		float16_t sums[VALUES];
		vst1q_f16(sums, first[c]);
		vst1q_f16(sums + 8, second[c]);
		for(int i = 0 ; i < VALUES ; i++) out[c * size + i] = bias[c] + sums[i];
	}
}

void olaf_sven_mix(const float * weights, const float * bias, const float * in, float * out, int in_channels, int out_channels, int size){
	float16_t half_in[OLAF_SVEN_BLOCK_VALUES];
	float16_t half_weights[MOST_IN_CHANNELS * CHANNELS];
	to_half(in, half_in, in_channels * size);

	for(int c = 0 ; c < out_channels ; c += CHANNELS){
		for(int i = 0 ; i < in_channels ; i++){
			for(int j = 0 ; j < CHANNELS ; j++) half_weights[i * CHANNELS + j] = (float16_t) weights[(c + j) * in_channels + i];
		}
		for(int start = 0 ; start < size ; start += VALUES){
			mix_block(half_weights, bias + c, half_in + start, out + c * size + start, in_channels, size);
		}
	}
}

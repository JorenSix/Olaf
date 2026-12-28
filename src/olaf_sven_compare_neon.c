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
 * @file olaf_sven_compare_neon.c
 *
 * @brief Comparison of Sven codes for Apple silicon, 16 dimensions per instruction.
 *
 * Needs the ARM dot product instructions, which every Mac with Apple silicon has.
 */

#include <arm_neon.h>

#include "olaf_sven_code.h"

enum { PARTS = OLAF_SVEN_DIMENSIONS / 16 };

//Expand 16 bits to 16 bytes: -1 where a bit is set and 0 elsewhere.
static inline int8x16_t expand_bits(uint8x16_t bytes, int part){
	const uint8x16_t bit = vreinterpretq_u8_u64(vdupq_n_u64(0x8040201008040201u));
	const uint8x16_t select = vcombine_u8(vdup_n_u8((uint8_t) (2 * part)), vdup_n_u8((uint8_t) (2 * part + 1)));
	return vreinterpretq_s8_u8(vtstq_u8(vqtbl1q_u8(bytes, select), bit));
}

float olaf_sven_compare_code(const Olaf_Sven_Query * query, const Olaf_Sven_Code * code){
	const uint8x16_t s = vld1q_u8(code->sign);
	const uint8x16_t l = vld1q_u8(code->large);
	const uint8x16_t b = vandq_u8(s, l);
	int32x4_t positive = vdupq_n_s32(0), large = vdupq_n_s32(0), both = vdupq_n_s32(0);

	for(int part = 0 ; part < PARTS ; part++){
		const int8x16_t value = vld1q_s8(query->value + 16 * part);
		positive = vdotq_s32(positive, value, expand_bits(s, part));
		large = vdotq_s32(large, value, expand_bits(l, part));
		both = vdotq_s32(both, value, expand_bits(b, part));
	}

	//The expanded bits are -1, so every sum is negated.
	return olaf_sven_query_similarity(query, -vaddvq_s32(positive), -vaddvq_s32(large), -vaddvq_s32(both), vaddvq_u8(vcntq_u8(l)));
}

void olaf_sven_compare_sketches(const Olaf_Sven_Query * query, const uint8_t * sketches, size_t stride, size_t count, int32_t * sums){
	for(size_t i = 0 ; i < count ; i++){
		const uint8x16_t sign = vld1q_u8(sketches + i * stride);
		int32x4_t even = vdupq_n_s32(0), odd = vdupq_n_s32(0);
		for(int part = 0 ; part < PARTS ; part += 2){
			even = vdotq_s32(even, vld1q_s8(query->value + 16 * part), expand_bits(sign, part));
			odd = vdotq_s32(odd, vld1q_s8(query->value + 16 * part + 16), expand_bits(sign, part + 1));
		}
		sums[i] = -2 * vaddvq_s32(vaddq_s32(even, odd)) - query->total;
	}
}

void olaf_sven_compare_centers(const Olaf_Sven_Query * query, const int8_t * centers, size_t count, int32_t * sums){
	for(size_t i = 0 ; i < count ; i++){
		const int8_t * center = centers + i * OLAF_SVEN_DIMENSIONS;
		int32x4_t even = vdupq_n_s32(0), odd = vdupq_n_s32(0);
		for(int part = 0 ; part < PARTS ; part += 2){
			even = vdotq_s32(even, vld1q_s8(query->value + 16 * part), vld1q_s8(center + 16 * part));
			odd = vdotq_s32(odd, vld1q_s8(query->value + 16 * part + 16), vld1q_s8(center + 16 * part + 16));
		}
		sums[i] = vaddvq_s32(vaddq_s32(even, odd));
	}
}

// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_sven_compare_neon.c
 *
 * @brief Comparison of Sven codes for Apple silicon, 16 dimensions per instruction.
 *
 * Needs the ARM dot product instructions, which every Apple silicon Mac has. Returns
 * exactly the same values as olaf_sven_compare.c.
 */

#include "olaf_sven_code.h"
#include <arm_neon.h>

/* Expand 16 bits to 16 bytes that are -1 where a bit is set and 0 elsewhere. */
static inline int8x16_t expand(uint8x16_t bytes, int pair) {
    static const uint8_t select[8][16] = {
        {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1},
        {2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3},
        {4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5},
        {6, 6, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7},
        {8, 8, 8, 8, 8, 8, 8, 8, 9, 9, 9, 9, 9, 9, 9, 9},
        {10, 10, 10, 10, 10, 10, 10, 10, 11, 11, 11, 11, 11, 11, 11, 11},
        {12, 12, 12, 12, 12, 12, 12, 12, 13, 13, 13, 13, 13, 13, 13, 13},
        {14, 14, 14, 14, 14, 14, 14, 14, 15, 15, 15, 15, 15, 15, 15, 15},
    };
    const uint8x16_t bit = vreinterpretq_u8_u64(vdupq_n_u64(0x8040201008040201u));
    return vreinterpretq_s8_u8(vtstq_u8(vqtbl1q_u8(bytes, vld1q_u8(select[pair])), bit));
}

float olaf_sven_similarity(const Olaf_Sven_Query *query, const Olaf_Sven_Code *code) {
    const uint8x16_t s = vld1q_u8(code->sign), l = vld1q_u8(code->large), b = vandq_u8(s, l);
    int32x4_t positive = vdupq_n_s32(0), large = positive, both = positive;
    for (int pair = 0; pair < OLAF_SVEN_DIMENSIONS / 16; ++pair) {
        const int8x16_t value = vld1q_s8(query->value + 16 * pair);
        positive = vdotq_s32(positive, value, expand(s, pair));
        large = vdotq_s32(large, value, expand(l, pair));
        both = vdotq_s32(both, value, expand(b, pair));
    }
    // The masks are -1, so every sum is negated.
    return olaf_sven_combine(query, -vaddvq_s32(positive), -vaddvq_s32(large),
                             -vaddvq_s32(both), vaddvq_u8(vcntq_u8(l)));
}

void olaf_sven_sketch_sums(const Olaf_Sven_Query *query, const uint8_t *records,
                           size_t stride, size_t count, int32_t *sums) {
    int8x16_t value[OLAF_SVEN_DIMENSIONS / 16];
    for (int pair = 0; pair < OLAF_SVEN_DIMENSIONS / 16; ++pair)
        value[pair] = vld1q_s8(query->value + 16 * pair);
    for (size_t i = 0; i < count; ++i) {
        const uint8x16_t sign = vld1q_u8(records + i * stride);
        int32x4_t even = vdupq_n_s32(0), odd = even;
        for (int pair = 0; pair < OLAF_SVEN_DIMENSIONS / 16; pair += 2) {
            even = vdotq_s32(even, value[pair], expand(sign, pair));
            odd = vdotq_s32(odd, value[pair + 1], expand(sign, pair + 1));
        }
        sums[i] = -2 * vaddvq_s32(vaddq_s32(even, odd)) - query->total;
    }
}

void olaf_sven_center_sums(const Olaf_Sven_Query *query, const int8_t *centers, size_t count,
                           int32_t *sums) {
    int8x16_t value[OLAF_SVEN_DIMENSIONS / 16];
    for (int part = 0; part < OLAF_SVEN_DIMENSIONS / 16; ++part)
        value[part] = vld1q_s8(query->value + 16 * part);
    for (size_t i = 0; i < count; ++i, centers += OLAF_SVEN_DIMENSIONS) {
        int32x4_t even = vdupq_n_s32(0), odd = even;
        for (int part = 0; part < OLAF_SVEN_DIMENSIONS / 16; part += 2) {
            even = vdotq_s32(even, value[part], vld1q_s8(centers + 16 * part));
            odd = vdotq_s32(odd, value[part + 1], vld1q_s8(centers + 16 * part + 16));
        }
        sums[i] = vaddvq_s32(vaddq_s32(even, odd));
    }
}

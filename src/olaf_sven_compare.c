// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_sven_compare.c
 *
 * @brief Portable comparison of Sven codes, four dimensions per table lookup.
 */

#include "olaf_sven_code.h"

static const uint8_t bits_set[16] = {0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4};

float olaf_sven_similarity(const Olaf_Sven_Query *query, const Olaf_Sven_Code *code) {
    int32_t positive = 0, large = 0, both = 0;
    int count = 0;
    for (int byte = 0; byte < OLAF_SVEN_SKETCH_BYTES; ++byte) {
        const int16_t *low = query->subset[2 * byte], *high = query->subset[2 * byte + 1];
        const unsigned s = code->sign[byte], l = code->large[byte], b = s & l;
        positive += low[s & 15] + high[s >> 4];
        large += low[l & 15] + high[l >> 4];
        both += low[b & 15] + high[b >> 4];
        count += bits_set[l & 15] + bits_set[l >> 4];
    }
    return olaf_sven_combine(query, positive, large, both, count);
}

void olaf_sven_sketch_sums(const Olaf_Sven_Query *query, const uint8_t *records,
                           size_t stride, size_t count, int32_t *sums) {
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *sign = records + i * stride;
        int32_t positive = 0;
        for (int byte = 0; byte < OLAF_SVEN_SKETCH_BYTES; ++byte)
            positive += query->subset[2 * byte][sign[byte] & 15] +
                        query->subset[2 * byte + 1][sign[byte] >> 4];
        sums[i] = 2 * positive - query->total;
    }
}

void olaf_sven_center_sums(const Olaf_Sven_Query *query, const int8_t *centers, size_t count,
                           int32_t *sums) {
    for (size_t i = 0; i < count; ++i) {
        const int8_t *center = centers + i * OLAF_SVEN_DIMENSIONS;
        int32_t sum = 0;
        for (int d = 0; d < OLAF_SVEN_DIMENSIONS; ++d) sum += query->value[d] * center[d];
        sums[i] = sum;
    }
}

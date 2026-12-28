// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_sven_code.c
 *
 * @brief Packs Sven vectors into two bits per dimension and prepares queries.
 */

#include "olaf_sven_code.h"
#include <math.h>
#include <string.h>

/* A rotated unit vector has nearly normal values with variance 1/128. These are the
 * best two-bit levels for a normal distribution, in units of its standard deviation. */
#define SVEN_DEVIATION 0.08838834764831845f
#define SVEN_LIMIT (0.9815988f * SVEN_DEVIATION)
#define SVEN_SMALL (0.4527859f * SVEN_DEVIATION)
#define SVEN_LARGE (1.5104099f * SVEN_DEVIATION)

void olaf_sven_code_pack(const float *vector, Olaf_Sven_Code *code) {
    memset(code, 0, sizeof(*code));
    for (int d = 0; d < OLAF_SVEN_DIMENSIONS; ++d) {
        const uint8_t bit = (uint8_t)(1u << (d % 8));
        if (vector[d] > 0) code->sign[d / 8] |= bit;
        if (fabsf(vector[d]) > SVEN_LIMIT) code->large[d / 8] |= bit;
    }
}

void olaf_sven_query_init(Olaf_Sven_Query *query, const float *vector) {
    float peak = 0;
    for (int d = 0; d < OLAF_SVEN_DIMENSIONS; ++d)
        if (fabsf(vector[d]) > peak) peak = fabsf(vector[d]);
    query->scale = peak / 127;
    query->total = 0;
    for (int d = 0; d < OLAF_SVEN_DIMENSIONS; ++d) {
        query->value[d] = peak > 0 ? (int8_t)lrintf(vector[d] / query->scale) : 0;
        query->total += query->value[d];
    }
    for (int row = 0; row < OLAF_SVEN_DIMENSIONS / 4; ++row) {
        const int8_t *v = query->value + 4 * row;
        for (int i = 0; i < 16; ++i)
            query->subset[row][i] = (int16_t)((i & 1) * v[0] + (i >> 1 & 1) * v[1] +
                                              (i >> 2 & 1) * v[2] + (i >> 3) * v[3]);
    }
}

float olaf_sven_sketch_scale(const Olaf_Sven_Query *query) {
    return query->scale * SVEN_DEVIATION; // A sketch has 128 values of equal size.
}

float olaf_sven_combine(const Olaf_Sven_Query *query, int32_t positive, int32_t large,
                        int32_t both, int count) {
    // Selecting the positive half twice and removing the total applies the signs.
    const float all = (float)(2 * positive - query->total);
    const float extra = (float)(2 * both - large);
    const float squared = count * SVEN_LARGE * SVEN_LARGE +
                          (OLAF_SVEN_DIMENSIONS - count) * SVEN_SMALL * SVEN_SMALL;
    return query->scale * (SVEN_SMALL * all + (SVEN_LARGE - SVEN_SMALL) * extra) / sqrtf(squared);
}

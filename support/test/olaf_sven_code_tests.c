// SPDX-License-Identifier: AGPL-3.0-or-later
// Link with olaf_sven_code, one version of olaf_sven_compare and the math library.
// Prints a digest of all results, which must be equal for every version.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "olaf_sven_code.h"

static uint32_t state = 1;

static float uniform(void) {
    state = state * 1664525u + 1013904223u;
    return (state >> 8) / 16777216.0f;
}

/* Sums of uniform values are close enough to a normal distribution. */
static void random_unit(float *v) {
    float squared = 0;
    for (int d = 0; d < OLAF_SVEN_DIMENSIONS; ++d) {
        v[d] = -6;
        for (int i = 0; i < 12; ++i) v[d] += uniform();
        squared += v[d] * v[d];
    }
    for (int d = 0; d < OLAF_SVEN_DIMENSIONS; ++d) v[d] /= sqrtf(squared);
}

/* Direct evaluation from the documented bit layout, independent of the tables. */
static float reference(const float *q, const Olaf_Sven_Code *code, int sketch) {
    double dot = 0, squared = 0;
    for (int d = 0; d < OLAF_SVEN_DIMENSIONS; ++d) {
        const int large = !sketch && (code->large[d / 8] >> (d % 8) & 1);
        const double level = large ? 1.5104099 : 0.4527859;
        dot += (code->sign[d / 8] >> (d % 8) & 1 ? level : -level) * q[d];
        squared += level * level;
    }
    return (float)(dot / sqrt(squared));
}

static uint32_t digest = 2166136261u;

static void add(const void *data, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) digest = (digest ^ ((const uint8_t *)data)[i]) * 16777619u;
}

/* Sketch similarity of one code, read from the middle of unaligned 20-byte records. */
static float sketch(const Olaf_Sven_Query *query, const Olaf_Sven_Code *code) {
    uint8_t records[61] = {0};
    int32_t sums[3];
    memcpy(records + 21, code->sign, OLAF_SVEN_SKETCH_BYTES);
    olaf_sven_sketch_sums(query, records + 1, 20, 3, sums);
    assert(sums[0] == -query->total && sums[2] == -query->total);
    add(sums, sizeof(sums));
    return sums[1] * olaf_sven_sketch_scale(query);
}

/* Compare against a direct sum over the published query values. */
static void check_centers(const Olaf_Sven_Query *query) {
    static int8_t centers[5 * OLAF_SVEN_DIMENSIONS];
    int32_t sums[5];
    for (size_t i = 0; i < sizeof(centers); ++i) centers[i] = (int8_t)(uniform() * 255 - 127);
    olaf_sven_center_sums(query, centers, 5, sums);
    for (int i = 0; i < 5; ++i) {
        int32_t sum = 0;
        for (int d = 0; d < OLAF_SVEN_DIMENSIONS; ++d)
            sum += query->value[d] * centers[i * OLAF_SVEN_DIMENSIONS + d];
        assert(sums[i] == sum);
    }
    add(sums, sizeof(sums));
}

int main(void) {
    assert(sizeof(Olaf_Sven_Code) == OLAF_SVEN_CODE_BYTES && OLAF_SVEN_CODE_BYTES == 32);
    float a[OLAF_SVEN_DIMENSIONS], b[OLAF_SVEN_DIMENSIONS];
    static Olaf_Sven_Query query;
    Olaf_Sven_Code code;

    memset(a, 0, sizeof(a));
    a[0] = 1;
    a[9] = -1;
    a[127] = 0.01f;
    olaf_sven_code_pack(a, &code);
    assert(code.sign[0] == 1 && code.sign[1] == 0 && code.sign[15] == 128);
    assert(code.large[0] == 1 && code.large[1] == 2 && code.large[15] == 0);

    double worst = 1, total = 0;
    for (int round = 0; round < 2000; ++round) {
        random_unit(a);
        random_unit(b);
        olaf_sven_query_init(&query, a);
        olaf_sven_code_pack(b, &code);
        check_centers(&query);
        assert(fabsf(olaf_sven_similarity(&query, &code) - reference(a, &code, 0)) < 5e-3f);
        assert(fabsf(sketch(&query, &code) - reference(a, &code, 1)) < 5e-3f);
        olaf_sven_code_pack(a, &code);
        const float self = olaf_sven_similarity(&query, &code);
        add(&self, sizeof(self));
        assert(self > sketch(&query, &code));
        if (self < worst) worst = self;
        total += self;
    }
    assert(worst > 0.88 && total / 2000 > 0.93);

    memset(a, 0, sizeof(a));
    olaf_sven_query_init(&query, a);
    assert(olaf_sven_similarity(&query, &code) == 0);
    printf("olaf_sven_code: average self-similarity %.3f, lowest %.3f, digest %08x\n",
           total / 2000, worst, (unsigned)digest);
    return 0;
}

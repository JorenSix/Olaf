// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
#include "gbr_vector.h"

#include <math.h>

void gbr_complex_mul(float ar, float ai, float br, float bi,
                     float *rr, float *ri) {
    *rr = ar * br - ai * bi;
    *ri = ar * bi + ai * br;
}

void gbr_elementwise_product(float *r, const float *a, const float *b,
                             size_t n) {
    for (size_t i = 0; i < n; i++) {
        float ar = a[2 * i], ai = a[2 * i + 1];
        float br = b[2 * i], bi = b[2 * i + 1];
        r[2 * i] = ar * br - ai * bi;
        r[2 * i + 1] = ar * bi + ai * br;
    }
}

void gbr_elementwise_product_real(float *r, const float *a, const float *k,
                                  size_t n) {
    for (size_t i = 0; i < n; i++) {
        r[2 * i] = a[2 * i] * k[i];
        r[2 * i + 1] = a[2 * i + 1] * k[i];
    }
}

void gbr_elementwise_product_times_scalar(float *r, const float *a,
                                          const float *b, float sr, float si,
                                          size_t n) {
    for (size_t i = 0; i < n; i++) {
        float ar = a[2 * i], ai = a[2 * i + 1];
        float br = b[2 * i], bi = b[2 * i + 1];
        float pr = ar * br - ai * bi;
        float pi = ar * bi + ai * br;
        r[2 * i] = pr * sr - pi * si;
        r[2 * i + 1] = pr * si + pi * sr;
    }
}

void gbr_complex_magnitude(const float *in, float *out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        float re = in[2 * i], im = in[2 * i + 1];
        out[i] = sqrtf(re * re + im * im);
    }
}

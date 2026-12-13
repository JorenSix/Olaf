// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Naive vector math for the ANSI C port of Gaborator.
//
// Port of the non-SSE reference paths in gaborator/vector_math.h. The C++
// build leaves GABORATOR_USE_SSE3_INTRINSICS undefined, so these naive forms
// are the active implementations there too. Complex values are interleaved
// single-precision floats: value i is (v[2*i], v[2*i+1]) = (re, im). No
// alignment requirement (unlike the FFT path).

#ifndef GBR_VECTOR_H
#define GBR_VECTOR_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Complex multiply (ar,ai)*(br,bi) -> (*rr,*ri). */
void gbr_complex_mul(float ar, float ai, float br, float bi,
                     float *rr, float *ri);

/** Elementwise complex product: r[i] = a[i] * b[i], for n complex elements. */
void gbr_elementwise_product(float *r, const float *a, const float *b,
                             size_t n);

/** Elementwise complex-times-real product: r[i] = a[i] * k[i], where k is a
 *  real float vector (one real per complex element). Matches the complex x real
 *  elementwise_product overload in gaborator/vector_math.h (SSE disabled). */
void gbr_elementwise_product_real(float *r, const float *a, const float *k,
                                  size_t n);

/** Elementwise complex product times a complex scalar: r[i] = a[i]*b[i]*(sr,si). */
void gbr_elementwise_product_times_scalar(float *r, const float *a,
                                          const float *b, float sr, float si,
                                          size_t n);

/** Complex magnitude: out[i] = |in[i]|, for n complex inputs / n real outputs. */
void gbr_complex_magnitude(const float *in, float *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif

// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Power-of-two resampling (two-lobe Lanczos / triangular kernel), ported from
// gaborator/resample2.h for the float image-rendering path.
//
// Only the float specialization is needed (image amplitudes), so the C++
// templates collapse to a single concrete type. The data source is a callback
// producing base-resolution (e == 0) samples for a half-open index range.

#ifndef GBR_RESAMPLE_H
#define GBR_RESAMPLE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Base-resolution source: write (i1 - i0) floats for indices [i0, i1) to out. */
typedef void (*Gbr_Resample_Source)(void *user, int64_t i0, int64_t i1,
                                    float *out);

/* Affine transform y = a*x + b, matching gaborator::affine_transform. */
typedef struct {
    double a;
    double b;
} Gbr_Resample_Xf;

/** Resample (i1 - i0) samples of the view at the scale given by xf into out.
 * interpolate selects the Lanczos/triangular kernel (true) or point/nearest
 * sampling (false). out must hold (i1 - i0) floats.
 * xf.a must be a positive power of two and xf.b an integer sample offset.
 * @return 1 on success, 0 on invalid or unsupported ranges/transforms or
 *         allocation failure. On failure, out is unchanged. */
int gbr_resample2(Gbr_Resample_Source source, void *user, Gbr_Resample_Xf xf,
                  int64_t i0, int64_t i1, int interpolate, float *out);

#ifdef __cplusplus
}
#endif

#endif

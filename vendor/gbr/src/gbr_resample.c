// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
#include "gbr_resample.h"

#include <math.h>
#include <stdlib.h>

/* p2_transform: y = 2^e * x + origin (gaborator/resample2.h). The affine
 * transform must have a == a power of two and an integer origin. */
typedef struct {
    int e;
    int64_t origin;
} P2_Transform;

static float *alloc_samples(int64_t i0, int64_t i1) {
    uint64_t count = (uint64_t)i1 - (uint64_t)i0;
    if (count > SIZE_MAX / sizeof(float))
        return NULL;
    return malloc((size_t)count * sizeof(float));
}

static int read_samples(Gbr_Resample_Source source, void *user, int64_t origin,
                        int64_t i0, int64_t i1, float *out) {
    if ((origin > 0 && i1 > INT64_MAX - origin) ||
        (origin < 0 && i0 < INT64_MIN - origin))
        return 0;
    source(user, origin + i0, origin + i1, out);
    return 1;
}

/* resample2_p2xf (resample2.h:~100): recursive power-of-two resampler. */
static int resample2_p2xf(Gbr_Resample_Source source, void *user,
                           P2_Transform xf, int64_t i0, int64_t i1,
                           int interpolate, float *out) {
    int64_t i;

    if (xf.e > 0) {
        /* Downsample. margin = kernel support per side (excl. center). */
        int margin = interpolate ? 1 : 0;
        if (i0 < INT64_MIN / 2 + margin || i1 > (INT64_MAX - margin - 1) / 2)
            return 0;
        int64_t si0 = 2 * i0 - margin;
        int64_t si1 = 2 * i1 + margin + 1;
        float *super_data = alloc_samples(si0, si1);
        P2_Transform sub = {xf.e - 1, xf.origin};
        if (!super_data)
            return 0;
        if (!resample2_p2xf(source, user, sub, si0, si1, interpolate, super_data)) {
            free(super_data);
            return 0;
        }
        for (i = i0; i < i1; i++) {
            int64_t si = 2 * i - si0;
            float val;
            if (!interpolate) {
                val = super_data[si];
            } else {
                /* Triangular kernel. */
                float v1 = super_data[si - 1];
                float v0 = super_data[si];
                v1 += super_data[si + 1];
                val = v0 * 0.5f + v1 * 0.25f;
            }
            *out++ = val;
        }
        free(super_data);
    } else if (xf.e < 0) {
        if (!interpolate) {
            /* Nearest neighbor (with midpoint averaging). */
            int sh = -xf.e;
            if (sh >= 64)
                return 0;
            int64_t si0 = i0 >> sh;
            int64_t si1 = ((i1 - 1) >> sh) + 1 + 1;
            float *source_data = alloc_samples(si0, si1);
            if (!source_data)
                return 0;
            if (!read_samples(source, user, xf.origin, si0, si1, source_data)) {
                free(source_data);
                return 0;
            }
            for (i = i0; i < i1; i++) {
                int64_t si = (i >> sh) - si0;
                uint64_t rem = (uint64_t)i & ((UINT64_C(1) << sh) - 1);
                uint64_t half = UINT64_C(1) << (sh - 1);
                float val;
                if (rem < half)
                    val = source_data[si];
                else if (rem == half)
                    val = (source_data[si] + source_data[si + 1]) * 0.5f;
                else
                    val = source_data[si + 1];
                *out++ = val;
            }
            free(source_data);
        } else {
            /* Interpolate (upsample by 2 per level, cubic-ish kernel). */
            int margin = 2;
            int64_t si0 = (i0 >> 1) - margin;
            int64_t si1 = ((i1 - 1) >> 1) + margin + 1;
            float *sub_data = alloc_samples(si0, si1);
            P2_Transform sup = {xf.e + 1, xf.origin};
            if (!sub_data)
                return 0;
            if (!resample2_p2xf(source, user, sup, si0, si1, interpolate, sub_data)) {
                free(sub_data);
                return 0;
            }
            for (i = i0; i < i1; i++) {
                int64_t si = (i >> 1) - si0;
                float val;
                if (i & 1) {
                    float v1 = sub_data[si - 1];
                    float v0 = sub_data[si];
                    v0 += sub_data[si + 1];
                    v1 += sub_data[si + 2];
                    val = v0 * 0.5625f + v1 * -0.0625f;
                } else {
                    val = sub_data[si];
                }
                *out++ = val;
            }
            free(sub_data);
        }
    } else {
        /* e == 0: read base-resolution samples directly. */
        return read_samples(source, user, xf.origin, i0, i1, out);
    }
    return 1;
}

int gbr_resample2(Gbr_Resample_Source source, void *user, Gbr_Resample_Xf xf,
                  int64_t i0, int64_t i1, int interpolate, float *out) {
    int exp;
    if (i0 == i1)
        return 1;
    if (!source || !out || i1 < i0 ||
        (uint64_t)i1 - (uint64_t)i0 > SIZE_MAX / sizeof(float) ||
        frexp(xf.a, &exp) != 0.5 || !(xf.b >= -0x1p63 && xf.b < 0x1p63) ||
        trunc(xf.b) != xf.b)
        return 0;
    P2_Transform p = {exp - 1, (int64_t)xf.b};
    return resample2_p2xf(source, user, p, i0, i1, interpolate, out);
}

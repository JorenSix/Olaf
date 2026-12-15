// SPDX-License-Identifier: AGPL-3.0-or-later
// Experimental fixed-width maximum for nonnegative finite powers.
// Independent outputs let Clang vectorize along the frequency axis.
#include "olaf_max_filter.h"
#include <string.h>

static void merge(float *restrict dst, const float *src, size_t count, size_t distance) {
    for (size_t j=0; j<count; ++j)
        dst[j]=src[j]>src[j+distance] ? src[j] : src[j+distance];
}

void bench_wide_max(const float *power, size_t count, float *row) {
    // All low-frequency bounds end at or before bin 143 (exclusive).
    olaf_max_filter(power,count<143 ? count : 143,row);
    if (count<=143) return;
    float a[512+51], b[512+51];
    const size_t n=count-31;
    memcpy(a,power+31,n*sizeof(float));
    memset(a+n,0,51*sizeof(float));
    // Double the span to 64, then combine overlapping 64-bin windows
    // 39 bins apart for the exact 103-bin neighborhood.
    merge(b,a,n+50,1);
    merge(a,b,n+48,2);
    merge(b,a,n+44,4);
    merge(a,b,n+36,8);
    merge(b,a,n+20,16);
    merge(a,b,n-12,32);
    merge(row+82,a,n-51,39);
}

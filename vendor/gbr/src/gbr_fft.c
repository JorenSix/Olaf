// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
#include "gbr_fft.h"
#include "gbr_config.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pffft.h"

/* pffft_aligned_malloc adds 64 bytes to the requested count. */
#define GBR_PFFFT_PADDING 64

void *gbr_fft_aligned_malloc(size_t nb_bytes) {
    if (nb_bytes > SIZE_MAX - GBR_PFFFT_PADDING)
        return NULL;
    return pffft_aligned_malloc(nb_bytes);
}

void gbr_fft_aligned_free(void *p) { pffft_aligned_free(p); }

static int valid_fft_size(unsigned int n, unsigned int multiple) {
    /* PFFFT asserts above 2^26 before checking the prime factors. */
    if (!n || n % multiple || n > (1u << 26))
        return 0;
#if SIZE_MAX <= UINT_MAX
    if (n > (SIZE_MAX - GBR_PFFFT_PADDING) / (2 * sizeof(float)))
        return 0;
#endif
    const unsigned int primes[] = {2, 3, 5};
    for (size_t i = 0; i < sizeof(primes) / sizeof(primes[0]); i++) {
        while (n % primes[i] == 0)
            n /= primes[i];
    }
    return n == 1;
}

/* ---- Complex <-> complex FFT ------------------------------------------ */

struct Gbr_FFT {
    unsigned int n;
    PFFFT_Setup *setup;
    float *work; /* 2*n floats, aligned, reused across calls */
};

Gbr_FFT *gbr_fft_new(unsigned int n) {
    if (!valid_fft_size(n, 16))
        return NULL;
    Gbr_FFT *f = calloc(1, sizeof(*f));
    if (!f)
        return NULL;
    f->n = n;
    f->work = gbr_fft_aligned_malloc((size_t)2 * n * sizeof(float));
    if (!f->work) {
        free(f);
        return NULL;
    }
    f->setup = pffft_new_setup((int)n, PFFFT_COMPLEX);
    if (!f->setup) {
        gbr_fft_destroy(f);
        return NULL;
    }
    return f;
}

void gbr_fft_forward(Gbr_FFT *f, const float *in, float *out) {
    pffft_transform_ordered(f->setup, in, out, f->work, PFFFT_FORWARD);
}

void gbr_fft_inverse(Gbr_FFT *f, const float *in, float *out) {
    pffft_transform_ordered(f->setup, in, out, f->work, PFFFT_BACKWARD);
}

void gbr_fft_destroy(Gbr_FFT *f) {
    if (!f) return;
    if (f->setup) pffft_destroy_setup(f->setup);
    gbr_fft_aligned_free(f->work);
    free(f);
}

/* ---- Real <-> complex FFT --------------------------------------------- */

struct Gbr_RFFT {
    unsigned int n;
    PFFFT_Setup *setup;
    float *work; /* 2*n floats, aligned, reused across calls */
};

Gbr_RFFT *gbr_rfft_new(unsigned int n) {
    if (!valid_fft_size(n, 32))
        return NULL;
    Gbr_RFFT *f = calloc(1, sizeof(*f));
    if (!f)
        return NULL;
    f->n = n;
    f->work = gbr_fft_aligned_malloc((size_t)2 * n * sizeof(float));
    if (!f->work) {
        free(f);
        return NULL;
    }
    f->setup = pffft_new_setup((int)n, PFFFT_REAL);
    if (!f->setup) {
        gbr_rfft_destroy(f);
        return NULL;
    }
    return f;
}

void gbr_rfft_forward(Gbr_RFFT *f, const float *in, float *out) {
    unsigned int n = f->n;
    pffft_transform_ordered(f->setup, in, out, f->work, PFFFT_FORWARD);
    /* PFFFT packs DC real in out[0].re and Nyquist real in out[0].im.
       Match gaborator/fft_pffft.h: move them to out[0] and out[n/2]. */
    float dc_re = out[0];
    float nyq_re = out[1];
    /* GABORATOR_REAL_FFT_NEGATIVE_FQS is undefined: do not mirror conjugates. */
    out[0] = dc_re;
    out[1] = 0.0f;
    out[2 * (n >> 1)] = nyq_re;
    out[2 * (n >> 1) + 1] = 0.0f;
}

void gbr_rfft_inverse(Gbr_RFFT *f, const float *in, float *out) {
    unsigned int n = f->n;
    /* PFFFT needs n floats of real-transform scratch. Repack DC/Nyquist
       into the other half so the caller's spectrum can be read-only. */
    float *packed = f->work + n;
    memcpy(packed, in, (size_t)n * sizeof(float));
    packed[1] = in[n];
    pffft_transform_ordered(f->setup, packed, out, f->work, PFFFT_BACKWARD);
}

void gbr_rfft_destroy(Gbr_RFFT *f) {
    if (!f) return;
    if (f->setup) pffft_destroy_setup(f->setup);
    gbr_fft_aligned_free(f->work);
    free(f);
}

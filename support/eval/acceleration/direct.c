// SPDX-License-Identifier: AGPL-3.0-or-later
#include "olaf_fft_backend.h"
#include "pffft.h"
#include <stdlib.h>

struct Backend {
    PFFFT_Setup *fft;
    const float *window, *pcm;
    float *in, *out;
};

Backend *backend_new(int capacity, const float *window, const float *pcm, size_t samples) {
    (void)capacity; (void)samples;
    Backend *b = calloc(1, sizeof(*b));
    if (!b) abort();
    b->fft = pffft_new_setup(1024, PFFFT_REAL);
    b->window = window;
    b->pcm = pcm;
    b->in = pffft_aligned_malloc(2048*sizeof(float));
    if (!b->fft || !b->in) abort();
    b->out = b->in + 1024;
    return b;
}

void backend_power(Backend *b, int first, int count, float *out) {
    for (int i=0; i<count; i++) {
        const float *frame = b->pcm + (first+i)*128;
        for (int j=0; j<1024; j++) b->in[j] = frame[j]*b->window[j];
        pffft_transform_ordered(b->fft,b->in,b->out,NULL,PFFFT_FORWARD);
        for (int j=0; j<512; j++) {
            float re=b->out[2*j], im=b->out[2*j+1];
            out[512*i+j] = re*re + im*im;
        }
    }
}

void backend_destroy(Backend *b) {
    pffft_destroy_setup(b->fft);
    pffft_aligned_free(b->in);
    free(b);
}

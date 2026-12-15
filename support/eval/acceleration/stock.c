// SPDX-License-Identifier: AGPL-3.0-or-later
#include "olaf_fft_backend.h"
#include "olaf_spectral_frontend.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

struct Backend {
    Olaf_Spectral_Frontend *s;
    const float *cursor;
    size_t left;
};

Backend *backend_new(int capacity, const float *window, const float *pcm, size_t samples) {
    (void)capacity; (void)window;
    Olaf_Spectral_Config config = {.sample_rate=16000, .hop=128};
    Backend *b = calloc(1, sizeof(*b));
    assert(b);
    b->s = olaf_spectral_frontend_new(&config);
    assert(b->s);
    b->cursor = pcm + 768;
    b->left = samples;
    return b;
}

void backend_power(Backend *b, int first, int count, float *out) {
    for (int i=0; i<count; i++) {
        Olaf_Spectral_Frame f;
        while (!olaf_spectral_frontend_next(b->s, &f)) {
            size_t n = b->left < 128 ? b->left : 128;
            if (!olaf_spectral_frontend_feed(b->s, b->cursor, n)) abort();
            if (n < 128 && !olaf_spectral_frontend_flush(b->s)) abort();
            b->cursor += n;
            b->left -= n;
        }
        assert(f.frame_index == first+i);
        memcpy(out+512*i, f.power, 512*sizeof(float));
    }
}

void backend_destroy(Backend *b) {
    olaf_spectral_frontend_destroy(b->s);
    free(b);
}

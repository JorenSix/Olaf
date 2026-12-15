// SPDX-License-Identifier: AGPL-3.0-or-later
#include "olaf_fft_backend.h"
#include <Accelerate/Accelerate.h>
#include <stdlib.h>

struct Backend {
    FFTSetup fft;
    const float *window, *pcm;
    DSPSplitComplex z;
    float frame[1024];
};

Backend *backend_new(int capacity, const float *window, const float *pcm, size_t samples) {
    (void)samples;
    Backend *b = calloc(1,sizeof(*b));
    if (!b) abort();
    b->fft = vDSP_create_fftsetup(10, kFFTRadix2);
    b->window = window;
    b->pcm = pcm;
    b->z.realp = calloc(capacity*1024,sizeof(float));
    if (!b->fft || !b->z.realp) abort();
    b->z.imagp = b->z.realp + capacity*512;
    return b;
}

void backend_power(Backend *b, int first, int count, float *out) {
    for (int i=0; i<count; i++) {
        vDSP_vmul(b->pcm+(first+i)*128,1,b->window,1,b->frame,1,1024);
        DSPSplitComplex z = {b->z.realp+i*512,b->z.imagp+i*512};
        vDSP_ctoz((const DSPComplex *)b->frame,2,&z,1,512);
    }
    vDSP_fftm_zrip(b->fft,&b->z,1,512,10,count,FFT_FORWARD);
    vDSP_zvmags(&b->z,1,out,1,count*512);
    // vDSP's real transform doubles the complex coefficients.
    const float scale = 0.25f;
    vDSP_vsmul(out,1,&scale,out,1,count*512);
}

void backend_destroy(Backend *b) {
    vDSP_destroy_fftsetup(b->fft);
    free(b->z.realp);
    free(b);
}

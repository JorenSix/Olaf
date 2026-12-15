// SPDX-License-Identifier: AGPL-3.0-or-later
#include "olaf_fft_backend.h"
#include <mlx/fft.h>
#include <mlx/ops.h>
#include <cstring>
namespace mx = mlx::core;

struct Backend {
    mx::array window;
    const float *pcm;
};

Backend *backend_new(int, const float *window, const float *pcm, size_t) {
    return new Backend{mx::array(window,{1024}),pcm};
}

void backend_power(Backend *b, int first, int count, float *out) {
    // Transfer only the span of PCM, then form overlapping views on device.
    mx::array pcm(b->pcm+first*128,{(count-1)*128+1024});
    auto frames = mx::as_strided(pcm,{count,1024},{128,1},0);
    auto z = mx::fft::rfft(mx::multiply(frames,b->window));
    auto power = mx::add(mx::square(mx::real(z)),mx::square(mx::imag(z)));
    power.eval(); // Include synchronization in wall time.
    auto data = power.data<float>();
    for (int i=0; i<count; i++) {
        std::memcpy(out+i*512,data+i*513,512*sizeof(float));
        out[i*512] += data[i*513+512];
    }
}

void backend_destroy(Backend *b) { delete b; }

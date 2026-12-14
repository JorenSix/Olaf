// SPDX-License-Identifier: AGPL-3.0-or-later
#include "olaf_log_peaks.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "olaf_window.h"
#include "pffft.h"

static const Olaf_Spectral_Config fft = {.sample_rate=16000, .hop=128};
static const Olaf_Spectral_Config gabor = {
    .sample_rate=16000, .hop=128, .gabor=true, .bands_per_octave=24,
    .minimum_frequency=100, .maximum_frequency=4000, .reference_frequency=440
};

static float pcm[36005];

/* Independent v3.4 oracle. Index directly into the source at the end of
 * the second read and repeat the original interleaved power operation. */
static void fft_parity(Olaf_Spectral_Config config) {
    const size_t count = sizeof(pcm) / sizeof(*pcm);
    Olaf_Spectral_Frontend *s = olaf_spectral_frontend_new(&config);
    PFFFT_Setup *plan = pffft_new_setup(1024, PFFFT_REAL);
    float *in = pffft_aligned_malloc(1024*sizeof(float));
    float *out = pffft_aligned_malloc(1024*sizeof(float));
    assert(s && plan && in && out);
    assert(olaf_spectral_frontend_feed(s, pcm, count));
    assert(olaf_spectral_frontend_flush(s));
    Olaf_Spectral_Frame f;
    for (int k = 0; k < (int)count/config.hop; ++k) {
        assert(olaf_spectral_frontend_next(s,&f));
        for (int j = 0; j < 1024; ++j) {
            int pos = (k+2)*config.hop - 1024 + j;
            float sample = pos >= 0 && (size_t)pos < count ? pcm[pos] : 0;
            in[j] = sample * hamming_window_1024[j];
        }
        pffft_transform_ordered(plan, in, out, NULL, PFFFT_FORWARD);
        for (int j = 0; j < 1024; j += 2) {
            float power = out[j]*out[j] + out[j+1]*out[j+1];
            if (config.sqrt_magnitude) power = (float)sqrt(power);
            assert(f.power[j/2] == power);
        }
    }
    assert(!olaf_spectral_frontend_next(s,&f));
    pffft_aligned_free(in);
    pffft_aligned_free(out);
    pffft_destroy_setup(plan);
    olaf_spectral_frontend_destroy(s);
}

static void compare_chunks(Olaf_Spectral_Config config, size_t count) {
    Olaf_Spectral_Frontend *a = olaf_spectral_frontend_new(&config);
    Olaf_Spectral_Frontend *b = olaf_spectral_frontend_new(&config);
    assert(a && b);
    size_t bins = olaf_spectral_frontend_bin_count(a);
    assert(bins == (config.gabor ? 128 : 512));
    for (size_t i = 1; i < bins; ++i)
        assert(olaf_spectral_frontend_bin_frequency(a,i) >
               olaf_spectral_frontend_bin_frequency(a,i-1));
    assert(olaf_spectral_frontend_feed(a, pcm, count));
    assert(olaf_spectral_frontend_flush(a));
    int64_t index = 0;
    for (size_t pos = 0;;) {
        size_t n = count - pos;
        if (n > 173) n = 173;
        if (n) assert(olaf_spectral_frontend_feed(b, pcm+pos, n));
        else assert(olaf_spectral_frontend_flush(b));
        pos += n;
        Olaf_Spectral_Frame x,y;
        while (olaf_spectral_frontend_next(b, &y)) {
            assert(olaf_spectral_frontend_next(a, &x));
            assert(x.frame_index == index && y.frame_index == index);
            assert(x.sample_time == 128*index && y.sample_time == x.sample_time);
            assert(x.bin_count == bins && y.bin_count == bins);
            assert(memcmp(x.power, y.power, bins*sizeof(float)) == 0);
            if (index == 100) {
                size_t strongest = 0;
                for (size_t i = 1; i < bins; ++i)
                    if (x.power[strongest] < x.power[i]) strongest = i;
                assert(fabs(olaf_spectral_frontend_bin_frequency(a,strongest) - 440) < 3);
            }
            ++index;
        }
        if (!n) break;
    }
    assert((size_t)index == (count + (config.gabor ? 127 : 0)) / 128);
    Olaf_Spectral_Frame f;
    assert(!olaf_spectral_frontend_next(a,&f));
    assert(!olaf_spectral_frontend_failed(a) && !olaf_spectral_frontend_failed(b));
    assert(olaf_spectral_frontend_flush(a));
    assert(!olaf_spectral_frontend_feed(a,pcm,1) && olaf_spectral_frontend_failed(a));
    olaf_spectral_frontend_destroy(a);
    olaf_spectral_frontend_destroy(b);
}

static void startup(const Olaf_Spectral_Config *config) {
    Olaf_Spectral_Frontend *s = olaf_spectral_frontend_new(config);
    assert(s);
    size_t bins = olaf_spectral_frontend_bin_count(s);
    int64_t margin = olaf_spectral_frontend_latency_samples(s);
    int64_t block = olaf_spectral_frontend_block_samples(s);
    printf("%zu bins, %.2f-%.2f Hz, block %lld, latency %lld samples\n", bins,
           olaf_spectral_frontend_bin_frequency(s,0),
           olaf_spectral_frontend_bin_frequency(s,bins-1),
           (long long)block, (long long)margin);
    size_t n = (size_t)(block + margin);
    assert(n > 0 && n <= sizeof(pcm)/sizeof(*pcm));
    assert(olaf_spectral_frontend_feed(s, pcm, n-1));
    Olaf_Spectral_Frame f;
    assert(!olaf_spectral_frontend_next(s,&f));
    assert(olaf_spectral_frontend_feed(s, pcm+n-1, 1));
    size_t burst = 0;
    while (olaf_spectral_frontend_next(s,&f)) {
        for (size_t i = 0; i < bins; ++i) assert(f.power[i] == 0);
        ++burst;
    }
    assert(burst == (size_t)block / 128);
    olaf_spectral_frontend_destroy(s);
}

static bool check_peak(void *ctx, int64_t index, int bin, float power) {
    int *n = ctx;
    assert(power == 10);
    if (*n == 0) assert(index == 100 && bin == 0);
    else if (*n == 1) assert(index == 120 && bin == 2);
    else assert(*n == 2 && index == 160 && bin == 6);
    ++*n;
    return true;
}

static void check_peaks(int length) {
    int n = 0;
    Olaf_Log_Peaks *s = olaf_log_peaks_new(7,3,length,0);
    assert(s);
    for (int i = 100; i <= 160; ++i) {
        float p[7] = {1,1,1,1,1,1,1};
        if (i == 100) p[0] = 10;
        if (i >= 120 && i < 150) p[2] = p[3] = 10;
        if (i == 160) p[6] = 10;
        Olaf_Spectral_Frame f = {p,7,i,i*128};
        assert(olaf_log_peaks_feed(s,&f,check_peak,&n));
    }
    assert(olaf_log_peaks_flush(s,check_peak,&n));
    assert(olaf_log_peaks_flush(s,check_peak,&n));
    assert(n == 3);
    olaf_log_peaks_destroy(s);
}

int main(void) {
    assert(!olaf_log_peaks_new(5,2,24,0));
    assert(!olaf_spectral_frontend_new(&(Olaf_Spectral_Config){0}));
    check_peaks(3);
    check_peaks(24);
    startup(&fft);
#ifdef OLAF_GABOR
    startup(&gabor);
#else
    assert(!olaf_spectral_frontend_new(&gabor));
#endif
    for (size_t i = 0; i < sizeof(pcm)/sizeof(*pcm); ++i)
        pcm[i] = (float)sin(i * (6.283185307179586 * 440.0 / 16000.0));
    fft_parity(fft);
    fft_parity((Olaf_Spectral_Config){.sample_rate=16000, .hop=253, .sqrt_magnitude=true});
    size_t sizes[] = {0, 1, 127, 128, 129, 256, 36005};
    for (size_t i = 0; i < sizeof(sizes)/sizeof(*sizes); ++i) {
        compare_chunks(fft, sizes[i]);
#ifdef OLAF_GABOR
        compare_chunks(gabor, sizes[i]);
#endif
    }
    return 0;
}

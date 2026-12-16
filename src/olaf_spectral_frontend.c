// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_spectral_frontend.c
 *
 * @brief Streams mono PCM into timestamped FFT or Gabor frames.
 */

#include "olaf_spectral_frontend.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "olaf_window.h"
#include "pffft.h"
#ifdef OLAF_GABOR
#include "gbr_grid.h"
#endif

enum { FFT_SIZE = 1024 };

/** Per-stream FFT or Gabor analysis state and buffers. */
/** @cond INTERNAL */
struct Olaf_Spectral_Frontend {
    Olaf_Frequency_Axis axis;
    double *frequencies;
    float *power;
    int hop;
    bool amplitude, failed, flushed;
#ifdef OLAF_GABOR
    Gbr_Grid *grid;
    int first_band;
#endif
    PFFFT_Setup *fft;
    float *window, *input, *output, *pending;
    size_t capacity, offset, count;
    int64_t fed, index;
    bool primed, finished;
};
/** @endcond */

void olaf_spectral_frontend_destroy(Olaf_Spectral_Frontend *s) {
    if (!s) return;
#ifdef OLAF_GABOR
    gbr_grid_destroy(s->grid);
#endif
    if (s->fft) pffft_destroy_setup(s->fft);
    if (s->input) pffft_aligned_free(s->input);
    if (s->output) pffft_aligned_free(s->output);
    free(s->window);
    free(s->pending);
    free(s->power);
    free(s->frequencies);
    free(s);
}

Olaf_Spectral_Frontend *olaf_spectral_frontend_new(const Olaf_Spectral_Config *c) {
    if (!c || c->sample_rate <= 0 || c->hop <= 0) return NULL;
    Olaf_Spectral_Frontend *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->hop = c->hop;
    s->amplitude = c->sqrt_magnitude;
    if (c->gabor) {
#ifdef OLAF_GABOR
        if (!(c->minimum_frequency > 0 && c->minimum_frequency < c->maximum_frequency &&
              c->maximum_frequency < c->sample_rate * 0.5)) goto fail;
        Gbr_Grid_Config grid = {
            .sample_rate = c->sample_rate, .hop_samples = c->hop,
            .bands_per_octave = c->bands_per_octave,
            .f_min = c->minimum_frequency, .f_ref = c->reference_frequency
        };
        s->grid = gbr_grid_new(&grid);
        if (!s->grid) goto fail;
        s->axis.type = OLAF_AXIS_LOGARITHMIC;
        s->axis.bands_per_octave = c->bands_per_octave;
        for (int i = 0; i < gbr_grid_n_bands(s->grid); ++i) {
            double hz = gbr_grid_band_frequency(s->grid, i);
            if (hz < c->minimum_frequency || hz > c->maximum_frequency) continue;
            s->first_band = i; /* Last native band has the lowest frequency. */
            ++s->axis.bin_count;
        }
        if (!s->axis.bin_count) goto fail;
#else
        goto fail;
#endif
    } else {
        if (s->hop > FFT_SIZE) goto fail;
        s->axis.type = OLAF_AXIS_LINEAR;
        s->axis.bin_count = FFT_SIZE / 2;
        s->fft = pffft_new_setup(FFT_SIZE, PFFFT_REAL);
        /* Feed/drain one hop at a time without allocation in the processing loop. */
        s->capacity = (size_t)s->hop;
        s->pending = calloc(s->capacity, sizeof(float));
        s->window = calloc(FFT_SIZE, sizeof(float));
        s->input = pffft_aligned_malloc(FFT_SIZE * sizeof(float));
        s->output = pffft_aligned_malloc(FFT_SIZE * sizeof(float));
        if (!s->fft || !s->pending || !s->window || !s->input || !s->output) goto fail;
    }
    s->power = calloc(s->axis.bin_count, sizeof(float));
    s->frequencies = calloc(s->axis.bin_count, sizeof(double));
    if (!s->power || !s->frequencies) goto fail;
    s->axis.frequency_hz = s->frequencies;
    for (size_t i = 0; i < s->axis.bin_count; ++i) {
#ifdef OLAF_GABOR
        if (s->grid) {
            s->frequencies[i] = gbr_grid_band_frequency(s->grid, s->first_band - (int)i);
            continue;
        }
#endif
        s->frequencies[i] = i * (double)c->sample_rate / FFT_SIZE;
    }
    return s;
fail:
    olaf_spectral_frontend_destroy(s);
    return NULL;
}

bool olaf_spectral_frontend_feed(Olaf_Spectral_Frontend *s, const float *samples, size_t n) {
    if (!s || s->failed) return false;
    if (!n) return true;
    if (!samples || s->flushed || n > (uint64_t)(INT64_MAX - s->fed)) goto fail;
    s->fed += (int64_t)n;
#ifdef OLAF_GABOR
    if (s->grid) {
        if (!gbr_grid_feed(s->grid, samples, (int64_t)n)) goto fail;
        return true;
    }
#endif
    if (n > SIZE_MAX / sizeof(float) - s->count) goto fail;
    if (s->offset && s->count)
        memmove(s->pending, s->pending + s->offset, s->count * sizeof(float));
    s->offset = 0;
    if (s->capacity < s->count + n) {
        float *buf = realloc(s->pending, (s->count + n) * sizeof(float));
        if (!buf) goto fail;
        s->pending = buf;
        s->capacity = s->count + n;
    }
    memcpy(s->pending + s->count, samples, n * sizeof(float));
    s->count += n;
    return true;
fail:
    s->failed = true;
    return false;
}

static void fft_shift(Olaf_Spectral_Frontend *s) {
    size_t hop = (size_t)s->hop, overlap = FFT_SIZE - hop;
    size_t take = s->count < hop ? s->count : hop;
    memmove(s->window, s->window + hop, overlap * sizeof(float));
    if (take) memcpy(s->window + overlap, s->pending + s->offset, take * sizeof(float));
    memset(s->window + overlap + take, 0, (hop - take) * sizeof(float));
    s->offset += take;
    s->count -= take;
}

bool olaf_spectral_frontend_next(Olaf_Spectral_Frontend *s, Olaf_Spectral_Frame *out) {
    if (!s || s->failed || s->finished) return false;
    if (!out) {
        s->failed = true;
        return false;
    }
#ifdef OLAF_GABOR
    if (s->grid) {
        const Gbr_Grid_Frame *f = gbr_grid_next(s->grid);
        if (!f) {
            s->failed = gbr_grid_failed(s->grid);
            return false;
        }
        for (size_t i = 0; i < s->axis.bin_count; ++i) {
            float mag = f->mags[s->first_band - (int)i];
            s->power[i] = s->amplitude ? mag : mag * mag;
        }
        *out = (Olaf_Spectral_Frame){s->power, s->axis.bin_count, f->frame_index, f->sample_time};
        return true;
    }
#endif
    /* v3.4 primes with one complete hop. Even an exact multiple of the
     * hop ends with a final zero-filled read, yielding floor(samples/hop). */
    if (!s->primed) {
        if (s->count < (size_t)s->hop) return false;
        fft_shift(s);
        s->primed = true;
    }
    if (s->count < (size_t)s->hop) {
        if (!s->flushed) return false;
        s->finished = true;
    }
    fft_shift(s);
    const float *window = olaf_fft_window(FFT_SIZE);
    for (int i = 0; i < FFT_SIZE; ++i) s->input[i] = s->window[i] * window[i];
    pffft_transform_ordered(s->fft, s->input, s->output, NULL, PFFFT_FORWARD);
    for (int i = 0; i < FFT_SIZE / 2; ++i) {
        float re = s->output[2*i], im = s->output[2*i+1];
        float power = re * re + im * im;
        s->power[i] = s->amplitude ? (float)sqrt(power) : power;
    }
    *out = (Olaf_Spectral_Frame){s->power, s->axis.bin_count, s->index, s->index * s->hop};
    ++s->index;
    return true;
}

bool olaf_spectral_frontend_flush(Olaf_Spectral_Frontend *s) {
    if (!s || s->failed) return false;
    if (s->flushed) return true;
    s->flushed = true;
#ifdef OLAF_GABOR
    if (s->grid) gbr_grid_flush(s->grid);
#endif
    return true;
}

bool olaf_spectral_frontend_failed(const Olaf_Spectral_Frontend *s) {
    return !s || s->failed;
}

const Olaf_Frequency_Axis *olaf_spectral_frontend_axis(const Olaf_Spectral_Frontend *s) {
    return s ? &s->axis : NULL;
}

size_t olaf_spectral_frontend_bin_count(const Olaf_Spectral_Frontend *s) {
    return s ? s->axis.bin_count : 0;
}

double olaf_spectral_frontend_bin_frequency(const Olaf_Spectral_Frontend *s, size_t i) {
    return s && i < s->axis.bin_count ? s->frequencies[i] : 0;
}

int64_t olaf_spectral_frontend_latency_samples(const Olaf_Spectral_Frontend *s) {
#ifdef OLAF_GABOR
    if (s && s->grid) return gbr_grid_latency_samples(s->grid);
#endif
    return s ? s->hop : 0;
}

int64_t olaf_spectral_frontend_block_samples(const Olaf_Spectral_Frontend *s) {
#ifdef OLAF_GABOR
    if (s && s->grid) return gbr_grid_block_samples(s->grid);
#endif
    return s ? s->hop : 0;
}

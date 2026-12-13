// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Implementation of the Olaf-FFT-shaped adapter (see gbr_olaf_fft.h).
//
// Once the first block is ready, each hop advances both the available
// input and the requested frame center by exactly hop samples. The next
// block ends at most GRID_CORE samples past that center, so one pull per
// call suffices. Leave the remaining frames in the grid until needed.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "gbr_olaf_fft.h"

#include "gbr_grid.h"

struct Gbr_Olaf_FFT {
    Gbr_Grid *grid;
    int       hop;
    int       n_bins;
    int       delay_hops;
};

static int next_column(Gbr_Olaf_FFT *f, float *mags_out) {
    const Gbr_Grid_Frame *fr = gbr_grid_next(f->grid);
    if (!fr)
        return 0;
    memcpy(mags_out, fr->mags, (size_t)f->n_bins * sizeof(float));
    return 1;
}

int gbr_olaf_fft_failed(const Gbr_Olaf_FFT *f) {
    return !f || gbr_grid_failed(f->grid);
}

Gbr_Olaf_FFT *gbr_olaf_fft_new(double sample_rate, int hop_samples,
                               double bands_per_octave, double f_min,
                               double f_ref) {
    if (hop_samples <= 0)
        return NULL;

    Gbr_Olaf_FFT *f = calloc(1, sizeof(*f));
    if (!f)
        return NULL;

    Gbr_Grid_Config cfg;
    cfg.sample_rate = sample_rate;
    cfg.bands_per_octave = bands_per_octave;
    cfg.f_min = f_min;
    cfg.f_ref = f_ref;
    cfg.hop_samples = hop_samples;
    f->grid = gbr_grid_new(&cfg);
    if (!f->grid) {
        free(f);
        return NULL;
    }

    f->hop = hop_samples;
    f->n_bins = gbr_grid_n_bands(f->grid);

    /* Frame 0 (center 0) lives in block [0, block) and is final once
     * fed_end >= block + margin. Feeding the (k+1)-th hop makes fed_end =
     * (k+1)*hop, so the first column emerges at the smallest hop index k with
     * (k+1)*hop >= block + margin, i.e. k = ceil((block + margin)/hop) - 1. */
    int64_t first_ready = gbr_grid_block_samples(f->grid) +
                          gbr_grid_latency_samples(f->grid);
    f->delay_hops = (int)((first_ready + f->hop - 1) / f->hop) - 1;

    return f;
}

void gbr_olaf_fft_destroy(Gbr_Olaf_FFT *f) {
    if (!f)
        return;
    if (f->grid)
        gbr_grid_destroy(f->grid);
    free(f);
}

int gbr_olaf_fft_n_bins(const Gbr_Olaf_FFT *f) {
    return f ? f->n_bins : 0;
}

double gbr_olaf_fft_bin_frequency(const Gbr_Olaf_FFT *f, int b) {
    return f ? gbr_grid_band_frequency(f->grid, b) : 0.0;
}

int gbr_olaf_fft_delay_hops(const Gbr_Olaf_FFT *f) {
    return f ? f->delay_hops : 0;
}

int gbr_olaf_fft_forward(Gbr_Olaf_FFT *f, const float *hop_in, float *mags_out) {
    if (!f || !hop_in || !mags_out)
        return 0;
    if (!gbr_grid_feed(f->grid, hop_in, f->hop))
        return 0;
    return next_column(f, mags_out);
}

int gbr_olaf_fft_flush(Gbr_Olaf_FFT *f, float *mags_out) {
    if (!f || !mags_out)
        return 0;
    gbr_grid_flush(f->grid);
    return next_column(f, mags_out);
}

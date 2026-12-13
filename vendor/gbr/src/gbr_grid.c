// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Implementation of the streaming grid API (see gbr_grid.h).
//
// This refactors the front half of the spec_peak fingerprinting demo into a
// reusable library object: chunked-with-overlap analysis + common-grid
// magnitude sampling, exposed as a pull API.
//
// Streaming model
// ---------------
// gbr_grid_feed appends samples into a sliding input buffer keyed by absolute
// sample time. gbr_grid_next lazily analyzes the input in fixed CORE-sized
// blocks (with overlap margins) and samples each band onto the common grid.
//
// A frame m has center sample c = m * hop. It is FINAL once the analyzer's
// worst-case look-ahead is present (fed_end >= c + M) or the stream is flushed
// (support clipped at the signal end). Frames are produced strictly in order.
//
// Correctness anchors (same as spec_peak, which this is the canonical home of):
//   * Overlapping analysis ranges accumulate into Gbr_Coefs, so every analyzed
//     block uses a FRESH store, destroyed before the next — never one shared
//     accumulating store (that double-counts the margins).
//   * Margin M = max over octaves of (fat_size(oct) << oct) input samples is the
//     look-ahead/back that makes a windowed block reproduce whole-file analysis
//     inside its core.
//   * Band b's coefficient index for sample t is ci = t >> step_log2(b).
//
// Memory is bounded: input older than the current block's left margin is
// dropped from the front of the buffer.

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "gbr_grid.h"

#include "gbr_analyze.h"
#include "gbr_analyzer.h"
#include "gbr_scale.h"

/* Internal core block length (input samples). Analysis is amortized across all
 * frames whose center falls in one block; larger trades memory for fewer
 * analyzer calls. Grid output is independent of this value. */
#ifndef GRID_CORE
#define GRID_CORE (1 << 14)
#endif

struct Gbr_Grid {
    Gbr_Analyzer    *analyzer;
    Gbr_Log_Fq_Scale scale;
    double           sample_rate;
    int              hop;            /* hop_samples */
    int              n_bands;
    int64_t          margin;         /* M, input samples */
    int              align;          /* 1 << max_step_log2, for window origin */

    /* Sliding input buffer: holds absolute samples [buf_base, fed_end). */
    float   *buf;
    int64_t  buf_cap;                /* allocated capacity (samples) */
    int64_t  buf_base;               /* absolute time of buf[0] */
    int64_t  buf_len;                /* valid samples in buf */
    int64_t  fed_end;                /* absolute count of samples fed */
    int      flushed;
    int      failed;

    /* Next frame to emit. */
    int64_t  next_frame;

    /* Cached analysis for the current core block [blk0, blk1). */
    Gbr_Coefs *coefs;
    int64_t    blk0, blk1;           /* core block, input samples */
    int        have_block;

    float  *mags;                    /* n_bands magnitude scratch */

    Gbr_Grid_Frame frame;            /* returned by gbr_grid_next */
};

Gbr_Grid *gbr_grid_new(const Gbr_Grid_Config *cfg) {
    Gbr_Log_Fq_Scale scale;
    if (!cfg || cfg->hop_samples <= 0 || !isfinite(cfg->sample_rate) ||
        cfg->sample_rate <= 0.0 || !isfinite(cfg->f_min) ||
        cfg->f_min <= 0.0 || cfg->f_min >= 0.5 * cfg->sample_rate ||
        !isfinite(cfg->f_ref) || cfg->f_ref <= 0.0 ||
        !gbr_log_fq_scale_init(&scale, cfg->bands_per_octave,
                               cfg->f_min / cfg->sample_rate,
                               cfg->f_ref / cfg->sample_rate))
        return NULL;

    Gbr_Grid *g = calloc(1, sizeof(*g));
    if (!g)
        return NULL;

    g->sample_rate = cfg->sample_rate;
    g->hop = cfg->hop_samples;
    g->scale = scale;

    Gbr_Parameters params;
    gbr_parameters_init(&params);
    g->analyzer = gbr_analyzer_new(&params, &g->scale);
    if (!g->analyzer) {
        free(g);
        return NULL;
    }
    g->n_bands = g->analyzer->n_bandpass_bands_total;

    /* Margin: worst-case look-ahead/back in input samples. fat_size(oct) is in
     * the octave's downsampled units, so shift back to input samples by << oct. */
    int oct;
    for (oct = 0; oct < g->analyzer->n_octaves; oct++) {
        int64_t m = (int64_t)gbr_analyzer_fat_size(g->analyzer, oct) << oct;
        if (m > g->margin)
            g->margin = m;
    }
    g->align = 1 << g->analyzer->max_step_log2;

    /* A degenerate config could yield zero bandpass bands; malloc(0) may return
     * NULL legitimately, so only treat a NULL as failure when n_bands > 0. */
    g->mags = malloc((size_t)(g->n_bands > 0 ? g->n_bands : 1) * sizeof(float));
    if (!g->mags) {
        gbr_analyzer_destroy(g->analyzer);
        free(g);
        return NULL;
    }
    return g;
}

void gbr_grid_destroy(Gbr_Grid *g) {
    if (!g)
        return;
    if (g->coefs)
        gbr_coefs_destroy(g->coefs);
    if (g->analyzer)
        gbr_analyzer_destroy(g->analyzer);
    free(g->buf);
    free(g->mags);
    free(g);
}

int gbr_grid_n_bands(const Gbr_Grid *g) {
    return g ? g->n_bands : 0;
}

double gbr_grid_band_frequency(const Gbr_Grid *g, int b) {
    if (!g || b < 0 || b >= g->n_bands)
        return 0.0;
    return gbr_scale_bandpass_band_ff(&g->scale, b) * g->sample_rate;
}

int64_t gbr_grid_latency_samples(const Gbr_Grid *g) {
    return g ? g->margin : 0;
}

int64_t gbr_grid_block_samples(const Gbr_Grid *g) {
    (void)g;
    return GRID_CORE;
}

/* Ensure the input buffer can hold `need` more samples beyond buf_len,
 * compacting/growing as required. */
static int buf_reserve(Gbr_Grid *g, int64_t need) {
    const int64_t limit = SIZE_MAX / sizeof(float);
    if (need > limit - g->buf_len)
        return 0;
    if (g->buf_len + need <= g->buf_cap)
        return 1;
    int64_t cap = g->buf_cap ? g->buf_cap : (GRID_CORE + 2 * g->margin + 64);
    if (cap > limit)
        cap = limit;
    while (g->buf_len + need > cap)
        cap = cap > limit / 2 ? limit : cap * 2;
    float *nb = realloc(g->buf, (size_t)cap * sizeof(float));
    if (!nb)
        return 0;
    g->buf = nb;
    g->buf_cap = cap;
    return 1;
}

int gbr_grid_failed(const Gbr_Grid *g) {
    return !g || g->failed;
}

int gbr_grid_feed(Gbr_Grid *g, const float *samples, int64_t n) {
    if (!g || g->failed)
        return 0;
    if (n == 0)
        return 1;
    if (g->flushed || n < 0 || !samples ||
        n > INT64_MAX - g->fed_end - GRID_CORE - g->margin - g->hop ||
        !buf_reserve(g, n)) {
        g->failed = 1;
        return 0;
    }
    memcpy(g->buf + g->buf_len, samples, (size_t)n * sizeof(float));
    g->buf_len += n;
    g->fed_end += n;
    return 1;
}

void gbr_grid_flush(Gbr_Grid *g) {
    if (g)
        g->flushed = 1;
}

/* Drop input samples strictly older than `keep_from` (absolute) from the front
 * of the buffer, advancing buf_base. */
static void buf_drop_before(Gbr_Grid *g, int64_t keep_from) {
    if (keep_from <= g->buf_base)
        return;
    int64_t drop = keep_from - g->buf_base;
    if (drop > g->buf_len)
        drop = g->buf_len;
    if (drop <= 0)
        return;
    memmove(g->buf, g->buf + drop, (size_t)(g->buf_len - drop) * sizeof(float));
    g->buf_len -= drop;
    g->buf_base += drop;
}

/* Analyze the core block containing absolute sample `c` (its center frame),
 * with overlap margins, into a fresh cached coefs store. Returns 1 on success
 * (g->coefs/g->blk0/g->blk1/g->have_block set), 0 on failure. */
static int analyze_block_for(Gbr_Grid *g, int64_t c) {
    int64_t blk0 = (c / GRID_CORE) * GRID_CORE;
    int64_t blk1 = blk0 + GRID_CORE;

    /* Padded analysis window, clamped to fed extent, origin aligned so that the
     * >> step_log2 sampling stays grid-aligned (shift is a multiple of align). */
    int64_t w0 = blk0 - g->margin;
    if (w0 < 0)
        w0 = 0;
    w0 -= (w0 % g->align);          /* align down */
    int64_t w1 = blk1 + g->margin;
    if (w1 > g->fed_end)
        w1 = g->fed_end;

    int64_t win_len = w1 - w0;
    if (win_len <= 0)
        return 0;

    /* The needed window must be inside the live buffer. */
    if (w0 < g->buf_base || w1 > g->buf_base + g->buf_len)
        return 0;

    Gbr_Coefs *coefs = gbr_coefs_new(g->analyzer);
    if (!coefs)
        return 0;
    const float *window = g->buf + (w0 - g->buf_base);
    if (!gbr_analyzer_analyze(g->analyzer, window, w0, w1, coefs)) {
        gbr_coefs_destroy(coefs);
        return 0;
    }

    if (g->coefs)
        gbr_coefs_destroy(g->coefs);
    g->coefs = coefs;
    g->blk0 = blk0;
    g->blk1 = blk1;
    g->have_block = 1;
    return 1;
}

/* Magnitude of band gbno at absolute sample time t, from the cached block. */
static float sample_band_mag(Gbr_Grid *g, int gbno, int64_t t) {
    int shift = gbr_analyzer_band_step_log2(g->analyzer, gbno);
    int64_t ci = t >> shift;
    float mag = 0.0f;
    gbr_coefs_band_magnitudes(g->coefs, gbno, ci, ci + 1, &mag);
    return mag;
}

const Gbr_Grid_Frame *gbr_grid_next(Gbr_Grid *g) {
    if (gbr_grid_failed(g))
        return NULL;

    int64_t c = g->next_frame * (int64_t)g->hop;

    /* The frame's center must lie within the fed signal. */
    if (c >= g->fed_end)
        return NULL; /* center past signal end: nothing more to emit */

    int64_t blk0 = (c / GRID_CORE) * GRID_CORE;
    int64_t blk1 = blk0 + GRID_CORE;

    /* A frame is emitted from its analyzed core block [blk0, blk1). That block
     * reproduces whole-file analysis only once the right-hand look-ahead is
     * present for ITS WHOLE EXTENT — i.e. fed_end >= blk1 + M — or on flush
     * (support then clipped at the true signal end, matching whole-file
     * analysis of the final samples). Gating per-frame on c+M would analyze a
     * block before its later frames have enough look-ahead, making output
     * depend on feed chunking. */
    int block_final = (g->fed_end >= blk1 + g->margin) || g->flushed;
    if (!block_final)
        return NULL;

    /* Ensure the cached block covers c. */
    if (!g->have_block || c < g->blk0 || c >= g->blk1) {
        /* Free history we no longer need before (re)analyzing. */
        int64_t need_from = blk0 - g->margin;
        if (need_from < 0)
            need_from = 0;
        need_from -= (need_from % g->align);
        buf_drop_before(g, need_from);
        if (!analyze_block_for(g, c)) {
            g->failed = 1;
            return NULL;
        }
    }

    int b;
    for (b = 0; b < g->n_bands; b++)
        g->mags[b] = sample_band_mag(g, b, c);

    g->frame.frame_index = g->next_frame;
    g->frame.sample_time = c;
    g->frame.time_seconds = (double)c / g->sample_rate;
    g->frame.n_bands = g->n_bands;
    g->frame.mags = g->mags;

    g->next_frame++;
    return &g->frame;
}

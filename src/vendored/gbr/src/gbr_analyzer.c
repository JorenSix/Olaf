// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
#include "gbr_analyzer.h"

#include "gbr_config.h"
#include "gbr_kernel.h"
#include "gbr_math.h"

#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const double tau = 2.0 * M_PI;

/* ---- small numeric helpers (ports of gaborator.h statics) ------------- */

static int next_power_of_two(int x) {
    --x;
    x |= x >> 1;
    x |= x >> 2;
    x |= x >> 4;
    x |= x >> 8;
    x |= x >> 16;
    return x + 1;
}

static unsigned int whichp2(unsigned int v) {
    unsigned int r;
    assert((v & (v - 1)) == 0);
    r = (v & 0xAAAAAAAA) != 0;
    r |= ((v & 0xCCCCCCCC) != 0) << 1;
    r |= ((v & 0xF0F0F0F0) != 0) << 2;
    r |= ((v & 0xFF00FF00) != 0) << 3;
    r |= ((v & 0xFFFF0000) != 0) << 4;
    return r;
}

/* ---- FFT engine caches (one engine per distinct size) ----------------- */

static Gbr_FFT *cache_fft(Gbr_Analyzer *a, unsigned int n) {
    int i;
    for (i = 0; i < a->n_fft_cache; i++)
        if (a->fft_cache_size[i] == n)
            return a->fft_cache[i];
    a->fft_cache[i] = gbr_fft_new(n);
    if (!a->fft_cache[i])
        return NULL;
    a->fft_cache_size[a->n_fft_cache] = n;
    return a->fft_cache[a->n_fft_cache++];
}

static Gbr_RFFT *cache_rfft(Gbr_Analyzer *a, unsigned int n) {
    int i;
    for (i = 0; i < a->n_rfft_cache; i++)
        if (a->rfft_cache_size[i] == n)
            return a->rfft_cache[i];
    a->rfft_cache[i] = gbr_rfft_new(n);
    if (!a->rfft_cache[i])
        return NULL;
    a->rfft_cache_size[a->n_rfft_cache] = n;
    return a->rfft_cache[a->n_rfft_cache++];
}

/* ---- analyzer-level scalar helpers (ports of analyzer methods) -------- */

/* Frequency-domain window standard deviation for a fractional frequency. */
static double ff_sd(const Gbr_Analyzer *a, double ff) {
    return a->params.overlap * gbr_scale_band_spacing_at(&a->scale, ff);
}

/* Time-domain window standard deviation in samples. */
static double time_sd(const Gbr_Analyzer *a, double ff) {
    return 1.0 / (tau * ff_sd(a, ff));
}

/* Analysis-direction time support of band gbno (eq_dir == 1, so for the
 * analysis direction d == 0 != eq_dir and the equalization branch in the C++
 * dir_support() is skipped; ports gaborator.h:2241-2259 for d == 0). */
static double analysis_support(const Gbr_Analyzer *a, double gbno) {
    return gbr_gaussian_support(time_sd(a, gbr_scale_bandpass_band_ff(&a->scale, gbno)),
                                a->params.max_error);
}

static int bandpass_bands_begin(void) { return 0; }
static int bandpass_bands_end(const Gbr_Analyzer *a) {
    return a->n_bandpass_bands_total;
}
static int band_lowpass(const Gbr_Analyzer *a) { return a->n_bands_total - 1; }

/* ---- band / zone / plan construction ---------------------------------- */

static Gbr_Band_Params *make_band(const Gbr_Analyzer *a, int oct, double gbno,
                                  int dc) {
    Gbr_Band_Params *bp = calloc(1, sizeof(*bp));
    double ff_global, ff, ffsd, bp_ff_support, dc_support, band_support;
    double band_2support;
    int exp = 0;

    if (!bp)
        return NULL;
    if (dc)
        gbno -= 0.8750526596806952;

    ff_global = gbr_scale_bandpass_band_ff(&a->scale, gbno);
    ff = ldexp(ff_global, oct);
    ffsd = ldexp(ff_sd(a, ff_global), oct);

    bp_ff_support = gbr_gaussian_support(ffsd, a->params.max_error * 0.5);
    dc_support = dc ? ff : 0;
    band_support = bp_ff_support + dc_support;
    band_2support = band_support * 2;

    if (!(band_2support > 0) || !isfinite(band_2support)) {
        free(bp);
        return NULL;
    }
    while (band_2support <= 0.5) {
        if (exp >= (int)(sizeof(int) * CHAR_BIT) - 2) {
            free(bp);
            return NULL;
        }
        band_2support *= 2;
        exp++;
    }
    bp->dc = dc;
    bp->ff = ff;
    bp->ffsd = ffsd;
    bp->step_log2 = exp;
    bp->ff_support = band_support;
    bp->time_support = ldexp(analysis_support(a, gbno), -oct);
    bp->plans = NULL;
    bp->n_plans = 0;
    return bp;
}

/* Port of make_zone (gaborator.h:2032-2154), analysis dir[0] only:
 * real bands hi->lo plus optional DC band; no mock bands. */
static int make_zone(Gbr_Analyzer *a, int oct, int zno, int band0, int band1,
                      int dc_zone) {
    Gbr_Zone *z = calloc(1, sizeof(*z));
    int cap = (band1 - band0) + (dc_zone ? 1 : 0);
    int m = 1;
    int gbno, i;
    double oct_support_d;
    int align, fat_size;

    if (!z)
        return 0;
    a->zones[zno] = z;
    a->n_zones++;
    z->bandparams = calloc(cap > 0 ? cap : 1, sizeof(*z->bandparams));
    if (!z->bandparams)
        return 0;

    for (i = 0; i < cap; i++) {
        Gbr_Band_Params *bp = make_band(a, oct, band0 + i, band0 + i == band1);
        if (!bp)
            return 0;
        z->bandparams[z->n_bandparams++] = bp;
    }

    for (i = 0; i < z->n_bandparams; i++)
        if (z->bandparams[i]->step_log2 > m)
            m = z->bandparams[i]->step_log2;
    z->max_step_log2 = m;
    if (m > a->max_step_log2)
        a->max_step_log2 = m;

    /* Analysis direction (d == 0) only. */
    oct_support_d = a->ds.time_support * 2.0;
    if (!(oct_support_d >= 0 && oct_support_d <= INT_MAX))
        return 0;
    z->oct_support = (int)oct_support_d;
    for (gbno = band0; gbno < band1; gbno++) {
        double s = analysis_support(a, gbno);
        double support = ceil(ldexp(s, -a->bands[gbno].oct));
        if (!(support >= 0 && support <= INT_MAX))
            return 0;
        int v = (int)support;
        if (v > z->oct_support)
            z->oct_support = v;
    }
    align = 1 << (z->max_step_log2 > 2 ? z->max_step_log2 : 2);
    if (z->oct_support > INT_MAX - (align - 1))
        return 0;
    fat_size = (z->oct_support + (align - 1)) & ~(align - 1);
    z->fat_size = fat_size;

    return 1;
}

/* Port of make_zones (gaborator.h:2002-2025) for log scales (has_lowpass_band
 * true, octaves_repeat configurable). */
static int make_zones(Gbr_Analyzer *a) {
    int zno = 0;
    int oct;
    int repeat = gbr_scale_octaves_repeat(&a->scale);

    /* Worst case: one zone per octave. */
    a->zones = calloc(a->n_octaves > 0 ? a->n_octaves : 1, sizeof(*a->zones));
    if (!a->zones)
        return 0;

    for (oct = 0; oct < a->n_octaves; oct++) {
        int tbno = a->octaves[oct].n_bands_above;
        int dc_oct = (oct == a->n_octaves - 1);
        int bp_bands_this_octave = a->octaves[oct].n_bands - dc_oct;
        if (oct < 2 || oct >= a->n_octaves - 2 || !repeat) {
            if (!make_zone(a, oct, zno, tbno, tbno + bp_bands_this_octave, dc_oct))
                return 0;
            zno++;
        }
        a->octaves[oct].z = a->zones[zno - 1];
    }
    return 1;
}

/* Build the per-band analysis kernel for one plan (port of the dir[0] parts of
 * make_band_plans_2, gaborator.h:2850-2945). */
static int make_band_plan(Gbr_Analyzer *a, Gbr_Plan *plan, int pno,
                           Gbr_Band_Params *bp) {
    Gbr_Band_Plan *bpl = &bp->plans[pno];
    unsigned int sftsize = plan->fftsize >> bp->step_log2;
    int fq_support, i;

    if (sftsize < (unsigned int)GBR_MIN_FFT_SIZE)
        sftsize = (unsigned int)GBR_MIN_FFT_SIZE;

    bpl->sftsize = sftsize;
    bpl->sftsize_log2 = whichp2(sftsize);
    if (sftsize > plan->sftsize_max)
        plan->sftsize_max = sftsize;
    bpl->sft = cache_fft(a, sftsize);

    bpl->kernel = calloc(sftsize, sizeof(float));
    bpl->shift_kernel = calloc(sftsize, 2 * sizeof(float));

    if (!bpl->sft || !bpl->kernel || !bpl->shift_kernel)
        return 0;

    bpl->center = bp->dc ? 0 : bp->ff * plan->fftsize;
    bpl->icenter = (int)rint(bpl->center);
    bpl->fq_offset_int = bpl->icenter - (int)(sftsize >> 1);

    fq_support = (int)ceil(bp->ff_support * plan->fftsize);
    for (i = -2 * fq_support; i < 2 * fq_support; i++) {
        int ii = i + bpl->fq_offset_int + (int)sftsize / 2;
        double this_ff = ii * plan->inv_fftsize_double;
        int ki = ii - bpl->fq_offset_int;
        double ev = gbr_eval_kernel(bp->dc, bp->ff, bp->ffsd, this_ff);
        if (sftsize == plan->fftsize) {
            int idx = ki & (int)(plan->fftsize - 1);
            bpl->kernel[idx] = (float)(bpl->kernel[idx] + ev);
        } else if (ki >= 0 && ki < (int)sftsize) {
            bpl->kernel[ki] = (float)(bpl->kernel[ki] + ev);
        }
    }

    /* Global phase removes the exact band center, including fractional bins. */
    double center = a->params.phase == GBR_PHASE_GLOBAL ? bpl->center : 0.0;
    for (i = 0; i < (int)sftsize; i++) {
        double arg = tau * ((double)i / sftsize) * (bpl->icenter - center);
        float tr = (float)cos(arg);
        float ti = (float)sin(arg);
        if (i & 1) {
            bpl->shift_kernel[2 * i] = -tr;
            bpl->shift_kernel[2 * i + 1] = -ti;
        } else {
            bpl->shift_kernel[2 * i] = tr;
            bpl->shift_kernel[2 * i + 1] = ti;
        }
    }

    /* Analysis-direction kernel scaling (gaborator.h:2837-2844). */
    {
        float scale = (float)a->params.coef_scale * plan->inv_fftsize_t;
        unsigned int j;
        for (j = 0; j < sftsize; j++)
            bpl->kernel[j] *= scale;
    }
    return 1;
}

/* Allocate per-band plan arrays then build each band's plan for plan pno. */
static int make_band_plans(Gbr_Analyzer *a, int pno) {
    int zno, b;
    for (zno = 0; zno < a->n_zones; zno++) {
        Gbr_Zone *z = a->zones[zno];
        for (b = 0; b < z->n_bandparams; b++) {
            Gbr_Band_Params *bp = z->bandparams[b];
            if (!bp->plans) {
                bp->plans = calloc(a->n_plans, sizeof(Gbr_Band_Plan));
                if (!bp->plans)
                    return 0;
                bp->n_plans = a->n_plans;
            }
            if (!make_band_plan(a, &a->plans[pno], pno, bp))
                return 0;
        }
    }
    return 1;
}

/* Build the per-plan downsampling kernel (port of ds_plan, dir[0],
 * gaborator.h:1579-1596). */
static int make_ds_plan(Gbr_Analyzer *a, Gbr_Plan *plan) {
    unsigned int sftsize = plan->fftsize >> 1;
    double scale = 1.0 / plan->fftsize;
    unsigned int i;
    plan->dsplan.sftsize = sftsize;
    plan->dsplan.kernel = calloc(sftsize, sizeof(float));
    if (!plan->dsplan.kernel)
        return 0;
    for (i = 0; i < sftsize; i++)
        plan->dsplan.kernel[i] = (float)(scale *
            gbr_gaussian_windowed_lowpass_1(a->ds.ff, a->ds.ff_sd,
                                            ((double)i / sftsize) - 0.5));
    plan->dsplan.rsft = cache_rfft(a, sftsize);
    return plan->dsplan.rsft != NULL;
}

static int init_plan(Gbr_Analyzer *a, Gbr_Plan *plan, unsigned int fftsize) {
    plan->fftsize = fftsize;
    plan->fftsize_log2 = whichp2(fftsize);
    plan->inv_fftsize_double = 1.0 / fftsize;
    plan->inv_fftsize_t = (float)plan->inv_fftsize_double;
    /* The shared scratch buffer must also hold the downsampling half-spectrum
     * including its Nyquist bin. */
    plan->sftsize_max = (fftsize >> 2) + 1;
    plan->rft = cache_rfft(a, fftsize);
    return plan->rft && make_ds_plan(a, plan);
}

/* Coefficient metadata: group contiguous bands with equal step_log2
 * (port of make_meta, gaborator.h:2968-2997). */
static int make_meta(Gbr_Analyzer *a) {
    int band = 0;
    int n = a->n_bands_total;

    a->cmeta_slice_len_log2 = 8;
    a->cmeta_band_oct = calloc(n, sizeof(int));
    a->cmeta_band_obno = calloc(n, sizeof(int));
    a->cmeta_octaves = calloc(n, sizeof(*a->cmeta_octaves));
    if (!a->cmeta_band_oct || !a->cmeta_band_obno || !a->cmeta_octaves)
        return 0;
    a->cmeta_n_octaves = 0;

    while (band < n) {
        int band0 = band;
        int shift = gbr_analyzer_band_step_log2(a, band0);
        int band1;
        while (band < n && gbr_analyzer_band_step_log2(a, band) == shift) {
            a->cmeta_band_oct[band] = a->cmeta_n_octaves;
            a->cmeta_band_obno[band] = band - band0;
            band++;
        }
        band1 = band;
        a->cmeta_octaves[a->cmeta_n_octaves].step_log2 = shift;
        a->cmeta_octaves[a->cmeta_n_octaves].n_bands = band1 - band0;
        a->cmeta_octaves[a->cmeta_n_octaves].n_bands_above = band0;
        a->cmeta_n_octaves++;
    }
    return 1;
}

/* ---- public construction ---------------------------------------------- */

Gbr_Analyzer *gbr_analyzer_new(const Gbr_Parameters *params,
                               const Gbr_Log_Fq_Scale *scale) {
    if (!params || !scale || scale->n_bandpass_bands_total <= 0 ||
        scale->n_bandpass_bands_total > INT_MAX - 2 ||
        !isfinite(params->overlap) || params->overlap <= 0 ||
        !(params->max_error > 0 && params->max_error < 1))
        return NULL;
    Gbr_Analyzer *a = calloc(1, sizeof(*a));
    int gbno, oct, obno, i;
    int fat_min, fat_max;
    unsigned int size_min, size_max, size;
    double ds_f0;

    if (!a)
        return NULL;
    a->params = *params;
    a->scale = *scale;

    /* Downsampling filter (gaborator.h ds_filter + the analyzer ctor's
     * ds(...) initializer at 1901-1903). */
    ds_f0 = 0.5 - 2 * gbr_gaussian_support(ff_sd(a, 0.5), a->params.max_error);
    if (ds_f0 < 0.25)
        ds_f0 = 0.25;
    {
        double f1 = 0.5;
        double support, tsd;
        a->ds.f0 = ds_f0;
        a->ds.ff = (ds_f0 + f1) * 0.5;
        support = (f1 - ds_f0) * 0.5;
        a->ds.ff_sd = gbr_gaussian_support_inv(support, a->params.max_error);
        tsd = gbr_sd_f2t(a->ds.ff_sd);
        a->ds.time_support = gbr_gaussian_support(tsd, a->params.max_error * 0.4);
    }

    a->n_bandpass_bands_total = gbr_scale_n_bandpass_bands(&a->scale);
    a->n_bands_total = a->n_bandpass_bands_total + 1; /* + lowpass band */

    /* Octave assignment (gaborator.h:1908-1948). */
    a->bands = calloc(a->n_bands_total, sizeof(*a->bands));
    /* octaves: grown as needed; bandpass count bounds octave count. */
    a->octaves = calloc(a->n_bands_total + 1, sizeof(*a->octaves));
    if (!a->bands || !a->octaves)
        goto fail;
    oct = 0;
    obno = 0;
    a->octaves[0].n_bands = 0;
    a->octaves[0].n_bands_above = 0;
    for (gbno = bandpass_bands_begin(); gbno < bandpass_bands_end(a); gbno++) {
        double ff = gbr_scale_bandpass_band_ff(&a->scale, gbno);
        double ffsd = ff_sd(a, ff);
        double ff_support = gbr_gaussian_support(ffsd, a->params.max_error * 0.5);
        while (a->params.multirate &&
               ff + ff_support <= ldexp(a->ds.f0, -(oct + 1))) {
            if (oct == a->n_bands_total)
                goto fail;
            oct++;
            a->octaves[oct].n_bands = 0;
            a->octaves[oct].n_bands_above = gbno;
            obno = 0;
        }
        a->bands[gbno].oct = oct;
        a->bands[gbno].obno = obno;
        a->octaves[oct].n_bands++;
        obno++;
    }
    /* Lowpass band in the same octave as the last bandpass band. */
    assert(gbno == band_lowpass(a));
    a->bands[gbno].oct = oct;
    a->bands[gbno].obno = obno;
    a->octaves[oct].n_bands++;

    a->n_octaves = oct + 1;
    assert(a->n_octaves >= 1);

    a->max_step_log2 = 0;
    if (!make_zones(a))
        goto fail;

    /* Find fat_min / fat_max across zones that contain >= 1 band. */
    fat_min = INT_MAX;
    fat_max = 0;
    for (i = 0; i < a->n_zones; i++) {
        Gbr_Zone *z = a->zones[i];
        if (z->n_bandparams > 0) {
            if (z->fat_size < fat_min) fat_min = z->fat_size;
            if (z->fat_size > fat_max) fat_max = z->fat_size;
        }
    }

    /* Plan sizing (gaborator.h:1961-1977). */
    /* Allow for both margins, power-of-two rounding and two doublings
     * while keeping even the largest FFT representable as an int. */
    if (fat_max > INT_MAX / 16 || fat_min > fat_max)
        goto fail;
    size_min = (unsigned int)next_power_of_two(fat_min * 2 + 1);
    if (size_min < (unsigned int)GBR_MIN_FFT_SIZE * 2)
        size_min = (unsigned int)GBR_MIN_FFT_SIZE * 2;
    size_max = (unsigned int)next_power_of_two(fat_max * 2 + 1);
    if (size_max < (unsigned int)GBR_MIN_FFT_SIZE * 2)
        size_max = (unsigned int)GBR_MIN_FFT_SIZE * 2;

    /* Count plans first: size_min, then doublings up to size_max << N_BIG. */
    a->n_plans = 1;
    {
        unsigned int sm = size_max << 2 /* GABORATOR_N_BIG_PLANS = 2 */;
        for (size = size_min; size < sm;) {
            size *= 2;
            a->n_plans++;
        }
    }
    a->plans = calloc(a->n_plans, sizeof(*a->plans));
    if (!a->plans)
        goto fail;

    /* All transform lengths are powers of two, so each cache holds at most
     * one entry per bit in an unsigned int. */
    size_t slots = CHAR_BIT * sizeof(unsigned int);
    a->fft_cache = calloc(slots, sizeof(*a->fft_cache));
    a->fft_cache_size = calloc(slots, sizeof(*a->fft_cache_size));
    a->rfft_cache = calloc(slots, sizeof(*a->rfft_cache));
    a->rfft_cache_size = calloc(slots, sizeof(*a->rfft_cache_size));
    if (!a->fft_cache || !a->fft_cache_size || !a->rfft_cache || !a->rfft_cache_size)
        goto fail;

    if (!init_plan(a, &a->plans[0], size_min))
        goto fail;
    {
        unsigned int sm = size_max << 2;
        int pi = 1;
        for (size = size_min; size < sm;) {
            size *= 2;
            if (!init_plan(a, &a->plans[pi++], size))
                goto fail;
        }
    }

    /* Build per-band kernels for every plan. */
    for (i = 0; i < a->n_plans; i++)
        if (!make_band_plans(a, i))
            goto fail;

    /* Largest FFT / SFT sizes. */
    a->fftsize_max = 0;
    a->sftsize_max = 0;
    for (i = 0; i < a->n_plans; i++) {
        if (a->plans[i].fftsize > a->fftsize_max)
            a->fftsize_max = a->plans[i].fftsize;
        if (a->plans[i].sftsize_max > a->sftsize_max)
            a->sftsize_max = a->plans[i].sftsize_max;
    }

    if (!make_meta(a))
        goto fail;
    return a;

fail:
    gbr_analyzer_destroy(a);
    return NULL;
}

void gbr_analyzer_destroy(Gbr_Analyzer *a) {
    int i, z, b, p;
    if (!a)
        return;
    for (z = 0; z < a->n_zones; z++) {
        Gbr_Zone *zone = a->zones[z];
        for (b = 0; b < zone->n_bandparams; b++) {
            Gbr_Band_Params *bp = zone->bandparams[b];
            for (p = 0; p < bp->n_plans; p++) {
                free(bp->plans[p].kernel);
                free(bp->plans[p].shift_kernel);
            }
            free(bp->plans);
            free(bp);
        }
        free(zone->bandparams);
        free(zone);
    }
    free(a->zones);
    for (p = 0; a->plans && p < a->n_plans; p++)
        free(a->plans[p].dsplan.kernel);
    free(a->plans);
    free(a->bands);
    free(a->octaves);
    free(a->cmeta_band_oct);
    free(a->cmeta_band_obno);
    free(a->cmeta_octaves);
    for (i = 0; i < a->n_fft_cache; i++)
        gbr_fft_destroy(a->fft_cache[i]);
    free(a->fft_cache);
    free(a->fft_cache_size);
    for (i = 0; i < a->n_rfft_cache; i++)
        gbr_rfft_destroy(a->rfft_cache[i]);
    free(a->rfft_cache);
    free(a->rfft_cache_size);
    free(a);
}

/* ---- accessors -------------------------------------------------------- */

int gbr_analyzer_band_step_log2(const Gbr_Analyzer *a, int gbno) {
    int oct = a->bands[gbno].oct;
    int obno = a->bands[gbno].obno;
    Gbr_Zone *z = a->octaves[oct].z;
    return z->bandparams[obno]->step_log2 + oct;
}

unsigned int gbr_analyzer_fat_size(const Gbr_Analyzer *a, int oct) {
    return (unsigned int)a->octaves[oct].z->fat_size;
}

int gbr_analyzer_align(const Gbr_Analyzer *a, int oct) {
    return 1 << a->octaves[oct].z->max_step_log2;
}

int gbr_analyzer_bno_merge(const Gbr_Analyzer *a, int oct, int obno) {
    return obno + a->octaves[oct].n_bands_above;
}

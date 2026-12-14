// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
#include "gbr_analyze.h"

#include "gbr_vector.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* shift_left (gaborator.h:144): a << b via uint64_t to avoid signed-shift UB. */
static int64_t shift_left(int64_t a, unsigned int b) {
    if (a < 0)
        return -(int64_t)(((uint64_t)(-a)) << b);
    return (int64_t)(((uint64_t)a) << b);
}

/* ---- coefficient store ------------------------------------------------ */

Gbr_Coefs *gbr_coefs_new(const Gbr_Analyzer *a) {
    int i;
    if (!a)
        return NULL;
    Gbr_Coefs *c = calloc(1, sizeof(*c));
    if (!c)
        return NULL;
    c->n_bands = a->n_bands_total;
    c->step_log2 = calloc(c->n_bands > 0 ? c->n_bands : 1, sizeof(int));
    c->bands = calloc(c->n_bands > 0 ? c->n_bands : 1, sizeof(Gbr_Band_Coefs));
    c->band_oct = calloc(c->n_bands > 0 ? c->n_bands : 1, sizeof(int));
    if (!c->step_log2 || !c->bands || !c->band_oct)
        goto fail;
    for (i = 0; i < c->n_bands; i++) {
        c->step_log2[i] = gbr_analyzer_band_step_log2(a, i);
        c->band_oct[i] = a->cmeta_band_oct[i];
        c->bands[i].i_lo = 0;
        c->bands[i].i_hi = 0;
        c->bands[i].data = NULL;
    }
    c->slice_len = 1 << a->cmeta_slice_len_log2;
    c->n_octaves = a->cmeta_n_octaves;
    c->oct_slice_lo = calloc(c->n_octaves > 0 ? c->n_octaves : 1,
                             sizeof(int64_t));
    c->oct_slice_hi = calloc(c->n_octaves > 0 ? c->n_octaves : 1,
                             sizeof(int64_t));
    if (!c->oct_slice_lo || !c->oct_slice_hi)
        goto fail;
    for (i = 0; i < c->n_octaves; i++) {
        c->oct_slice_lo[i] = INT64_MAX;
        c->oct_slice_hi[i] = INT64_MIN;
    }
    return c;

fail:
    gbr_coefs_destroy(c);
    return NULL;
}

void gbr_coefs_destroy(Gbr_Coefs *c) {
    int i;
    if (!c)
        return;
    for (i = 0; c->bands && i < c->n_bands; i++)
        free(c->bands[i].data);
    free(c->bands);
    free(c->step_log2);
    free(c->band_oct);
    free(c->oct_slice_lo);
    free(c->oct_slice_hi);
    free(c);
}

/* floor/ceil a coefficient index to slice boundaries. */
static int64_t slice_floor(int64_t i, int slice_len) {
    int64_t q = i / slice_len;
    if (i < 0 && i % slice_len != 0)
        q--;
    return q * slice_len;
}
static int64_t slice_ceil(int64_t i, int slice_len) {
    return slice_floor(i + slice_len - 1, slice_len);
}

static int reserve_band(Gbr_Band_Coefs *b, int64_t i0, int64_t i1) {
    if (b->data && i0 >= b->i_lo && i1 <= b->i_hi)
        return 1;
    int64_t lo = b->data && b->i_lo < i0 ? b->i_lo : i0;
    int64_t hi = b->data && b->i_hi > i1 ? b->i_hi : i1;
    uint64_t count = (uint64_t)hi - (uint64_t)lo;
    if (count > SIZE_MAX / (2 * sizeof(float)))
        return 0;
    /* Leave zero-filled space in the direction of growth. The octave's
     * materialized slice range still depends only on requested coefficients. */
    int64_t capacity = b->i_hi - b->i_lo;
    if ((uint64_t)capacity <= SIZE_MAX / (4 * sizeof(float)) &&
        count < (uint64_t)capacity * 2) {
        int64_t spare = 2 * capacity - (int64_t)count;
        if (lo < b->i_lo && lo >= INT64_MIN + spare)
            lo -= spare;
        else if (hi <= INT64_MAX - spare)
            hi += spare;
        count = (uint64_t)(hi - lo);
    }
    float *data = calloc((size_t)count, 2 * sizeof(float));
    if (!data)
        return 0;
    if (b->data) {
        memcpy(data + (size_t)(b->i_lo - lo) * 2, b->data,
               (size_t)(b->i_hi - b->i_lo) * 2 * sizeof(float));
        free(b->data);
    }
    b->data = data;
    b->i_lo = lo;
    b->i_hi = hi;
    return 1;
}

/* Accumulate buf[0..(i1-i0)) (interleaved complex) into band gbno at
 * coefficient indices [i0, i1), growing the dense buffer to cover the union
 * of its current range and [i0, i1). Mirrors gaborator's add() into a row. */
static int coefs_add(Gbr_Coefs *c, int gbno, int64_t i0, int64_t i1,
                      const float *buf) {
    Gbr_Band_Coefs *b = &c->bands[gbno];
    int oct = c->band_oct[gbno];
    int64_t sl, sh;
    int64_t j;
    if (i1 <= i0)
        return 1;
    if (!reserve_band(b, i0, i1))
        return 0;

    /* Touching any coefficient in [i0,i1) creates the covering slices in this
     * cmeta-octave's range_vector, so expand the octave's union slice range. */
    sl = slice_floor(i0, c->slice_len);
    sh = slice_ceil(i1, c->slice_len);
    if (sl < c->oct_slice_lo[oct])
        c->oct_slice_lo[oct] = sl;
    if (sh > c->oct_slice_hi[oct])
        c->oct_slice_hi[oct] = sh;
    for (j = i0; j < i1; j++) {
        b->data[(size_t)(j - b->i_lo) * 2] += buf[(size_t)(j - i0) * 2];
        b->data[(size_t)(j - b->i_lo) * 2 + 1] += buf[(size_t)(j - i0) * 2 + 1];
    }
    return 1;
}

void gbr_coefs_foreach(const Gbr_Coefs *c, Gbr_Coef_Visitor f, void *user) {
    int gbno;
    for (gbno = 0; gbno < c->n_bands; gbno++) {
        const Gbr_Band_Coefs *b = &c->bands[gbno];
        int oct = c->band_oct[gbno];
        int shift = c->step_log2[gbno];
        int64_t lo = c->oct_slice_lo[oct];
        int64_t hi = c->oct_slice_hi[oct];
        int64_t ci;
        if (lo > hi)
            continue; /* octave never touched */
        for (ci = lo; ci < hi; ci++) {
            float re = 0, im = 0;
            if (ci >= b->i_lo && ci < b->i_hi) {
                re = b->data[(size_t)(ci - b->i_lo) * 2];
                im = b->data[(size_t)(ci - b->i_lo) * 2 + 1];
            }
            f(user, gbno, shift_left(ci, (unsigned int)shift), re, im);
        }
    }
}

void gbr_coefs_band_magnitudes(const Gbr_Coefs *c, int gbno,
                               int64_t i0, int64_t i1, float *out) {
    const Gbr_Band_Coefs *b = &c->bands[gbno];
    int oct = c->band_oct[gbno];
    int64_t lo = c->oct_slice_lo[oct];
    int64_t hi = c->oct_slice_hi[oct];
    int64_t ci;
    size_t k = 0;
    for (ci = i0; ci < i1; ci++, k++) {
        /* Only slices materialized in this cmeta-octave hold data; outside the
         * octave-union range every band reads as zero (missing slice). */
        if (lo <= hi && ci >= lo && ci < hi &&
            ci >= b->i_lo && ci < b->i_hi) {
            float re = b->data[(size_t)(ci - b->i_lo) * 2];
            float im = b->data[(size_t)(ci - b->i_lo) * 2 + 1];
            out[k] = sqrtf(re * re + im * im);
        } else {
            out[k] = 0.0f;
        }
    }
}

/* ---- helpers (ports of gaborator.h statics) --------------------------- */

static int64_t shift_right_exact(int64_t a, int b) {
    assert((a & (((int64_t)1 << b) - 1)) == 0);
    return a >> b;
}

/* copy_overlapping_zerofill (gaborator.h:1376): fill dst[0..dstlen) with real
 * src values for indices in [i0, i1), zero elsewhere. dst index k maps to
 * src position (k) relative to i0. */
static void copy_overlapping_zerofill(float *dst, size_t dstlen,
                                      const float *src, int64_t i0, int64_t i1) {
    int64_t overlap_begin = 0 > i0 ? 0 : i0;
    int64_t overlap_end = (int64_t)dstlen < i1 ? (int64_t)dstlen : i1;
    size_t k;
    if (overlap_end <= overlap_begin) {
        for (k = 0; k < dstlen; k++)
            dst[k] = 0;
        return;
    }
    for (k = 0; k < (size_t)overlap_begin; k++)
        dst[k] = 0;
    for (k = (size_t)overlap_begin; k < (size_t)overlap_end; k++)
        dst[k] = src[(int64_t)k - i0];
    for (k = (size_t)overlap_end; k < dstlen; k++)
        dst[k] = 0;
}

/* get_real_spectrum_coef (gaborator.h:1390-1405) on interleaved floats. */
static void get_real_spectrum_coef(const float *coefs, int i,
                                   unsigned int fftsize, float *re, float *im) {
    int neg_fq;
    i &= (int)(fftsize - 1);
    neg_fq = (i > (int)(fftsize >> 1));
    if (neg_fq)
        i = (int)fftsize - i;
    *re = coefs[2 * i];
    *im = neg_fq ? -coefs[2 * i + 1] : coefs[2 * i + 1];
}

/* choose_plan (gaborator.h:1827). */
static int choose_plan(const Gbr_Plan *plans, int n_plans, int64_t size,
                       unsigned int fat_size) {
    int i = 0;
    int n_big = 0;
    while (i < n_plans - 1 && plans[i].fftsize < (1 + 2 * fat_size))
        i++;
    while (i < n_plans - 1 && n_big < 2 /* GABORATOR_N_BIG_PLANS */ &&
           plans[i].fftsize < (unsigned int)(size + 2 * fat_size)) {
        i++;
        n_big++;
    }
    return i;
}

/* ---- analysis buffers ------------------------------------------------- */

typedef struct {
    float *slice;     /* fftsize_max real */
    float *spectrum;  /* fftsize_max complex */
    float *tmp;       /* sftsize_max complex (sdata) */
    float *band;      /* sftsize_max complex */
    float *coefbuf;   /* sftsize_max complex */
    float *ddata;     /* fftsize_max complex (reused as real_ddata) */
} Gbr_Buffers;

static int buffers_init(Gbr_Buffers *b, unsigned int fftsize_max,
                         unsigned int sftsize_max) {
    if ((uint64_t)fftsize_max * 2 * sizeof(float) > SIZE_MAX ||
        (uint64_t)sftsize_max * 2 * sizeof(float) > SIZE_MAX)
        return 0;
    b->slice = gbr_fft_aligned_malloc((size_t)fftsize_max * sizeof(float));
    b->spectrum = gbr_fft_aligned_malloc((size_t)fftsize_max * 2 * sizeof(float));
    b->tmp = gbr_fft_aligned_malloc((size_t)sftsize_max * 2 * sizeof(float));
    b->band = gbr_fft_aligned_malloc((size_t)sftsize_max * 2 * sizeof(float));
    b->coefbuf = gbr_fft_aligned_malloc((size_t)sftsize_max * 2 * sizeof(float));
    b->ddata = gbr_fft_aligned_malloc((size_t)fftsize_max * 2 * sizeof(float));
    return b->slice && b->spectrum && b->tmp && b->band && b->coefbuf && b->ddata;
}

static void buffers_free(Gbr_Buffers *b) {
    gbr_fft_aligned_free(b->slice);
    gbr_fft_aligned_free(b->spectrum);
    gbr_fft_aligned_free(b->tmp);
    gbr_fft_aligned_free(b->band);
    gbr_fft_aligned_free(b->coefbuf);
    gbr_fft_aligned_free(b->ddata);
}

/* ---- spectrum processing (port of the analyze2 spectrum callback, 2554) - */

static int process_spectrum(const Gbr_Analyzer *a, Gbr_Buffers *bufs, int oct,
                             int pno, const float *spectrum, int64_t buf_t0,
                             int64_t t0, int64_t t1, Gbr_Coefs *out) {
    Gbr_Zone *z = a->octaves[oct].z;
    const Gbr_Plan *plan = &a->plans[pno];
    int obno;

    for (obno = 0; obno < z->n_bandparams; obno++) {
        Gbr_Band_Params *bp = z->bandparams[obno];
        Gbr_Band_Plan *bpl = &bp->plans[pno];
        unsigned int sftsize = bpl->sftsize;
        int start_index = bpl->fq_offset_int;
        int end_index = bpl->fq_offset_int + (int)sftsize;
        int coef_shift = bp->step_log2;
        int support;
        int64_t ii, ii0, ii1;
        unsigned int i;

        if (start_index >= 0 &&
            end_index < (int)((plan->fftsize >> 1) + 1)) {
            /* Fast path: slice lies in positive-frequency half. */
            gbr_elementwise_product_real(bufs->tmp,
                                         spectrum + (size_t)start_index * 2,
                                         bpl->kernel, sftsize);
        } else {
            for (i = 0; i < sftsize; i++) {
                float re, im;
                get_real_spectrum_coef(spectrum, start_index + (int)i,
                                       plan->fftsize, &re, &im);
                bufs->tmp[2 * i] = re * bpl->kernel[i];
                bufs->tmp[2 * i + 1] = im * bpl->kernel[i];
            }
        }

        /* To time domain. */
        gbr_fft_inverse(bpl->sft, bufs->tmp, bufs->band);

        if (a->params.phase == GBR_PHASE_GLOBAL) {
            /* Anchor the slice to absolute time. The lowpass center is zero. */
            double ff = bpl->center * plan->inv_fftsize_double;
            double arg = -2.0 * M_PI * buf_t0 * ff;
            gbr_elementwise_product_times_scalar(
                bufs->coefbuf, bufs->band, bpl->shift_kernel,
                (float)cos(arg), (float)sin(arg), sftsize);
        } else {
            gbr_elementwise_product(bufs->coefbuf, bufs->band, bpl->shift_kernel,
                                    sftsize);
        }

        ii = shift_right_exact(buf_t0, coef_shift);
        support = (int)ceil(bp->time_support);
        ii0 = (t0 - support) >> coef_shift;
        if (ii > ii0)
            ii0 = ii;
        ii1 = ((t1 + support) >> coef_shift) + 1;
        if (ii + (int64_t)sftsize < ii1)
            ii1 = ii + (int64_t)sftsize;

        if (!coefs_add(out, gbr_analyzer_bno_merge(a, oct, obno), ii0, ii1,
                       bufs->coefbuf + (size_t)(ii0 - ii) * 2))
            return 0;
    }
    return 1;
}

/* ---- analyze_sliced (port of gaborator.h:1672-1819) ------------------- */

static int analyze_sliced(const Gbr_Analyzer *a, Gbr_Buffers *bufs, int oct,
                           const float *real_signal, int64_t t0, int64_t t1,
                           double included_ds_support, Gbr_Coefs *out) {
    int fat_size = (int)gbr_analyzer_fat_size(a, oct);
    int pno = choose_plan(a->plans, a->n_plans, t1 - t0, (unsigned int)fat_size);
    const Gbr_Plan *plan = &a->plans[pno];
    int filet_size = (int)plan->fftsize - 2 * fat_size;
    int64_t slice_t0_noalign = t0;
    int64_t slice_t0 = t0 & ~((int64_t)gbr_analyzer_align(a, oct) - 1);
    int64_t n_slices = ((t1 - slice_t0) + (filet_size - 1)) / filet_size;
    int ds_full_support = (int)ceil(a->ds.time_support);
    int ds_trimmed_support = (int)ceil(a->ds.time_support - included_ds_support);
    int64_t dst0a = (t0 >> 1) - ds_trimmed_support;
    int64_t dst1a = (t1 >> 1) + 1 + ds_trimmed_support;
    int64_t dsbuf_len = dst1a - dst0a;
    float *dsbuf = NULL;
    int recurse = (oct + 1 < a->n_octaves);
    int64_t slice_i;

    assert(t1 >= t0);

    if (recurse) {
        if ((uint64_t)dsbuf_len > SIZE_MAX / sizeof(float))
            return 0;
        dsbuf = calloc((size_t)dsbuf_len, sizeof(float));
        if (!dsbuf)
            return 0;
    }

    /* Clear the fat on both ends of the slice buffer once. */
    memset(bufs->slice, 0, (size_t)fat_size * sizeof(float));
    memset(bufs->slice + plan->fftsize - fat_size, 0,
           (size_t)fat_size * sizeof(float));

    for (slice_i = 0; slice_i < n_slices; slice_i++) {
        int64_t slice_t1;
        if (slice_t0 >= t1)
            break;
        slice_t1 = slice_t0 + filet_size < t1 ? slice_t0 + filet_size : t1;
        copy_overlapping_zerofill(bufs->slice + fat_size, (size_t)filet_size,
                                  real_signal, t0 - slice_t0, t1 - slice_t0);
        gbr_rfft_forward(plan->rft, bufs->slice, bufs->spectrum);

        if (!process_spectrum(a, bufs, oct, pno, bufs->spectrum,
                              slice_t0 - fat_size, t0, t1, out)) {
            free(dsbuf);
            return 0;
        }

        if (recurse) {
            unsigned int half_size = plan->dsplan.sftsize >> 1;
            int64_t ii0 = (slice_t0_noalign >> 1) - ds_full_support;
            int64_t ii1 = (slice_t1 >> 1) + 1 + ds_full_support;
            int64_t ddata_idx = shift_right_exact(slice_t0 - fat_size, 1);
            float *real_ddata = bufs->ddata;
            int64_t ii;

            if (ii0 < ddata_idx) ii0 = ddata_idx;
            if (ii1 > ddata_idx + (int64_t)plan->dsplan.sftsize)
                ii1 = ddata_idx + (int64_t)plan->dsplan.sftsize;
            if (ii0 < dst0a) ii0 = dst0a;
            if (ii1 > dst0a + dsbuf_len) ii1 = dst0a + dsbuf_len;

            /* Positive frequencies: spectrum * lowpass kernel (complex x real). */
            gbr_elementwise_product_real(bufs->tmp, bufs->spectrum,
                                         plan->dsplan.kernel + half_size,
                                         half_size);
            /* Nyquist = 0 */
            bufs->tmp[2 * half_size] = 0;
            bufs->tmp[2 * half_size + 1] = 0;
            gbr_rfft_inverse(plan->dsplan.rsft, bufs->tmp, real_ddata);
            for (ii = ii0; ii < ii1; ii++)
                dsbuf[ii - dst0a] += real_ddata[ii - ddata_idx];
        }

        slice_t0 = slice_t1;
        slice_t0_noalign = slice_t0;
    }

    if (recurse) {
        int ok = analyze_sliced(a, bufs, oct + 1, dsbuf, dst0a, dst1a,
                                a->ds.time_support / 2, out);
        free(dsbuf);
        return ok;
    }
    return 1;
}

/* ---- public entry ----------------------------------------------------- */

int gbr_analyzer_analyze(const Gbr_Analyzer *a, const float *real_signal,
                         int64_t t0, int64_t t1, Gbr_Coefs *out) {
    Gbr_Buffers bufs = {0};
    if (!a || !out || t1 < t0 || (!real_signal && t1 > t0))
        return 0;
    if (t0 == t1)
        return 1;
    if ((uint64_t)t1 - (uint64_t)t0 > SIZE_MAX / sizeof(float) ||
        t0 < INT64_MIN + a->fftsize_max || t1 > INT64_MAX - a->fftsize_max)
        return 0;
    int ok = buffers_init(&bufs, a->fftsize_max, a->sftsize_max) &&
             analyze_sliced(a, &bufs, 0, real_signal, t0, t1, 0.0, out);
    buffers_free(&bufs);
    return ok;
}

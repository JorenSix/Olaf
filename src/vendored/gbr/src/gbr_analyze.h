// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Analysis loop and coefficient store for the ANSI C port of Gaborator.
//
// Ports the analysis call chain (gaborator.h analyze2 -> analyze_sliced ->
// spectrum callback) for the float, analysis-only path. Coefficients are
// stored in a simple dense per-band growable complex buffer (Gbr_Coefs); the
// C++ sparse sliced range_vector exists only to bound memory and is not needed
// for parity. Accumulated values and (gbno, sample_time, complex) iteration
// tuples match the C++ analyzer exactly.

#ifndef GBR_ANALYZE_H
#define GBR_ANALYZE_H

#include <stdint.h>

#include "gbr_analyzer.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Dense coefficient storage for a single band: interleaved complex floats
 * covering allocated indices [i_lo, i_hi), including zero-filled spare room. */
typedef struct {
    int64_t i_lo;
    int64_t i_hi;
    float *data; /* 2 * (i_hi - i_lo) floats, or NULL if empty */
} Gbr_Band_Coefs;

/* All coefficients, one Gbr_Band_Coefs per band, plus the per-band time step.
 *
 * To mirror the C++ sliced storage, coefficients are materialized over whole
 * slices (length 1 << slice_len_log2) and grouped by cmeta-octave: every band
 * in a cmeta-octave shares the same coefficient-index range, namely the union
 * of all slices any band in that octave touched. oct_slice_lo/hi track that
 * union (in coefficient indices) per cmeta-octave during accumulation; the
 * dense per-band buffers are grown to those bounds on demand. */
typedef struct {
    int n_bands;
    int *step_log2;          /* n_bands entries */
    Gbr_Band_Coefs *bands;   /* n_bands entries */

    int slice_len;           /* 1 << cmeta_slice_len_log2 */
    int n_octaves;           /* cmeta_n_octaves */
    int *band_oct;           /* n_bands entries: cmeta-octave of each band */
    int64_t *oct_slice_lo;   /* n_octaves: union slice-aligned lo (coef idx) */
    int64_t *oct_slice_hi;   /* n_octaves: union slice-aligned hi (coef idx) */
} Gbr_Coefs;

/** Allocate a coefficient set sized for the analyzer's band count. Returns NULL on failure. */
Gbr_Coefs *gbr_coefs_new(const Gbr_Analyzer *a);
void gbr_coefs_destroy(Gbr_Coefs *c);

/** Analyze t1 - t0 samples starting at real_signal[0], accumulating into out.
 *  Returns 1 on success, 0 on invalid input or allocation failure. On failure,
 *  out may hold partial results and should be destroyed before retrying. */
int gbr_analyzer_analyze(const Gbr_Analyzer *a, const float *real_signal,
                         int64_t t0, int64_t t1, Gbr_Coefs *out);

/* Iteration: visit every stored coefficient in ascending band, then ascending
 * sample time, mirroring gaborator::process over the full range. */
typedef void (*Gbr_Coef_Visitor)(void *user, int gbno, int64_t sample_time,
                                  float re, float im);
void gbr_coefs_foreach(const Gbr_Coefs *c, Gbr_Coef_Visitor f, void *user);

/* Write coefficient magnitudes |coef| for band gbno over coefficient-index
 * range [i0, i1) into out (i1 - i0 floats). Indices outside the band's stored
 * range yield 0, mirroring gaborator::abs_row_source over a sliced row. This
 * is the base-resolution source for image rendering (gbr_resample). */
void gbr_coefs_band_magnitudes(const Gbr_Coefs *c, int gbno,
                               int64_t i0, int64_t i1, float *out);

#ifdef __cplusplus
}
#endif

#endif

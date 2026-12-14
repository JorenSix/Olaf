// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Analyzer configuration for the ANSI C port of Gaborator: the transform
// parameters and the logarithmic frequency scale.
//
// Port of the analysis-relevant parts of gaborator::parameters (gaborator.h
// ~1234) and gaborator::log_fq_scale (gaborator.h ~982). Only the fields the
// analysis path reads are kept; synthesis-only parameters (synthesis flag,
// dual kernels) are dropped. Both structs are plain value types filled by the
// caller via the init helpers below.

#ifndef GBR_SCALE_H
#define GBR_SCALE_H

#include "gbr_math.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Phase convention. Matches gaborator::coef_phase. The reference config uses
 *  GBR_PHASE_LOCAL. */
typedef enum {
    GBR_PHASE_GLOBAL = 0,
    GBR_PHASE_LOCAL = 1
} Gbr_Phase;

/** Transform parameters (analysis subset of gaborator::parameters). */
typedef struct {
    double overlap;       /* window overlap; default 0.7 */
    double max_error;     /* truncation error budget; default 1e-5 */
    double coef_scale;    /* coefficient scale; default 1.0 */
    Gbr_Phase phase;      /* default GBR_PHASE_LOCAL */
    int lowpass_version;  /* default 2 */
    int multirate;        /* default 1 (true) */
} Gbr_Parameters;

/** Fill p with the version-2 defaults (overlap 0.7, max_error 1e-5,
 *  coef_scale 1.0, phase local, lowpass_version 2, multirate true). */
void gbr_parameters_init(Gbr_Parameters *p);

/** Logarithmic frequency scale (port of gaborator::log_fq_scale). */
typedef struct {
    /* Inputs */
    double bands_per_octave;
    double ff_min;
    double ff_ref;
    /* Derived (filled by gbr_log_fq_scale_init) */
    Gbr_Affine log2ff_bandpass_band;
    Gbr_Affine bandpass_band_log2ff;
    int n_bandpass_bands_total;
    int ffref_gbno;
} Gbr_Log_Fq_Scale;

/** Initialize a log frequency scale from its three inputs, computing the
 *  derived affine transforms and band counts (ports gaborator.h:983-1032).
 *  All arguments must be finite. Use 1 to 4096 bands per octave and
 *  32 * bands_per_octave / INT_MAX <= ff_min < 0.5. The tuning reference
 *  ff_ref must be positive (the C++ default is 0.5).
 *  @return 1 on success, or 0 on invalid input, clearing s if supplied. */
int gbr_log_fq_scale_init(Gbr_Log_Fq_Scale *s, double bands_per_octave,
                          double ff_min, double ff_ref);

/** Center fractional frequency of (possibly fractional) bandpass band gbno. */
double gbr_scale_bandpass_band_ff(const Gbr_Log_Fq_Scale *s, double gbno);

/** Frequency spacing between adjacent bands near fractional frequency ff. */
double gbr_scale_band_spacing_at(const Gbr_Log_Fq_Scale *s, double ff);

/** True iff octaves repeat and can share coefficients (integer bpo >= 6). */
int gbr_scale_octaves_repeat(const Gbr_Log_Fq_Scale *s);

/** Number of bandpass bands (excludes the lowpass band). */
int gbr_scale_n_bandpass_bands(const Gbr_Log_Fq_Scale *s);

#ifdef __cplusplus
}
#endif

#endif

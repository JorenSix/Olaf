// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
#include "gbr_scale.h"

#include <limits.h>
#include <math.h>

void gbr_parameters_init(Gbr_Parameters *p) {
    p->overlap = 0.7;
    p->max_error = 1e-5;
    p->coef_scale = 1.0;
    p->phase = GBR_PHASE_LOCAL;
    p->lowpass_version = 2;
    p->multirate = 1;
}

/* Floating point modulus with 0 <= r < b, for positive b only.
 * Ports gaborator.h:120-127. */
static double sane_fmod(double a, double b) {
    double m;
    m = fmod(a, b);
    if (m < 0)
        m += b;
    return m;
}

static int integerp(double x) {
    return x == floor(x);
}

static double band_spacing_log2(double bands_per_octave) {
    return 1.0 / bands_per_octave;
}

int gbr_log_fq_scale_init(Gbr_Log_Fq_Scale *s, double bands_per_octave,
                          double ff_min, double ff_ref) {
    double bsl2;
    double tune_down_log2ff;
    double top_band_log2ff;
    double a, b;

    if (!s)
        return 0;
    *s = (Gbr_Log_Fq_Scale){0};

    /* Bound plan sizes and leave room for both overlap margins in a signed
     * sample count. At most 26 octaves and 4096 bands/octave also keep the
     * band and reference indices below INT_MAX for any finite tuning. */
    if (!isfinite(bands_per_octave) || bands_per_octave < 1.0 ||
        bands_per_octave > 4096.0 || !isfinite(ff_min) ||
        ff_min < 32.0 * bands_per_octave / INT_MAX || ff_min >= 0.5 ||
        !isfinite(ff_ref) || ff_ref <= 0.0)
        return 0;

    bsl2 = band_spacing_log2(bands_per_octave);

    s->bands_per_octave = bands_per_octave;
    s->ff_min = ff_min;
    s->ff_ref = ff_ref;

    tune_down_log2ff = sane_fmod(-1 - log2(ff_ref), bsl2);
    top_band_log2ff = -1 - tune_down_log2ff;

    s->n_bandpass_bands_total =
        (int)ceil((top_band_log2ff - log2(ff_min)) / bsl2) + 1;

    s->ffref_gbno =
        (int)rint((top_band_log2ff - log2(ff_ref)) / bsl2);

    a = -bands_per_octave;
    b = a * tune_down_log2ff + a;

    s->log2ff_bandpass_band.a = a;
    s->log2ff_bandpass_band.b = b;
    s->bandpass_band_log2ff = gbr_affine_inverse(s->log2ff_bandpass_band);
    return 1;
}

double gbr_scale_bandpass_band_ff(const Gbr_Log_Fq_Scale *s, double gbno) {
    return exp2(gbr_affine_apply(s->bandpass_band_log2ff, gbno));
}

double gbr_scale_band_spacing_at(const Gbr_Log_Fq_Scale *s, double ff) {
    return ff * log(2) / s->bands_per_octave;
}

int gbr_scale_octaves_repeat(const Gbr_Log_Fq_Scale *s) {
    return integerp(s->bands_per_octave) && s->bands_per_octave >= 6;
}

int gbr_scale_n_bandpass_bands(const Gbr_Log_Fq_Scale *s) {
    return s->n_bandpass_bands_total;
}

// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
#include "gbr_kernel.h"

#include <math.h>

#include "gbr_math.h"

double gbr_gaussian_windowed_lowpass_1(double ff_cutoff, double ff_sd,
                                       double ff) {
    return gbr_gaussian_edge(ff_sd, -ff + ff_cutoff) -
           gbr_gaussian_edge(ff_sd, -ff - ff_cutoff);
}

double gbr_eval_kernel(int dc, double bp_ff, double bp_ffsd, double ff) {
    if (dc)
        return gbr_gaussian_windowed_lowpass_1(bp_ff, bp_ffsd, ff);
    return gbr_norm_gaussian(bp_ffsd, ff - bp_ff);
}

double gbr_eval_dual_kernel(int dc, double bp_ff, double bp_ffsd, double ff,
                            int lowpass_version, double overlap) {
    double gain = 1.0;
    if (lowpass_version == 2 && dc) {
        double avg_bandpass_gain = overlap * sqrt(M_PI);
        gain = avg_bandpass_gain * 0.5;
    }
    return gbr_eval_kernel(dc, bp_ff, bp_ffsd, ff) * gain;
}

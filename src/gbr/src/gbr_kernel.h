// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Leaf-level kernel evaluation for the ANSI C port of Gaborator.
//
// Port of the frequency-domain filter-kernel *evaluation* formulas from
// gaborator/gaborator.h (gaussian_windowed_lowpass_1, eval_kernel,
// eval_dual_kernel). These are pure scalar math; the per-band kernel
// *construction* (band_params, zones, plans, analyzer) is intentionally out of
// scope here. The functions take explicit scalar arguments instead of pointers
// to the not-yet-ported parameters / band_params structs.

#ifndef GBR_KERNEL_H
#define GBR_KERNEL_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Frequency response of a Gaussian-windowed lowpass at frequency ff.
 * -6 dB cutoff at ff_cutoff, Gaussian standard deviation ff_sd.
 */
double gbr_gaussian_windowed_lowpass_1(double ff_cutoff, double ff_sd,
                                       double ff);

/**
 * Analysis filter kernel of a band at frequency ff.
 * @param dc     nonzero for the DC/lowpass band, zero for a bandpass band
 * @param bp_ff   band center fractional frequency (cutoff when dc)
 * @param bp_ffsd band frequency-domain standard deviation
 * @param ff      fractional frequency at which to evaluate the kernel
 */
double gbr_eval_kernel(int dc, double bp_ff, double bp_ffsd, double ff);

/**
 * Synthesis (dual) filter kernel: gbr_eval_kernel times a gain. For
 * lowpass_version == 2 and a DC band the gain is overlap*sqrt(pi)*0.5,
 * otherwise 1.
 */
double gbr_eval_dual_kernel(int dc, double bp_ff, double bp_ffsd, double ff,
                            int lowpass_version, double overlap);

#ifdef __cplusplus
}
#endif

#endif

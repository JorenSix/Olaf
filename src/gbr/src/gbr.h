// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// gbr — public umbrella header for the ANSI C port of Gaborator.
//
// Include this single header to use the whole analysis API; it pulls in every
// public module header in dependency order. Link against libgbr.a (and -lm).
//
// The port is ANALYSIS-ONLY and single precision (float). Synthesis (the C++
// synthesize() path) is intentionally absent — see README.api.md.
//
// Canonical lifecycle:
//
//   Gbr_Parameters params;
//   gbr_parameters_init(&params);
//   Gbr_Log_Fq_Scale scale;
//   gbr_log_fq_scale_init(&scale, bands_per_octave, ff_min, ff_ref);
//
//   Gbr_Analyzer *a = gbr_analyzer_new(&params, &scale);
//   Gbr_Coefs    *c = gbr_coefs_new(a);
//   gbr_analyzer_analyze(a, signal, 0, n_frames, c);
//
//   // read coefficients:
//   gbr_coefs_foreach(c, visitor, user);          // every stored coefficient
//   gbr_coefs_band_magnitudes(c, gbno, i0, i1, out); // one band's |coef| row
//
//   gbr_coefs_destroy(c);
//   gbr_analyzer_destroy(a);
//
// Note: the Gbr_Analyzer and Gbr_Coefs structs are exposed (not opaque) because
// the analyze loop and the renderer read their fields directly. Downstream
// consumers should treat them as read-mostly and use the documented functions
// and accessors above rather than mutating fields.

#ifndef GBR_H
#define GBR_H

#ifdef __cplusplus
extern "C" {
#endif

#include "gbr_config.h"
#include "gbr_math.h"
#include "gbr_vector.h"
#include "gbr_fft.h"
#include "gbr_kernel.h"
#include "gbr_scale.h"
#include "gbr_analyzer.h"
#include "gbr_analyze.h"
#include "gbr_grid.h"
#include "gbr_olaf_fft.h"
#include "gbr_resample.h"

#ifdef __cplusplus
}
#endif

#endif

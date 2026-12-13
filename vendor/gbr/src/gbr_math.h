// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Core scalar math for the ANSI C port of Gaborator.
//
// Port of gaborator/gaussian.h (the Gaussian family) and
// gaborator/affine_transform.h (the ax+b transform). All pure, leaf-level
// math: numbers in, numbers out, no signal or analyzer state. Computed in
// double to match the C++ originals.

#ifndef GBR_MATH_H
#define GBR_MATH_H

#ifdef __cplusplus
extern "C" {
#endif

/** Inverse complementary error function. Accurate to within 1e-6. */
double gbr_erfc_inv(double y);

/** Gaussian with peak = 1: exp(-x^2 / (2 sd^2)). */
double gbr_norm_gaussian(double sd, double x);

/** Gaussian with integral = 1. */
double gbr_gaussian(double sd, double x);

/** Heaviside step convolved with a Gaussian: 0->1 with the 0.5 point at x=0. */
double gbr_gaussian_edge(double sd, double x);

/** Time-domain sd (samples) -> frequency-domain sd (fractional frequency). */
double gbr_sd_t2f(double st_sd);

/** Frequency-domain sd -> time-domain sd (same formula as gbr_sd_t2f). */
double gbr_sd_f2t(double ff_sd);

/** Support needed each side to keep the area within max_error (area criterion). */
double gbr_gaussian_support(double sd, double max_error);

/** Inverse of gbr_gaussian_support: support + max_error -> sd. */
double gbr_gaussian_support_inv(double support, double max_error);

/** Affine transform x -> a*x + b. */
typedef struct {
    double a, b;
} Gbr_Affine;

/** Apply the transform: a*x + b. */
double gbr_affine_apply(Gbr_Affine t, double x);

/** Inverse transform such that inverse(apply(x)) == x. */
Gbr_Affine gbr_affine_inverse(Gbr_Affine t);

/** Identity transform (a=1, b=0). */
Gbr_Affine gbr_affine_identity(void);

/** Composition: the transform x -> a(b(x)). */
Gbr_Affine gbr_affine_compose(Gbr_Affine a, Gbr_Affine b);

#ifdef __cplusplus
}
#endif

#endif

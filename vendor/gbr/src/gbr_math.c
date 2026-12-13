// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
#include "gbr_math.h"

#include <math.h>

double gbr_erfc_inv(double y) {
    if (y > 1)
        return -gbr_erfc_inv(2 - y);
    // Make an initial guess and refine it using the secant method.
    double guess = sqrt(-log(y)) - 0.25;
    double x0 = guess - 0.02;
    double x1 = guess + 0.02;
    double x2 = 0;
    // The loop is only a failsafe; in practice, the break will
    // always execute before the loop reaches the maximum count.
    for (int i = 0; i < 10; i++) {
        double d = erfc(x1) - erfc(x0);
        x2 = x1 - (erfc(x1) - y) * (x1 - x0) / d;
        x0 = x1;
        x1 = x2;
        if (fabs(x1 - x0) < 1e-6)
            break;
    }
    return x2;
}

double gbr_norm_gaussian(double sd, double x) {
    return exp(-(x * x) / (2 * sd * sd));
}

double gbr_gaussian(double sd, double x) {
    double a = 1.0 / (sd * sqrt(2.0 * M_PI));
    return a * gbr_norm_gaussian(sd, x);
}

double gbr_gaussian_edge(double sd, double x) {
    double erf_arg = x / (sd * M_SQRT2);
    if (erf_arg < -7)
        return 0; // error < 5e-23
    if (erf_arg > 7)
        return 1; // error < 5e-23
    return (erf(erf_arg) + 1) * 0.5;
}

double gbr_sd_t2f(double st_sd) {
    return 1.0 / (2.0 * M_PI * st_sd);
}

double gbr_sd_f2t(double ff_sd) {
    return gbr_sd_t2f(ff_sd);
}

double gbr_gaussian_support(double sd, double max_error) {
    return sd * M_SQRT2 * gbr_erfc_inv(max_error);
}

double gbr_gaussian_support_inv(double support, double max_error) {
    return support / (M_SQRT2 * gbr_erfc_inv(max_error));
}

double gbr_affine_apply(Gbr_Affine t, double x) {
    return t.a * x + t.b;
}

Gbr_Affine gbr_affine_inverse(Gbr_Affine t) {
    Gbr_Affine r = {1.0 / t.a, -t.b / t.a};
    return r;
}

Gbr_Affine gbr_affine_identity(void) {
    Gbr_Affine r = {1.0, 0.0};
    return r;
}

Gbr_Affine gbr_affine_compose(Gbr_Affine a, Gbr_Affine b) {
    Gbr_Affine r = {a.a * b.a, a.a * b.b + a.b};
    return r;
}

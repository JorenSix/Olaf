// SPDX-License-Identifier: AGPL-3.0-or-later
// Exercise private frequency passes independently of temporal peak selection.
#include "olaf_log_peaks.c"
#include "olaf_max_filter_perceptual_van_herk.c"
#include "olaf_max_filter_naive.h"

int main(void) {
    float power[512], expected[512], out[512];
    for (int w = 1; w <= 95; w += 2) {
        Olaf_Log_Peaks *s = olaf_log_peaks_new(191, w, 24, 0);
        assert(s);
        for (int trial = 0; trial < 12; ++trial) {
            for (int i = 0; i < 512; ++i)
                power[i] = trial == 0 ? 0 : trial == 1 ? i : trial == 2 ? 512-i : rand()%32;
            olaf_max_filter_naive(power, 191, w, expected);
            assert(filter(s, 0, power));
            assert(!memcmp(expected, s->maxima, 191*sizeof(float)));
            // Sweep all upper cutoffs across the test spectra.
            int count = 10 + (w / 2 * 12 + trial) % 503;
            for (int i = 0; i < 512; ++i) out[i] = -1;
            olaf_max_filter(power, count, out);
            olaf_max_filter_naive(power, count, 103, expected);
            for (int i = 0; i < 512; ++i) {
                if (i < 9 || i >= count) expected[i] = -1;
                else if (i < 82) {
                    expected[i] = 0;
                    for (int j = olaf_max_filter_perceptual_min_idx[i];
                         j < count && j < olaf_max_filter_perceptual_max_idx[i]; ++j)
                        if (power[j] > expected[i]) expected[i] = power[j];
                }
                assert(out[i] == expected[i]);
            }
        }
        power[190] = NAN;
        assert(!filter(s, 0, power));
        power[190] = INFINITY;
        assert(!filter(s, 0, power));
        power[190] = -1;
        assert(!filter(s, 0, power));
        olaf_log_peaks_destroy(s);
    }
}

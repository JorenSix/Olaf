// Olaf: Overly Lightweight Acoustic Fingerprinting
// Copyright (C) 2019-2025  Joren Six

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.

// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

/**
 * @file olaf_max_filter_perceptual_van_herk.c
 *
 * @brief Perceptual max filter with the van Herk/Gil-Werman algorithm, the default implementation.
 */

#include <assert.h>

#include "olaf_max_filter.h"

//these are computed to allow +-1000 cents (almost an octave)
//the first zeros mean that the lower bins are ignored up until about 110Hz
//This assumes also 16kHz sample rate
static const unsigned char olaf_max_filter_perceptual_min_idx[] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 9, 9, 9, 9, 9,
    9, 9, 9, 10, 10, 11, 12, 12, 12, 13, 14, 14, 14, 15,
    15, 16, 16, 17, 17, 18, 19, 19, 19, 21, 21, 22, 22, 23,
    23, 25, 25, 25, 26, 26, 26, 27, 27, 27, 29, 29, 29, 31,
    31, 31, 33, 33, 33, 35, 35, 35, 35, 37, 37, 37, 37, 39,
    39, 39, 39, 41, 41, 41, 41, 43, 43, 43, 43, 43
};
static const unsigned char olaf_max_filter_perceptual_max_idx[] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 18, 19, 22, 23,
    26, 27, 29, 31, 33, 35, 37, 37, 39, 41, 43, 43, 47, 51,
    51, 53, 53, 55, 55, 59, 63, 63, 63, 67, 67, 71, 71, 75,
    75, 79, 79, 79, 83, 83, 83, 87, 87, 87, 95, 95, 95, 99,
    99, 99, 103, 103, 103, 111, 111, 111, 111, 119, 119, 119, 119, 127,
    127, 127, 127, 135, 135, 135, 135, 143, 143, 143, 143, 143
};

// Fixed workspace on the stack, including on 32-bit embedded builds.
enum { width = 103 };

static size_t olaf_max_filter_min(size_t a, size_t b){
    if(a<b)
        return a;
    return b;
}

static float olaf_max_filter_max(float a, float b){
    if(a>b)
        return a;
    return b;
}


//https://github.com/lemire/runningmaxmin/blob/master/runningmaxmin.h#L80
//This is made available under LGPL.
static void olaf_max_filter_van_herk_gil_werman(const float * array, size_t array_size, float * maxvalues){
        float R[width];
        float S[width];
    
        for (size_t j = 0; j < array_size - width + 1; j += width) {
            size_t Rpos = olaf_max_filter_min(j + width - 1, (array_size - 1));
            R[0] = array[Rpos];
            for (size_t i = Rpos - 1; i + 1 > j; i -= 1)
                R[Rpos - i] = olaf_max_filter_max(R[Rpos - i - 1], array[i]);
            S[0] = array[Rpos];
            
            size_t m1 = olaf_max_filter_min(j + 2 * width - 1, array_size);
            for (size_t i = Rpos + 1; i < m1; ++i) {
                S[i - Rpos] = olaf_max_filter_max(S[i - Rpos - 1], array[i]);
            }
            for (size_t i = 0; i < m1 - Rpos; i += 1)
                maxvalues[j + i] = olaf_max_filter_max(S[i], R[(Rpos - j + 1) - i - 1]);
        }
}


void olaf_max_filter(const float *array, size_t count, float *maxvalues){
    assert(count >= 10 && count <= 512);
    const size_t transition = 82, radius = width / 2;
    const size_t stop = olaf_max_filter_min(count, transition);

    // Both table bounds are nondecreasing. Keep the earliest winner until
    // it leaves the window, then rescan the remaining candidates.
    size_t best = 0, end = 0;
    for (size_t f = 9; f < stop; ++f) {
        size_t lo = olaf_max_filter_perceptual_min_idx[f];
        size_t hi = olaf_max_filter_min(count, olaf_max_filter_perceptual_max_idx[f]);
        if (best < lo) {
            best = lo;
            end = lo + 1;
        }
        for (; end < hi; ++end)
            if (array[end] > array[best]) best = end;
        maxvalues[f] = array[best];
    }
    if (count <= transition) return;

    // Output 82 is centered on inputs 31..133. Only pass complete windows.
    const size_t start = transition - radius;
    if (count - start >= width)
        olaf_max_filter_van_herk_gil_werman(array + start, count - start, maxvalues + transition);

    // Every remaining center shares the same right edge. Grow one suffix
    // maximum backwards, even when there was no complete window.
    float peak = array[count - 1];
    size_t left = count - 1;
    for (size_t f = count; f > transition && f > count - radius;) {
        --f;
        while (left > f - radius) {
            --left;
            if (array[left] > peak) peak = array[left];
        }
        maxvalues[f] = peak;
    }
}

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
 * @file olaf_max_filter.h
 *
 * @brief Max filter interface to experiment with differen max filter implementations.
 *
 */

#ifndef OLAF_MAX_FILTER
#define OLAF_MAX_FILTER

#include <stddef.h>

/** Compute FFT neighborhood maxima for bins [9, count).
 * @param array Nonnegative magnitudes, disjoint from maxvalues.
 * @param count Number of active bins including DC (10 through 512).
 * @param maxvalues Output buffer of at least count floats. Bins below 9 are untouched.
 */
void olaf_max_filter(const float *array, size_t count, float *maxvalues);

#endif

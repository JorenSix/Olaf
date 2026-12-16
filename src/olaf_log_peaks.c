// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_log_peaks.c
 *
 * @brief Detects local power maxima on a logarithmic frequency axis.
 */

#include "olaf_log_peaks.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { DIRECT_RADIUS = 16 };

/** Per-stream peak detector state on a logarithmic frequency axis. */
/** @cond INTERNAL */
struct Olaf_Log_Peaks {
    size_t bins, radius, length, before, after;
    int64_t *indices;
    size_t *deque;
    float *power, *maxima;
    float threshold;
    size_t first, pending, past;
    bool closed;
};
/** @endcond */

void olaf_log_peaks_destroy(Olaf_Log_Peaks *s) {
    if (!s) return;
    free(s->indices);
    free(s->deque);
    free(s->power);
    free(s->maxima);
    free(s);
}

Olaf_Log_Peaks *olaf_log_peaks_new(size_t bins, int width, int time, float threshold) {
    if (!bins || bins > INT_MAX || width <= 0 || !(width & 1) || (size_t)width > bins ||
        time < 2 || !isfinite(threshold) || threshold < 0 ||
        bins > SIZE_MAX / sizeof(float) / (size_t)time) return NULL;
    Olaf_Log_Peaks *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->bins = bins;
    s->radius = (size_t)width / 2;
    s->length = (size_t)time;
    s->before = s->length / 2;
    s->after = s->length - 1 - s->before;
    s->threshold = threshold;
    s->indices = calloc(s->length, sizeof(int64_t));
    if (s->radius > DIRECT_RADIUS) s->deque = calloc(bins, sizeof(size_t));
    s->power = calloc(s->length * bins, sizeof(float));
    s->maxima = calloc(s->length * bins, sizeof(float));
    if (!s->indices || (s->radius > DIRECT_RADIUS && !s->deque) || !s->power || !s->maxima) {
        olaf_log_peaks_destroy(s);
        return NULL;
    }
    return s;
}

/* Use contiguous passes for small windows and a monotone queue for wide ones. */
static bool filter(Olaf_Log_Peaks *s, size_t row, const float *power) {
    if (s->radius <= DIRECT_RADIUS) {
        const size_t n = s->bins;
        float *restrict out = s->maxima + row * n;
        for (size_t i = 0; i < n; ++i)
            if (!isfinite(power[i]) || power[i] < 0) return false;
        memcpy(out, power, n * sizeof(float));
        // Each offset is an independent contiguous pass over the existing row.
        for (size_t k = 1; k <= s->radius; ++k) {
            for (size_t i = k; i < n; ++i)
                out[i] = out[i] < power[i-k] ? power[i-k] : out[i];
            for (size_t i = 0; i < n-k; ++i)
                out[i] = out[i] < power[i+k] ? power[i+k] : out[i];
        }
        return true;
    }
    size_t head = 0, tail = 0, right = 0;
    for (size_t i = 0; i < s->bins; ++i) {
        while (head < tail && s->deque[head] + s->radius < i) ++head;
        while (right < s->bins && right <= i + s->radius) {
            if (!isfinite(power[right]) || power[right] < 0) return false;
            while (head < tail && power[s->deque[tail-1]] < power[right]) --tail;
            s->deque[tail++] = right++;
        }
        s->maxima[row*s->bins+i] = power[s->deque[head]];
    }
    return true;
}

/* Break ties by earliest frame then lowest bin. Suppressing a candidate
 * that has an earlier equal neighbour also suppresses plateaus spanning
 * more than one ring revolution. Require contrast even at truncated edges. */
static bool is_peak(const Olaf_Log_Peaks *s, size_t bin, float value) {
    size_t lo = bin < s->radius ? 0 : bin - s->radius;
    size_t hi = bin + s->radius < s->bins ? bin + s->radius : s->bins - 1;
    bool contrast = false;
    for (size_t k = 0; k < s->past + s->pending; ++k) {
        size_t offset = ((s->first + k) % s->length) * s->bins;
        float max = s->maxima[offset + bin];
        if (max > value || (max == value && k < s->past)) return false;
        if (max < value) contrast = true;
        if (k == s->past || !contrast) {
            for (size_t i = lo; i <= hi; ++i) {
                float x = s->power[offset+i];
                if (k == s->past && i < bin && x == value) return false;
                if (x < value) contrast = true;
            }
        }
    }
    return contrast;
}

static bool emit(Olaf_Log_Peaks *s, Olaf_Peak_Callback cb, void *ctx) {
    size_t center = (s->first + s->past) % s->length;
    for (size_t i = 0; i < s->bins; ++i) {
        size_t pos = center*s->bins+i;
        float value = s->power[pos];
        if (value > s->threshold && s->maxima[pos] == value && is_peak(s, i, value)) {
            if (!cb(ctx, s->indices[center], (int)i, value)) {
                s->closed = true;
                return false;
            }
        }
    }
    --s->pending;
    if (s->past < s->before) ++s->past;
    else s->first = (s->first + 1) % s->length;
    return true;
}

bool olaf_log_peaks_feed(Olaf_Log_Peaks *s, const Olaf_Spectral_Frame *f,
                         Olaf_Peak_Callback cb, void *ctx) {
    if (!s || s->closed || !cb || !f || !f->power || f->bin_count != s->bins) return false;
    size_t row = (s->first + s->past + s->pending) % s->length;
    if (!filter(s, row, f->power)) return false;
    memcpy(s->power + row*s->bins, f->power, s->bins * sizeof(float));
    s->indices[row] = f->frame_index;
    ++s->pending;
    return s->pending <= s->after || emit(s, cb, ctx);
}

bool olaf_log_peaks_flush(Olaf_Log_Peaks *s, Olaf_Peak_Callback cb, void *ctx) {
    if (!s || !cb) return false;
    if (s->closed) return s->pending == 0;
    s->closed = true;
    while (s->pending) if (!emit(s, cb, ctx)) return false;
    return true;
}

// SPDX-License-Identifier: AGPL-3.0-or-later
/** @file olaf_features.c
 * @brief Pull FFT features from finite spans or a live frame producer.
 */
#include "olaf_features_storage.h"
#include <assert.h>
#ifndef __cplusplus
#include <stdalign.h>
#endif
#include "olaf_config_internal.h"

#ifdef ARDUINO_ARCH_ESP32
static_assert(sizeof(Olaf_Feature_Stream) <= 30 * 1024, "FFT storage exceeds ESP32 budget");
#else
static_assert(sizeof(Olaf_Feature_Stream) <= 56 * 1024, "FFT storage exceeds host budget");
#endif

// All variable-length regions have four-byte alignment and stride.
static_assert(alignof(float) == 4 && alignof(struct eventpoint) == 4 &&
               alignof(struct fingerprint) == 4, "check FFT workspace alignment");

static bool reserve(size_t *bytes, size_t count, size_t stride){
    if (count > (SIZE_MAX - *bytes) / stride) return false;
    *bytes += count * stride;
    return true;
}

size_t olaf_features_bytes(const Olaf_Config *c){
    size_t bytes = sizeof(Olaf_Features);
    if (olaf_config_ep_error(c) || olaf_config_fp_error(c) ||
        !reserve(&bytes, c->filterSizeTime, (OLAF_BINS + 1) * sizeof(float) + OLAF_MASK_BYTES) ||
        !reserve(&bytes, c->maxEventPoints, 2 * sizeof(struct eventpoint)) ||
        !reserve(&bytes, c->maxFingerprints, sizeof(struct fingerprint))) return 0;
    return bytes;
}

Olaf_Features *olaf_features_bind(void *memory, size_t bytes, const Olaf_Config *c,
                                 Olaf_Feature_Reader *reader){
    size_t need = olaf_features_bytes(c);
    if (!need || bytes < need || !memory || !reader ||
        (uintptr_t)memory % alignof(Olaf_Features)) return NULL;
    Olaf_Features *s = (Olaf_Features *)memory;
    size_t rows = c->filterSizeTime;
    s->ep.config = s->fp.config = c;
    s->ep.maxes = (float *)(s + 1);
    s->ep.time_slice = s->ep.maxes + rows * OLAF_BINS;
    s->ep.masks = (unsigned char *)(s->ep.time_slice + rows);
    s->ep.eventPoints.eventPoints = (struct eventpoint *)(s->ep.masks + rows * OLAF_MASK_BYTES);
    s->snapshot = s->ep.eventPoints.eventPoints + c->maxEventPoints;
    s->fp.fingerprints.fingerprints = (struct fingerprint *)(s->snapshot + c->maxEventPoints);
    olaf_features_reset(s, reader);
    return s;
}

Olaf_Features *olaf_features_init(Olaf_Feature_Stream *storage, const Olaf_Config *c,
                                 Olaf_Feature_Reader *reader){
    if (!storage || !reader || !olaf_features_bytes(c) || c->filterSizeTime > OLAF_ROWS ||
        c->maxEventPoints > OLAF_POINTS || c->maxFingerprints > OLAF_PRINTS) return NULL;
    Olaf_Features *s = &storage->state;
    s->ep.config = s->fp.config = c;
    s->ep.maxes = storage->maxima;
    s->ep.time_slice = storage->slice;
    s->ep.masks = storage->masks;
    s->ep.eventPoints.eventPoints = storage->points;
    s->snapshot = storage->snapshot;
    s->fp.fingerprints.fingerprints = storage->prints;
    olaf_features_reset(s, reader);
    return s;
}

void olaf_features_reset(Olaf_Features *s, Olaf_Feature_Reader *reader){
    s->reader = reader;
    s->status = reader ? OLAF_NEED_INPUT : OLAF_ERROR;
    s->totals = (Olaf_Feature_Totals){0};
    // Every history slot is overwritten before the first center is read.
    s->ep.head = s->ep.filled = s->ep.eventPoints.eventPointIndex = 0;
    s->ep.overflows = 0;
    memset(s->ep.latest, 0, sizeof(s->ep.latest));
    s->fp.triplet_limit = reader && reader->query ? 4 : 2;
    s->fp.fingerprints.fingerprintIndex = 0;
    s->fp.total_fp_extracted = s->fp.overflows = 0;
    s->fp.verbose = s->fp.warn = false;
}

static void combine(Olaf_Features *s, Olaf_Feature_Batch *batch, int frame){
    s->fp.fingerprints.fingerprintIndex = 0;
    struct extracted_fingerprints *out = olaf_fp_extractor_extract(&s->fp, &s->ep.eventPoints, frame);
    batch->fingerprints = out->fingerprints;
    batch->fingerprint_count = out->fingerprintIndex;
    s->totals.fingerprints = s->fp.total_fp_extracted;
    s->totals.fingerprint_overflows = s->fp.overflows;
}

Olaf_Status olaf_features_next(Olaf_Features *s, Olaf_Feature_Batch *batch){
    if (!s || !batch) return OLAF_ERROR;
    *batch = (Olaf_Feature_Batch){0};
    if (s->status == OLAF_EOF || s->status == OLAF_ERROR) return s->status;
    Olaf_Feature_Reader *r = s->reader;
    struct extracted_event_points *points = &s->ep.eventPoints;
    if (r->failed || (r->count && !r->frames)) return s->status = OLAF_ERROR;
    while (r->count) {
        if (s->totals.frames == INT_MAX) return s->status = OLAF_ERROR;
        int frame = (int)s->totals.frames++;
        int previous = points->eventPointIndex;
        if (r->power) olaf_ep_extractor_extract_power(&s->ep, r->frames, frame);
        else olaf_ep_extractor_extract(&s->ep, (float *)r->frames, frame);
        r->frames += r->power ? OLAF_BINS : 2 * OLAF_BINS;
        --r->count;

        int count = points->eventPointIndex;
        batch->peak_count = count - previous;
        s->totals.peaks += batch->peak_count;
        s->totals.peak_overflows = s->ep.overflows;
        if (count > s->ep.config->eventPointThreshold) {
            // Combination updates usage counts and removes expired points.
            memcpy(s->snapshot, points->eventPoints, count * sizeof(*s->snapshot));
            batch->combination = s->snapshot;
            batch->combination_count = count;
            batch->peaks = s->snapshot + previous;
            combine(s, batch, frame);
            return OLAF_READY;
        }
        if (batch->peak_count) {
            batch->peaks = points->eventPoints + previous;
            return OLAF_READY;
        }
    }
    if (!r->closed) return OLAF_NEED_INPUT;
    s->status = OLAF_EOF;
    if (!points->eventPointIndex) return OLAF_EOF;
    // One last combination at the next input tick. Never pad the peak window.
    combine(s, batch, (int)s->totals.frames);
    return batch->fingerprint_count ? OLAF_READY : OLAF_EOF;
}

const float *olaf_features_magnitudes(const Olaf_Features *s){ return s->ep.latest; }
const Olaf_Feature_Totals *olaf_features_totals(const Olaf_Features *s){ return &s->totals; }

struct extracted_fingerprints olaf_features_view(const Olaf_Feature_Batch *batch){
    return (struct extracted_fingerprints){(struct fingerprint *)batch->fingerprints, batch->fingerprint_count};
}

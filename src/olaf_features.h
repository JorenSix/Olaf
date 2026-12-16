// SPDX-License-Identifier: AGPL-3.0-or-later
/** @file olaf_features.h
 * @brief Allocation-free streaming FFT features. Include olaf_features_storage.h
 * for the complete static storage type.
 */
#ifndef OLAF_FEATURES_H
#define OLAF_FEATURES_H
#include "olaf_fp_extractor.h"

/** @struct Olaf_Features
 * @brief Handle into caller-owned storage.
 * @see olaf_features_bind, olaf_features_init
 */
/** @typedef Olaf_Features
 *  Caller-owned state initialized by @ref olaf_features_bind.
 */
typedef struct Olaf_Features Olaf_Features;
/** Fixed workspace for the embedded settings. */
typedef struct Olaf_Feature_Stream Olaf_Feature_Stream;

/** A borrowed contiguous span. Refill after NEED_INPUT. Each frame has 1024
 * packed FFT floats or 512 already scaled magnitudes (power=true).
 * Set closed with the last span, including an empty one. Keep query fixed. */
typedef struct {
    const float *frames; /**< Cursor advanced by olaf_features_next. */
    size_t count; /**< Remaining frames. */
    bool power; /**< Frames contain scaled magnitudes instead of packed FFT data. */
    bool closed; /**< No more frames follow this span. */
    bool failed; /**< Report an input error and discard pending output. */
    bool query; /**< Keep the four best triplets per anchor instead of two. */
} Olaf_Feature_Reader;

/** Output spans expire on the next pull or reset. Peaks are newly detected,
 * before combination. A final fingerprint batch can have no new peaks. */
typedef struct {
    const Olaf_Event_Point *peaks; /**< Newly detected peaks in bin order. */
    size_t peak_count; /**< Number of new peaks. */
    const Olaf_Fingerprint *fingerprints; /**< One logical batch for storage or matching. */
    size_t fingerprint_count; /**< Number of available fingerprints. */
    /** Pre-combination snapshot for the Python event-list compatibility API. */
    const Olaf_Event_Point *combination;
    size_t combination_count; /**< Number of points in the snapshot. */
} Olaf_Feature_Batch;

/** Terminal errors and EOF are sticky until reset. */
typedef enum { OLAF_READY, OLAF_NEED_INPUT, OLAF_EOF, OLAF_ERROR } Olaf_Status;

/** Per-recording totals. Fingerprint overflow counts capacity hits, excluding
 * ordinary top-K ranking decisions. */
typedef struct {
    size_t frames; /**< Consumed frames, including silence. */
    size_t peaks; /**< Peaks accepted into the pending list. */
    size_t fingerprints; /**< Fingerprints emitted so far. */
    size_t peak_overflows; /**< Peaks rejected for lack of space. */
    size_t fingerprint_overflows; /**< Batch capacity hits during combination. */
} Olaf_Feature_Totals;

/** Exact aligned allocation size, or zero for invalid/overflowing settings. */
size_t olaf_features_bytes(const Olaf_Config *config);
/** Bind malloc-aligned untyped storage. The caller owns and frees it.
 * Configuration and reader must outlive the stream. Do not copy a live stream. */
Olaf_Features *olaf_features_bind(void *memory, size_t bytes, const Olaf_Config *config,
                                 Olaf_Feature_Reader *reader);
/** Bind static storage. Returns NULL if any setting exceeds its capacity. */
Olaf_Features *olaf_features_init(Olaf_Feature_Stream *storage, const Olaf_Config *config,
                                 Olaf_Feature_Reader *reader);
/** Discard pending data and totals. Supply a fresh reader for the next recording. */
void olaf_features_reset(Olaf_Features *stream, Olaf_Feature_Reader *reader);
/** Pull until new peaks, a combination pass or a reader status is available. */
Olaf_Status olaf_features_next(Olaf_Features *stream, Olaf_Feature_Batch *batch);
/** Most recent input magnitudes, valid until the next pull or reset. */
const float *olaf_features_magnitudes(const Olaf_Features *stream);
/** Borrow the current counters. */
const Olaf_Feature_Totals *olaf_features_totals(const Olaf_Features *stream);
/** Non-owning cursor for old matchers and writers that clear their input count. */
Olaf_Fingerprints olaf_features_view(const Olaf_Feature_Batch *batch);
#endif

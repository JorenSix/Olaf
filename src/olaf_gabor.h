// SPDX-License-Identifier: AGPL-3.0-or-later
/**
 * @file olaf_gabor.h
 * @brief Run the desktop Gabor pipeline on a file or live PCM stream.
 */
#ifndef OLAF_GABOR_H
#define OLAF_GABOR_H
#include <stdio.h>
#include "olaf_geometry.h"
#include "olaf_runner.h"

/** Gabor settings that complement the common Olaf_Config. */
typedef struct {
    int strategy;             /**< Fingerprint layout from Olaf_Geometry_Strategy. */
    int bands;                /**< Frequency bands per octave. */
    int low;                  /**< Minimum band center in Hz. */
    int high;                 /**< Maximum band center in Hz. */
    int reference;            /**< Tuning frequency in Hz. */
    double threshold;         /**< Minimum robust match score. */
    bool candidates;          /**< Return candidates before acceptance filtering. */
    enum Olaf_Lookup lookup;  /**< Invariant search policy. Zero selects broad lookup. */
    int index_triplets;       /**< Invariant combinations per anchor. Zero preserves five. */
    int query_triplets;       /**< Query-only combination limit. Zero preserves five. */
} Olaf_Gabor_Config;

/** Per-run extraction measurements. */
typedef struct {
    double duration;     /**< Input audio duration in seconds. */
    double cpu;          /**< Process CPU seconds through fingerprint extraction. */
    size_t fingerprints; /**< Number of emitted fingerprints. */
} Olaf_Gabor_Stats;

/** Receive a result and path borrowed for this call. Multiply hops by seconds_per_frame. */
typedef void (*Olaf_Gabor_Callback)(const struct Olaf_Alignment_Result *, const char *, double seconds_per_frame);

/** @return True when Gabor processing was enabled at build time. */
bool olaf_gabor_available(void);

/**
 * Process mono float PCM in the requested runner mode. A NULL path reads stdin.
 * Cache mode borrows both output files. Other modes borrow a database handle.
 * Query mode requires a callback. The caller supplies the statistics buffer.
 * @return False on failure. Abort any open write transaction in that case.
 */
bool olaf_gabor_run(const Olaf_Gabor_Config *, const Olaf_Config *, int mode,
                    const char *path, const char *id, Olaf_DB *, FILE *cache, FILE *meta,
                    Olaf_Gabor_Callback, Olaf_Gabor_Stats *);
#endif

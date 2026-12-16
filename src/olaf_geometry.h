// SPDX-License-Identifier: AGPL-3.0-or-later
/**
 * @file olaf_geometry.h
 * @brief Combine log-frequency peaks and align matching fingerprints.
 */
#ifndef OLAF_GEOMETRY_H
#define OLAF_GEOMETRY_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "olaf_db.h"

/** Fingerprint layout used by both extraction and lookup. */
enum Olaf_Geometry_Strategy {
    OLAF_GEOMETRY_PAIR = 2,
    OLAF_GEOMETRY_TRIPLET = 3,
    OLAF_GEOMETRY_INVARIANT = 4
};

/** Query-only range policy for invariant triplets. */
enum Olaf_Lookup {
    OLAF_LOOKUP_BROAD,          /**< Scan neighboring shapes across all anchor bands. */
    OLAF_LOOKUP_ANCHOR_WINDOW,  /**< Split those ranges by ratio and restrict pitch. */
    OLAF_LOOKUP_EXACT_GEOMETRY, /**< Match both frequency differences and the time ratio. */
    OLAF_LOOKUP_RATIO_WINDOW,   /**< Allow one adjacent time-ratio step in either direction. */
    OLAF_LOOKUP_ADAPTIVE,       /**< Expand sparse time-ratio searches to adjacent shapes. */
    OLAF_LOOKUP_BOUNDED         /**< Retry saturated shapes with exact span bounds, at most 21 probes. */
};

/** @struct Olaf_Geometry
 * @brief Pending peaks and combinations for a single recording.
 * @see olaf_geometry_new, olaf_geometry_destroy
 */
/** @typedef Olaf_Geometry
 *  Handle returned by @ref olaf_geometry_new.
 */
typedef struct Olaf_Geometry Olaf_Geometry;

/** Receive a packed key and its anchor hop. Return false to stop extraction. */
typedef bool (*Olaf_Geometry_Emit)(void *, uint64_t key, uint32_t frame);

/** Create an extractor. The synchronous callback borrows ctx until destruction. */
Olaf_Geometry *olaf_geometry_new(int strategy, int bands_per_octave,
                                Olaf_Geometry_Emit emit, void *ctx);

/** Construct invariant hashes with a profile-specific limit of 1–10 per anchor. */
Olaf_Geometry *olaf_geometry_invariant_new(int bands_per_octave, int fanout,
                                          Olaf_Geometry_Emit emit, void *ctx);

/** Query invariant triplets on the index grid, retaining 1–10 per anchor.
 * Index fanout is set separately by olaf_geometry_invariant_new(). */
Olaf_Geometry *olaf_geometry_query_new(int bands_per_octave, int fanout,
                                      Olaf_Geometry_Emit emit, void *ctx);

#ifdef OLAF_INSPECTOR
/** Original coordinates of an emitted fingerprint, before hash quantization. */
struct Olaf_Geometry_Point {
    uint32_t frame;
    int bin;
};

typedef void (*Olaf_Geometry_Points)(void *ctx, uint64_t key,
                                     const struct Olaf_Geometry_Point *points, size_t count);

/** Also report each emitted key with its exact members. The point array is borrowed. */
void olaf_geometry_observe(Olaf_Geometry *geometry, Olaf_Geometry_Points callback);

#endif

/** Add peaks in nondecreasing hop order. Bin zero is the lowest band. */
bool olaf_geometry_peak(void *, int64_t frame, int bin, float power);

/** Emit remaining combinations once at EOF. Returns false on callback failure. */
bool olaf_geometry_flush(Olaf_Geometry *);

/** Release pending peaks without emitting them. */
void olaf_geometry_destroy(Olaf_Geometry *);

/** Three peaks in increasing time order, relative to the first peak A. */
struct Olaf_Triplet {
    int a;      /**< Anchor frequency bin, 0 to 511. */
    int b;      /**< Middle peak frequency bin, 0 to 511. */
    int c;      /**< Final peak frequency bin, 0 to 511. */
    int middle; /**< Hops from A to B, approximate after decoding. */
    int span;   /**< Hops from A to C. */
};

/**
 * Pack relative frequency differences and quantized middle/span above the
 * anchor band and span. The high fields can be searched without fixing the
 * absolute pitch or duration. Requires 0 < middle < span <= 1023.
 * @return False on overflow or invalid order.
 */
bool olaf_triplet_encode(const struct Olaf_Triplet *, uint64_t *key);

/** Reconstruct a triplet. Returns false for reserved bits or impossible geometry. */
bool olaf_triplet_decode(uint64_t key, struct Olaf_Triplet *);

/** @struct Olaf_Alignment
 * @brief Bounded candidate history for one query stream.
 * @see olaf_alignment_new, olaf_alignment_destroy
 */
/** @typedef Olaf_Alignment
 *  Handle returned by @ref olaf_alignment_new.
 */
typedef struct Olaf_Alignment Olaf_Alignment;

/**
 * Best alignment of a query with one reference recording.
 *
 * Reference hop = time_factor times query hop plus offset.
 * Faster query playback gives a time factor greater than one. The pitch
 * factor changes independently when the query pitch is shifted.
 */
struct Olaf_Alignment_Result {
    uint32_t id;                      /**< Reference identifier. */
    uint32_t count;                   /**< Distinct supporting query anchor frames. */
    uint32_t query_start;             /**< First supporting query hop. */
    uint32_t query_stop;              /**< Last supporting query hop. */
    double time_factor;               /**< Reference hops per query hop. */
    double pitch_factor;              /**< Query frequency divided by reference frequency. */
    double offset;                    /**< Reference hop corresponding to query time zero. */
    double coverage;                  /**< Fraction of the query anchor span covered by inliers. */
    double score;                     /**< Ranking statistic before acceptance filtering. */
    bool ambiguous;                   /**< A separate position on the same recording has comparable support. */
    double alternative_offset;        /**< Alternative reference hop at query zero, valid when ambiguous. */
    double alternative_score;         /**< Alternative alignment score, valid when ambiguous. */
};

/** Cumulative retrieval counters for one alignment. */
struct Olaf_Alignment_Stats {
    uint64_t scans;             /**< Ordered database range searches. */
    uint64_t hits;              /**< Occurrences from accepted ranges before context checks. */
    uint64_t suppressed_ranges; /**< Entire ranges skipped because they exceeded capacity. */
    uint64_t dropped_hits;      /**< Votes removed under history capacity pressure. */
};

/**
 * @param db Borrowed database snapshot that must outlive the alignment.
 * @param strategy Fingerprint layout used to build the index.
 * @param bands_per_octave Resolution of the indexed log-frequency axis.
 * @param search_range Time-field radius for conventional hashes, in hops.
 * @return A new matcher or NULL on invalid input or allocation failure.
 */
Olaf_Alignment *olaf_alignment_new(Olaf_DB *db, int strategy, int bands_per_octave, int search_range);

/** Choose a lookup policy before adding the first invariant triplet. */
bool olaf_alignment_set_lookup(Olaf_Alignment *alignment, enum Olaf_Lookup lookup);

/** Restrict each ratio cell by anchor frequency. Call before the first invariant key. */
bool olaf_alignment_use_anchor_window(Olaf_Alignment *alignment);

/** Search one geometry cell with bounded pitch context. Select before the first invariant key. */
bool olaf_alignment_use_exact_geometry(Olaf_Alignment *alignment);

/** Add an anchor in hop order. May be passed directly as an Olaf_Geometry_Emit callback. */
bool olaf_alignment_add(void *alignment, uint64_t key, uint32_t frame);

/** @return Number of ranked results written to out, at most cap, or SIZE_MAX on allocation failure. */
size_t olaf_alignment_results(Olaf_Alignment *, struct Olaf_Alignment_Result *out, size_t cap);

/**
 * Rank results and check for repeated passages with the configured hop duration
 * and minimum distinct anchors per alignment. The primary ranking is unchanged.
 * olaf_alignment_results() uses 8 ms and six anchors.
 */
size_t olaf_alignment_results_timed(Olaf_Alignment *, struct Olaf_Alignment_Result *out,
                                    size_t cap, double seconds_per_hop, uint32_t min_support);

/** Return a copy of the current retrieval counters. */
struct Olaf_Alignment_Stats olaf_alignment_stats(const Olaf_Alignment *);

#ifdef OLAF_INSPECTOR
typedef void (*Olaf_Alignment_Evidence)(void *ctx, uint32_t query_fingerprint,
                                        uint64_t reference_key, uint32_t reference_frame);

/** Add a key and retain its input ID for later inspection. */
bool olaf_alignment_add_traced(Olaf_Alignment *alignment, uint64_t key, uint32_t frame,
                               uint32_t query_fingerprint);

/** Replay selected inliers for the primary fit, before adding further keys. */
bool olaf_alignment_evidence(const Olaf_Alignment *alignment,
                             const struct Olaf_Alignment_Result *result,
                             Olaf_Alignment_Evidence emit, void *ctx);
#endif

/** Release the matcher. The caller retains the database. */
void olaf_alignment_destroy(Olaf_Alignment *);

#endif

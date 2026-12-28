// SPDX-License-Identifier: AGPL-3.0-or-later
/**
 * @file olaf_sven_search.h
 * @brief Find a sequence of Sven vectors in an index.
 *
 * The first step looks up single codes in the closest cells and votes on recordings and
 * offsets. The second slides the whole query along the best candidates, for a range of
 * playback speeds. The workspace has a fixed size and is owned by the caller.
 */
#ifndef OLAF_SVEN_SEARCH_H
#define OLAF_SVEN_SEARCH_H

#include "olaf_sven_index.h"

enum {
    OLAF_SVEN_CENTERS = 65536, /**< Cells in an index. */
    OLAF_SVEN_PITCHES = 7, /**< Largest number of pitch variants of a query. */
    OLAF_SVEN_STEPS = 160, /**< Most query vectors per pitch, eight per second. */
    OLAF_SVEN_STRIDE = 4, /**< Query steps between two stored codes. */
    OLAF_SVEN_PROBES = 128, /**< Cells to open for each looked up query code. */
    OLAF_SVEN_NEIGHBORS = 200, /**< Closest entries that vote for each query code. */
    OLAF_SVEN_SHORTLIST = 50, /**< Recordings that reach the second step. */
    OLAF_SVEN_VOTES = 1 << 18 /**< Slots for votes, a power of two. */
};

/** A recording that resembles the query. */
typedef struct {
    uint32_t id; /**< Recording identifier. */
    float similarity; /**< Average cosine similarity of the aligned codes. */
    float score; /**< Similarity above unrelated recordings, scaled by query length. */
    float offset; /**< Time in the recording where the query starts, in seconds. */
    float time_factor; /**< Seconds of the recording per second of the query. */
    int pitch; /**< Pitch variant with the best match. */
} Olaf_Sven_Match;

/** A value with a rank, kept in a heap with the lowest rank first. */
typedef struct {
    int32_t rank; /**< Larger is better. */
    uint32_t item; /**< Cell or code number. */
} Olaf_Sven_Ranked;

/** Votes for one recording, pitch variant and offset of about a second. */
typedef struct {
    uint32_t first; /**< First code number of the recording. */
    int16_t second; /**< Offset in seconds. */
    int16_t pitch; /**< Pitch variant plus one, or zero for a free slot. */
    float score; /**< Sum of the similarities that voted. */
} Olaf_Sven_Vote;

/** Workspace for one search at a time. Treat the members as private. */
typedef struct {
    const int8_t *centers; /**< Borrowed cell centers. */
    Olaf_Sven_Query queries[OLAF_SVEN_PITCHES][OLAF_SVEN_STEPS]; /**< Prepared query vectors. */
    int32_t sums[OLAF_SVEN_CENTERS]; /**< Comparisons with cells or entries. */
    Olaf_Sven_Ranked cells[OLAF_SVEN_PROBES]; /**< Closest cells. */
    Olaf_Sven_Ranked entries[OLAF_SVEN_NEIGHBORS]; /**< Closest entries. */
    size_t cell_count; /**< Used items in cells. */
    size_t entry_count; /**< Used items in entries. */
    const Olaf_Sven_Query *query; /**< Query code being looked up. */
    Olaf_Sven_Vote votes[OLAF_SVEN_VOTES]; /**< Hash table of votes. */
    Olaf_Sven_Vote shortlist[OLAF_SVEN_SHORTLIST]; /**< Best vote of each candidate. */
    size_t candidates; /**< Used items in shortlist. */
    Olaf_Sven_Match matches[OLAF_SVEN_SHORTLIST]; /**< Aligned candidates. */
} Olaf_Sven_Search;

/**
 * Prepare a workspace.
 * @param centers OLAF_SVEN_CENTERS vectors of OLAF_SVEN_DIMENSIONS bytes that outlive the
 * workspace. An index only works with the centers it was made with.
 */
void olaf_sven_search_init(Olaf_Sven_Search *search, const int8_t *centers);

/** @return Cell for storing a rotated vector of unit length. */
uint16_t olaf_sven_search_cell(Olaf_Sven_Search *search, const float *vector);

/**
 * Set one query vector. Steps are an eighth of a second apart.
 * @param pitch Pitch variant, below OLAF_SVEN_PITCHES.
 * @param step Position in the query, below OLAF_SVEN_STEPS.
 * @param vector Rotated vector of unit length.
 */
void olaf_sven_search_set(Olaf_Sven_Search *search, int pitch, int step, const float *vector);

/**
 * Search an index for the query.
 * @param pitches Number of pitch variants that were set.
 * @param steps Number of steps that were set for every variant.
 * @param matches Receives the best recordings, most similar first.
 * @param capacity Space in matches.
 * @return Number of matches. Check olaf_sven_index_error() when it is zero.
 */
size_t olaf_sven_search_run(Olaf_Sven_Search *search, Olaf_Sven_Index *index, int pitches, int steps,
                            Olaf_Sven_Match *matches, size_t capacity);

#endif

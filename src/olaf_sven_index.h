// SPDX-License-Identifier: AGPL-3.0-or-later
/**
 * @file olaf_sven_index.h
 * @brief Store Sven codes in LMDB, one record per recording, with a table of cells.
 *
 * Codes are numbered through the whole index. A recording owns consecutive numbers.
 * Every code is also listed under its cell, a group of similar codes, with its sketch.
 * A search reads a few cells and then the records of the best recordings.
 *
 * The caller owns the handle. Nothing here allocates memory, apart from LMDB itself.
 */
#ifndef OLAF_SVEN_INDEX_H
#define OLAF_SVEN_INDEX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "olaf_resource_meta_data.h"
#include "olaf_sven_code.h"

struct MDB_env;
struct MDB_txn;
struct MDB_cursor;

/** One transaction on an index. Treat the members as private. Do not copy it. */
typedef struct {
    struct MDB_env *env; /**< LMDB environment, or NULL when closed. */
    struct MDB_txn *txn; /**< Single snapshot or write transaction. */
    struct MDB_cursor *cursor; /**< Position in the table of cells. */
    unsigned int tracks; /**< Codes by the number of their first code. */
    unsigned int cells; /**< Entries by cell. */
    unsigned int recordings; /**< Metadata by recording identifier. */
    unsigned int profiles; /**< Extraction settings. */
    bool readonly; /**< Changes are refused. */
    int status; /**< First LMDB error, or zero. */
} Olaf_Sven_Index;

/** A code listed under its cell. */
typedef struct {
    uint8_t number[4]; /**< Code number, most significant byte first. */
    uint8_t sign[OLAF_SVEN_SKETCH_BYTES]; /**< Sketch of the code. */
} Olaf_Sven_Entry;

/** A stored recording. The arrays point into the index and expire with any change. */
typedef struct {
    uint32_t id; /**< Recording identifier. */
    uint32_t first; /**< Number of the first code. */
    uint32_t count; /**< Number of codes. */
    const Olaf_Sven_Code *codes; /**< Codes in time order. */
    const uint8_t *cells; /**< Cell of each code, two bytes, least significant first. */
} Olaf_Sven_Track;

/** Receive some entries of a cell. They expire on return. Return false to stop. */
typedef bool (*Olaf_Sven_Entries)(void *ctx, const Olaf_Sven_Entry *entries, size_t count);

/**
 * Open an index and start a transaction. Use one handle per folder in a process.
 * @param folder Existing directory for the database files.
 * @param readonly Refuse changes. The index must exist.
 * @return False on failure, see olaf_sven_index_error(). Close the handle in any case.
 */
bool olaf_sven_index_open(Olaf_Sven_Index *index, const char *folder, bool readonly);

/**
 * Close an index. Changes are saved together, or not at all after an earlier error.
 * @return False if an error occurred at any time since opening.
 */
bool olaf_sven_index_close(Olaf_Sven_Index *index);

/** @return Description of the first error, or NULL. */
const char *olaf_sven_index_error(const Olaf_Sven_Index *index);

/**
 * Check that codes were made with the same settings. An empty writable index adopts them.
 * @return False if the settings differ or on failure.
 */
bool olaf_sven_index_profile(Olaf_Sven_Index *index, const char *profile);

/**
 * Store a recording and replace an earlier one with the same identifier.
 * @param codes One code per half second, in time order.
 * @param cells Cell of each code.
 * @param count Number of codes, at least one.
 */
bool olaf_sven_index_store(Olaf_Sven_Index *index, uint32_t id, const char *path, float duration,
                           const Olaf_Sven_Code *codes, const uint16_t *cells, uint32_t count);

/** Remove a recording. @return False if it is absent or on failure. */
bool olaf_sven_index_delete(Olaf_Sven_Index *index, uint32_t id);

/** Look up a recording by identifier. @return False if it is absent or on failure. */
bool olaf_sven_index_find(Olaf_Sven_Index *index, uint32_t id, Olaf_Resource_Metadata *metadata);

/** Find the recording that owns a code number. @return False if none does or on failure. */
bool olaf_sven_index_track(Olaf_Sven_Index *index, uint32_t number, Olaf_Sven_Track *track);

/** Visit all entries of a cell. @return False on failure or if the callback stops. */
bool olaf_sven_index_cell(Olaf_Sven_Index *index, uint16_t cell, Olaf_Sven_Entries visit, void *ctx);

/** @return Number of recordings in the index. */
size_t olaf_sven_index_size(Olaf_Sven_Index *index);

/** @return Code number of an entry. */
static inline uint32_t olaf_sven_entry_number(const Olaf_Sven_Entry *entry) {
    const uint8_t *n = entry->number;
    return (uint32_t)n[0] << 24 | (uint32_t)n[1] << 16 | (uint32_t)n[2] << 8 | n[3];
}

#endif

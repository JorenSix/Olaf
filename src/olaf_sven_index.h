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
 * @file olaf_sven_index.h
 *
 * @brief Store Sven codes in LMDB: a record per recording and a table of cells.
 *
 * All codes in an index are numbered. A recording owns consecutive numbers. Every code is
 * also listed in the cell of similar codes, together with its sketch. A search reads some
 * cells and then the records of the most promising recordings.
 */

#ifndef OLAF_SVEN_INDEX_H
#define OLAF_SVEN_INDEX_H

	#include <stdbool.h>
	#include <stddef.h>
	#include <stdint.h>

	#include "olaf_db.h"
	#include "olaf_resource_meta_data.h"
	#include "olaf_sven_code.h"

	struct MDB_env;
	struct MDB_txn;
	struct MDB_cursor;

	/** An open index with a single transaction for one thread. Owned by the caller, do not copy it. */
	typedef struct Olaf_Sven_Index {
		struct MDB_env * env; /**< The LMDB environment, NULL when closed. */
		struct MDB_txn * txn; /**< A snapshot or a write transaction. */
		struct MDB_cursor * cell_cursor; /**< Position in the table of cells. */
		unsigned int dbi_tracks; /**< Codes, by the number of the first code. */
		unsigned int dbi_cells; /**< Entries, by cell. */
		unsigned int dbi_resource_map; /**< Metadata, by audio identifier. */
		unsigned int dbi_profile; /**< Settings the codes were made with. */
		bool readonly; /**< Changes are refused. */
		bool shared; /**< The environment belongs to another handle. */
		int status; /**< The first LMDB error or zero. */
	} Olaf_Sven_Index;

	/** A code listed in a cell. LMDB needs a size that is a multiple of 8 bytes. */
	typedef struct Olaf_Sven_Entry {
		uint8_t track[4]; /**< Number of the first code of the recording, most significant byte first. */
		uint8_t position[4]; /**< Position of the code in the recording, most significant byte first. */
		uint8_t sketch[OLAF_SVEN_SKETCH_BYTES]; /**< Signs of the code. */
	} Olaf_Sven_Entry;

	/** The codes of a recording. The pointers expire with the next change of the index. */
	typedef struct Olaf_Sven_Track {
		uint32_t audio_id; /**< Audio identifier. */
		uint32_t first; /**< Number of the first code. */
		uint32_t count; /**< Number of codes. */
		const Olaf_Sven_Code * codes; /**< Codes in time order. */
		const uint8_t * cells; /**< Cell of each code, two bytes, least significant first. */
	} Olaf_Sven_Track;

	/** Receives entries of a cell, valid during the call. Return false to stop. */
	typedef bool (*Olaf_Sven_Entry_Callback)(void * context, const Olaf_Sven_Entry * entries, size_t count);

	/** Receives the metadata of a recording. Return false to stop. */
	typedef bool (*Olaf_Sven_Metadata_Callback)(void * context, uint32_t audio_id, const Olaf_Resource_Metadata * metadata);

	/**
	 * Open an index and start a transaction. A process can only open a folder once at a
	 * time, use olaf_sven_index_share() for more readers.
	 * @param sven_index The handle to initialize.
	 * @param folder An existing folder.
	 * @param readonly Refuse changes, the index has to exist.
	 * @return False on failure. Close the handle in any case.
	 */
	bool olaf_sven_index_open(Olaf_Sven_Index * sven_index, const char * folder, bool readonly);

	/**
	 * Start another snapshot on an index that is already open for reading.
	 * @param sven_index The handle to initialize.
	 * @param opened A handle for reading, close it after this one.
	 * @return False on failure. Close the handle in any case.
	 */
	bool olaf_sven_index_share(Olaf_Sven_Index * sven_index, const Olaf_Sven_Index * opened);

	/**
	 * Close an index. All changes are saved together, or none after an error.
	 * @return False if there was an error since opening.
	 */
	bool olaf_sven_index_close(Olaf_Sven_Index * sven_index);

	/** @return A description of the first error or NULL. */
	const char * olaf_sven_index_error(const Olaf_Sven_Index * sven_index);

	/**
	 * Check whether the index was made with the same settings. An empty index adopts them.
	 * @return False if the settings differ or on failure.
	 */
	bool olaf_sven_index_profile(Olaf_Sven_Index * sven_index, const char * profile);

	/**
	 * Store a recording. Replaces a recording with the same identifier.
	 * @param sven_index A writable index.
	 * @param audio_id The audio identifier.
	 * @param metadata Path and duration. The number of fingerprints is ignored.
	 * @param codes The codes in time order.
	 * @param cells The cell of each code.
	 * @param count The number of codes, at least one.
	 */
	bool olaf_sven_index_store(Olaf_Sven_Index * sven_index, uint32_t audio_id, const Olaf_Resource_Metadata * metadata, const Olaf_Sven_Code * codes, const uint16_t * cells, uint32_t count);

	/** Delete a recording. @return False if it is not in the index or on failure. */
	bool olaf_sven_index_delete(Olaf_Sven_Index * sven_index, uint32_t audio_id);

	/** Find metadata of a recording. @return False if it is not in the index or on failure. */
	bool olaf_sven_index_find_meta_data(Olaf_Sven_Index * sven_index, uint32_t audio_id, Olaf_Resource_Metadata * metadata);

	/** Visit the metadata of all recordings. @return False on failure or when stopped. */
	bool olaf_sven_index_visit_meta_data(Olaf_Sven_Index * sven_index, Olaf_Sven_Metadata_Callback callback, void * context);

	/** Find the recording with a code number. @return False if there is none or on failure. */
	bool olaf_sven_index_find_track(Olaf_Sven_Index * sven_index, uint32_t number, Olaf_Sven_Track * track);

	/** Visit the entries of a cell. @return False on failure or when stopped. */
	bool olaf_sven_index_visit_cell(Olaf_Sven_Index * sven_index, uint16_t cell, Olaf_Sven_Entry_Callback callback, void * context);

	/** Read file and tree statistics of the table of cells. @return False on failure. */
	bool olaf_sven_index_storage(Olaf_Sven_Index * sven_index, Olaf_DB_Storage * storage);

	/** @return The number of recordings. */
	size_t olaf_sven_index_size(Olaf_Sven_Index * sven_index);

	/** @return The number of the first code of the recording. */
	uint32_t olaf_sven_entry_track(const Olaf_Sven_Entry * entry);

	/** @return The position of the code in the recording. */
	uint32_t olaf_sven_entry_position(const Olaf_Sven_Entry * entry);

#endif // OLAF_SVEN_INDEX_H

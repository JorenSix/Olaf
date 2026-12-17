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
 * @file olaf_db.h
 *
 * @brief Olaf fingerprint database.
 *
 * The interface to a data store with fingerprints. 
 * There are two implementations included in Olaf. 
 * A persistent key value store backed by a B-tree (LMDB) or an 
 * in memory store. 
 * 
 * The data store is a list of fingerprint hashes (uint64_t)
 * pointing to a value (also uint64_t) The value consists of: *
 * - The 32 least significant bits (uint32_t) are an audio identifier
 * - The next 32 bits (uint32_t) a time stamp
 *
 * Hash collisions are possible so duplicates should be allowed.
 *
 * The two implementations do not provide the same guarantees. The
 * in memory store (olaf_db_mem.c) supports only a single song, compiled
 * in via the olaf_fp_ref_mem.h header: olaf_db_store and
 * olaf_db_delete_meta_data are no-ops, olaf_db_store_meta_data prints
 * header constants to stdout instead of storing, and only 16 bits of the
 * time stamp are kept. The LMDB store (olaf_db.c) implements the full
 * interface.
 *
 */

#ifndef OLAF_DB_H
#define OLAF_DB_H
	#include <stdbool.h>
	#include <stddef.h>
	#include <stdint.h>

	#include "olaf_resource_meta_data.h"
	
	/** @struct Olaf_DB
     * @brief Handle to a desktop database transaction or a compiled in-memory index.
     * @see olaf_db_new
     * @see olaf_db_destroy
     */
    /** @typedef Olaf_DB
     *  Handle returned by @ref olaf_db_new.
     */
    typedef struct Olaf_DB Olaf_DB;

	/** A desktop fingerprint occurrence returned by an ordered lookup. */
	struct Olaf_DB_Hit {
		uint64_t key;   /**< Matched fingerprint including its context bits. */
		uint64_t value; /**< Anchor hop in the upper 32 bits and recording ID below. */
	};

	/**
	 * Read the inclusive key range [lo, hi], including duplicates and zero values.
	 * out must hold cap entries. Callers may discard an entire truncated range
	 * to avoid favoring the first occurrences in database order.
	 * @return Number written to out, cap + 1 on truncation or SIZE_MAX on error.
	 */
	size_t olaf_db_range(Olaf_DB *db, uint64_t lo, uint64_t hi, struct Olaf_DB_Hit *out, size_t cap);

	/**
	 * Verify the stored extraction profile in this snapshot.
	 * @param db Open database handle.
	 * @param profile Expected extraction digest. Query-only settings are excluded.
	 * @param legacy Allow opening a populated, unmarked legacy FFT database.
	 * @return True on compatibility. Only an empty writer can initialize a profile.
	 */
	bool olaf_db_profile(Olaf_DB *db, const char *profile, bool legacy);


	/** 
	 * Creates a new database, if the file name exists, read the contents
	 * @param db_file_folder  The folder used to store database files
	 * @param readonly True for a readonly transaction over an existing database.
	 * LMDB handles for the same directory share an environment, but each owns
	 * an independent transaction and snapshot. The folder string is copied.
	 * Use each handle serially; write handles must remain on their creating
	 * thread. Nested write handles on the same thread/database are unsupported.
	 * The LMDB backend requires writable storage, including for readers.
	 */
	Olaf_DB * olaf_db_new(const char * db_file_folder,bool readonly);

	/**
	 * End the transaction (commit writes, abort reads) and release resources.
	 * The shared LMDB environment closes after its last handle is destroyed.
	 * Database errors, including failed commits, use the existing fatal error
	 * reporting. A commit failure must not be interpreted as a successful store.
	 * @param db the database to close.
	 */
	void olaf_db_destroy(Olaf_DB * db);

	/** Discard changes and release the handle. Desktop LMDB only. */
	void olaf_db_abort(Olaf_DB *db);

	/** Stream one CSV cache into a writer. On failure abort this writer.
	 * The caller adds resource metadata before committing a successful import. */
	bool olaf_db_import(Olaf_DB *db,const char *path,uint32_t id,uint64_t expected_count);


	/**
	 * Store meta-data.
	 * @param db The database to store info in.
	 * @param key The audio identifier.
	 * @param value The meta-data with information on the audio.
	 */
	void olaf_db_store_meta_data(Olaf_DB * db, uint32_t * key, Olaf_Resource_Metadata * value);

	/**
	 * Search meta-data.
	 * @param db The database.
	 * @param key The audio identifier.
	 * @param value Where to store meta-data information on the audio.
	 */
	void olaf_db_find_meta_data(Olaf_DB * db , uint32_t * key, Olaf_Resource_Metadata * value);

	/**
	 * Delete meta-data.
	 * @param db The database.
	 * @param key The audio identifier to delete meta-data for.-
	 */
	void olaf_db_delete_meta_data(Olaf_DB * db , uint32_t * key);

	/**
	 * Check if there is meta data for a key.
	 * @param db The database.
	 * @param key The audio identifier.
	 * @return  True if meta-data is available.
	 */
	bool olaf_db_has_meta_data(Olaf_DB * db , uint32_t * key);


	/** LMDB file and fingerprint tree information for a desktop index. */
	typedef struct Olaf_DB_Storage {
		uint64_t file_bytes; /**< Size of data.mdb, including reusable pages. */
		uint64_t entries;    /**< Entries in the fingerprint tree. */
		uint32_t page_size;  /**< Bytes per page. */
		uint32_t depth;      /**< Fingerprint tree depth. */
	} Olaf_DB_Storage;

	/** Read file and tree statistics without scanning fingerprint keys.
	 * @param db Open desktop database.
	 * @param out Destination for the statistics.
	 * @return True on success.
	 */
	bool olaf_db_storage(Olaf_DB *db, Olaf_DB_Storage *out);

	/** Visit a borrowed metadata row. Return false to stop the scan. */
	typedef bool (*Olaf_DB_Visitor)(void *context, uint32_t id, const Olaf_Resource_Metadata *row);

	/** Stream metadata in database order within the current desktop transaction.
	 * @param db Open desktop database.
	 * @param visit Called once per recording. The row expires on return.
	 * @param context Passed unchanged to the visitor.
	 * @return True if the scan completed, including an empty index.
	 */
	bool olaf_db_visit_metadata(Olaf_DB *db, Olaf_DB_Visitor visit, void *context);

	/**
	 * @struct Olaf_DB_Stats
	 * @brief Aggregated database statistics, returned instead of printed.
	 */
	typedef struct Olaf_DB_Stats {
		/** Number of indexed audio files. */
		uint32_t song_count;
		/** Total duration of all indexed audio in seconds. */
		float total_duration;
		/** Total number of stored fingerprints across all audio. */
		long total_fingerprints;
	} Olaf_DB_Stats; /**< Summary returned by olaf_db_stats_struct(). */

	/**
	 * Aggregate meta database statistics into a struct (no output).
	 * @param db The database.
	 * @return The aggregated statistics; zeroed when the store is empty.
	 */
	Olaf_DB_Stats olaf_db_stats_struct(Olaf_DB * db);

	/**
	 * Print meta database statistics.
	 * @param db The database.
	 * @param verbose Print more information than usual.
	 */
	void olaf_db_stats_meta_data(Olaf_DB * db,bool verbose);

	
	//####Finger print methods

	/**
	 * Store a list of elements in the data store.
	 * @param db The database.
	 * @param keys A list of keys: the 64bit fingerprint hash.
	 * @param values A list of values: Typically the highest 32bits contain a timestamp, the lowest 32bits an audio identifier.
	 * @param size The size of both the keys and values arrays.
	 */
	void olaf_db_store(Olaf_DB * db, uint64_t * keys, uint64_t * values, size_t size);

	/**
	 * Delete a list of elements in the data store.
	 * @param db The database.
	 * @param keys A list of keys: the 64bit fingerprint hash.
	 * @param values A list of values: Typically the highest 32bits contain a timestamp, the lowest 32bits an audio identifier.
	 * @param size The size of both the keys and values arrays.
	 */
	void olaf_db_delete(Olaf_DB * db, uint64_t * keys, uint64_t * values, size_t size);

	/**
	 * Find a list of elements in the database store
	 * @param db The database.
	 * @param start_key The begin key to start returning results from.
	 * @param stop_key The end key, should be greater than start_key.
	 * @param results An array to store the results in.
	 * @param results_size the maximum size of the results array.
	 * @return The number of found results
	 */
	size_t olaf_db_find(Olaf_DB * db,uint64_t start_key,uint64_t stop_key,uint64_t * results, size_t results_size);


	/**
	 * Checks if a hash is present in the database.
	 * @param db The database.
	 * @param start_key The begin key to start returning results from.
	 * @param stop_key The end key, should be greater than start_key.
	 * @return The true if a hash in the range is present.
	 */
	bool olaf_db_find_single(Olaf_DB * db,uint64_t start_key,uint64_t stop_key);

	/**
	 * Print database statistics.
	 * @param db The database.
	 * @param verbose Print more information than usual.
	 */
	void olaf_db_stats(Olaf_DB * db,bool verbose);

	/** Print summary statistics and optionally file rows, never individual fingerprints. */
	void olaf_db_print_stats(Olaf_DB * db, bool include_files);

	/**
	 * Hash a string into a 32 bit integer e.g. using a Jenkins hash. This can be practial to convert an audio 
	 * file name into an identifier.
	 * @param key The list of characters.
	 * @param len The length of the string.
	 */
	uint32_t olaf_db_string_hash(const char *key, size_t len);

	/**
	 * Resolve an audio identifier string to its 32-bit DB key. If the
	 * string is purely decimal digits and parses to a value within u32
	 * range, the parsed number is returned as-is — so callers that pass
	 * e.g. "173050" via --with-ids get 173050 as the on-disk key. Any
	 * other string (paths, names with non-digit characters) falls back
	 * to olaf_db_string_hash. A leading '+' or '-' is NOT accepted; a
	 * single leading '0' is accepted ("0" -> 0) but multi-digit strings
	 * with a leading '0' fall back to the hash to avoid silently
	 * collapsing distinct ids like "0123" and "123".
	 */
	uint32_t olaf_db_identifier_id(const char *identifier, size_t len);

#endif // OLAF_DB_H

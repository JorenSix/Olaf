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
 * @file olaf_sven_index.c
 *
 * @brief Stores Sven codes in LMDB, by recording and by cell.
 */

#include <string.h>

#include "lmdb.h"
#include "olaf_sven_index.h"

//A track record has this header, the codes and then two bytes per code for its cell.
//LMDB only aligns values to two bytes, so headers are copied.
struct Olaf_Sven_Track_Header {
	uint32_t audio_id;
	uint32_t count;
};

//The path follows this header, without a terminating zero.
struct Olaf_Sven_Resource_Header {
	uint32_t first;
	float duration;
};

enum { CELL_BYTES = 2 };

//LMDB places entries in structures that need alignment to 8 bytes. That works out when the
//keys and the entries of a cell are multiples of 8 bytes.
_Static_assert(sizeof(Olaf_Sven_Entry) % 8 == 0, "entries in cells need a multiple of 8 bytes");

//Remember the first real error. A missing key is a normal answer.
static bool check(Olaf_Sven_Index * sven_index, int status){
	if(status != MDB_SUCCESS && status != MDB_NOTFOUND && sven_index->status == MDB_SUCCESS) sven_index->status = status;
	return status == MDB_SUCCESS;
}

static bool is_writable(Olaf_Sven_Index * sven_index){
	if(sven_index->readonly) check(sven_index, MDB_BAD_TXN);
	return sven_index->status == MDB_SUCCESS;
}

static MDB_val to_val(const void * data, size_t size){
	MDB_val val = {size, (void *) data};
	return val;
}

//Every recording and cell leaves part of its last page empty. Small pages waste less than the
//16 kB that macOS prefers and make an index the same size on every system.
enum { INDEX_PAGE_SIZE = 4096 };

static bool open_environment(Olaf_Sven_Index * sven_index, const char * folder){
	//Snapshots belong to a handle instead of a thread, so handles can share an environment.
	const unsigned int flags = sven_index->readonly ? MDB_RDONLY | MDB_NOTLS : 0;
	const size_t map_size = (size_t) (1024 * 1024) * (size_t) (1024 * 1024);
	return check(sven_index, mdb_env_create(&sven_index->env))
		&& check(sven_index, mdb_env_set_pagesize(sven_index->env, INDEX_PAGE_SIZE))
		&& check(sven_index, mdb_env_set_mapsize(sven_index->env, map_size))
		&& check(sven_index, mdb_env_set_maxdbs(sven_index->env, 4))
		&& check(sven_index, mdb_env_open(sven_index->env, folder, flags, 0664));
}

static bool begin_transaction(Olaf_Sven_Index * sven_index){
	return check(sven_index, mdb_txn_begin(sven_index->env, NULL, sven_index->readonly ? MDB_RDONLY : 0, &sven_index->txn));
}

static bool open_tables(Olaf_Sven_Index * sven_index){
	const unsigned int create = sven_index->readonly ? 0 : MDB_CREATE;
	return check(sven_index, mdb_dbi_open(sven_index->txn, "sven_tracks", MDB_INTEGERKEY | create, &sven_index->dbi_tracks))
		&& check(sven_index, mdb_dbi_open(sven_index->txn, "sven_cells", MDB_INTEGERKEY | MDB_DUPSORT | MDB_DUPFIXED | create, &sven_index->dbi_cells))
		&& check(sven_index, mdb_dbi_open(sven_index->txn, "sven_resource_map", MDB_INTEGERKEY | create, &sven_index->dbi_resource_map))
		&& check(sven_index, mdb_dbi_open(sven_index->txn, "sven_profile", create, &sven_index->dbi_profile));
}

static bool open_cursor(Olaf_Sven_Index * sven_index){
	return check(sven_index, mdb_cursor_open(sven_index->txn, sven_index->dbi_cells, &sven_index->cell_cursor));
}

//LMDB only shares the handles of tables after a commit, also when nothing changed.
static bool publish_tables(Olaf_Sven_Index * sven_index){
	const int status = mdb_txn_commit(sven_index->txn);
	sven_index->txn = NULL;
	return check(sven_index, status) && begin_transaction(sven_index);
}

bool olaf_sven_index_open(Olaf_Sven_Index * sven_index, const char * folder, bool readonly){
	memset(sven_index, 0, sizeof(Olaf_Sven_Index));
	sven_index->readonly = readonly;
	return open_environment(sven_index, folder)
		&& begin_transaction(sven_index)
		&& open_tables(sven_index)
		&& (!readonly || publish_tables(sven_index))
		&& open_cursor(sven_index);
}

bool olaf_sven_index_share(Olaf_Sven_Index * sven_index, const Olaf_Sven_Index * opened){
	*sven_index = *opened;
	sven_index->shared = true;
	sven_index->txn = NULL;
	sven_index->cell_cursor = NULL;
	return begin_transaction(sven_index) && open_cursor(sven_index);
}

bool olaf_sven_index_close(Olaf_Sven_Index * sven_index){
	if(sven_index->cell_cursor != NULL) mdb_cursor_close(sven_index->cell_cursor);
	if(sven_index->txn != NULL){
		if(sven_index->readonly || sven_index->status != MDB_SUCCESS){
			mdb_txn_abort(sven_index->txn);
		}else{
			check(sven_index, mdb_txn_commit(sven_index->txn));
		}
	}
	if(sven_index->env != NULL && !sven_index->shared) mdb_env_close(sven_index->env);
	sven_index->cell_cursor = NULL;
	sven_index->txn = NULL;
	sven_index->env = NULL;
	return sven_index->status == MDB_SUCCESS;
}

const char * olaf_sven_index_error(const Olaf_Sven_Index * sven_index){
	return sven_index->status == MDB_SUCCESS ? NULL : mdb_strerror(sven_index->status);
}

size_t olaf_sven_index_size(Olaf_Sven_Index * sven_index){
	MDB_stat stat;
	if(!check(sven_index, mdb_stat(sven_index->txn, sven_index->dbi_resource_map, &stat))) return 0;
	return stat.ms_entries;
}

bool olaf_sven_index_storage(Olaf_Sven_Index * sven_index, Olaf_DB_Storage * storage){
	MDB_envinfo info;
	MDB_stat stat;
	if(!check(sven_index, mdb_env_info(sven_index->env, &info))) return false;
	if(!check(sven_index, mdb_stat(sven_index->txn, sven_index->dbi_cells, &stat))) return false;
	storage->file_bytes = ((uint64_t) info.me_last_pgno + 1) * stat.ms_psize;
	storage->entries = stat.ms_entries;
	storage->page_size = stat.ms_psize;
	storage->depth = stat.ms_depth;
	return true;
}

bool olaf_sven_index_profile(Olaf_Sven_Index * sven_index, const char * profile){
	MDB_val key = to_val("codes", strlen("codes"));
	MDB_val val;
	if(check(sven_index, mdb_get(sven_index->txn, sven_index->dbi_profile, &key, &val))){
		return val.mv_size == strlen(profile) && memcmp(val.mv_data, profile, val.mv_size) == 0;
	}
	if(sven_index->readonly || sven_index->status != MDB_SUCCESS || olaf_sven_index_size(sven_index) > 0) return false;
	val = to_val(profile, strlen(profile));
	return check(sven_index, mdb_put(sven_index->txn, sven_index->dbi_profile, &key, &val, 0));
}

static bool read_track(const MDB_val * key, const MDB_val * val, Olaf_Sven_Track * track){
	struct Olaf_Sven_Track_Header header;
	if(val->mv_size < sizeof(header)) return false;
	memcpy(&header, val->mv_data, sizeof(header));
	if(val->mv_size != sizeof(header) + (size_t) header.count * (sizeof(Olaf_Sven_Code) + CELL_BYTES)) return false;

	memcpy(&track->first, key->mv_data, sizeof(track->first));
	track->audio_id = header.audio_id;
	track->count = header.count;
	track->codes = (const Olaf_Sven_Code *) ((const uint8_t *) val->mv_data + sizeof(header));
	track->cells = (const uint8_t *) (track->codes + header.count);
	return true;
}

//Find the last track that starts at or before a code number.
static bool find_track_before(Olaf_Sven_Index * sven_index, uint32_t number, Olaf_Sven_Track * track){
	MDB_cursor * cursor;
	if(!check(sven_index, mdb_cursor_open(sven_index->txn, sven_index->dbi_tracks, &cursor))) return false;

	uint32_t first = number;
	MDB_val key = to_val(&first, sizeof(first));
	MDB_val val;
	int status = mdb_cursor_get(cursor, &key, &val, MDB_SET_RANGE);
	if(status == MDB_NOTFOUND){
		status = mdb_cursor_get(cursor, &key, &val, MDB_LAST);
	}else if(status == MDB_SUCCESS){
		memcpy(&first, key.mv_data, sizeof(first));
		if(first > number) status = mdb_cursor_get(cursor, &key, &val, MDB_PREV);
	}

	bool found = check(sven_index, status);
	if(found && !read_track(&key, &val, track)) found = check(sven_index, MDB_CORRUPTED);
	mdb_cursor_close(cursor);
	return found;
}

bool olaf_sven_index_find_track(Olaf_Sven_Index * sven_index, uint32_t number, Olaf_Sven_Track * track){
	return find_track_before(sven_index, number, track) && number - track->first < track->count;
}

static bool read_meta_data(Olaf_Sven_Index * sven_index, const MDB_val * val, Olaf_Resource_Metadata * metadata){
	struct Olaf_Sven_Resource_Header header;
	Olaf_Sven_Track track;
	if(val->mv_size < sizeof(header)) return check(sven_index, MDB_CORRUPTED);
	memcpy(&header, val->mv_data, sizeof(header));
	if(!olaf_sven_index_find_track(sven_index, header.first, &track)) return check(sven_index, MDB_CORRUPTED);

	size_t length = val->mv_size - sizeof(header);
	if(length >= sizeof(metadata->path)) length = sizeof(metadata->path) - 1;
	memcpy(metadata->path, (const char *) val->mv_data + sizeof(header), length);
	metadata->path[length] = 0;
	metadata->duration = header.duration;
	metadata->fingerprints = (long) track.count;
	return true;
}

bool olaf_sven_index_find_meta_data(Olaf_Sven_Index * sven_index, uint32_t audio_id, Olaf_Resource_Metadata * metadata){
	MDB_val key = to_val(&audio_id, sizeof(audio_id));
	MDB_val val;
	if(!check(sven_index, mdb_get(sven_index->txn, sven_index->dbi_resource_map, &key, &val))) return false;
	return read_meta_data(sven_index, &val, metadata);
}

bool olaf_sven_index_visit_meta_data(Olaf_Sven_Index * sven_index, Olaf_Sven_Metadata_Callback callback, void * context){
	MDB_cursor * cursor;
	MDB_val key, val;
	bool proceed = true;
	if(!check(sven_index, mdb_cursor_open(sven_index->txn, sven_index->dbi_resource_map, &cursor))) return false;
	while(proceed && check(sven_index, mdb_cursor_get(cursor, &key, &val, MDB_NEXT))){
		uint32_t audio_id;
		Olaf_Resource_Metadata metadata;
		memcpy(&audio_id, key.mv_data, sizeof(audio_id));
		proceed = read_meta_data(sven_index, &val, &metadata) && callback(context, audio_id, &metadata);
	}
	mdb_cursor_close(cursor);
	return proceed && sven_index->status == MDB_SUCCESS;
}

//The most significant byte comes first, so the entries of new recordings go to the end of a cell.
static void write_number(uint8_t * bytes, uint32_t number){
	for(int i = 0 ; i < 4 ; i++){
		bytes[i] = (uint8_t) (number >> (24 - 8 * i));
	}
}

static uint32_t read_number(const uint8_t * bytes){
	return (uint32_t) bytes[0] << 24 | (uint32_t) bytes[1] << 16 | (uint32_t) bytes[2] << 8 | bytes[3];
}

uint32_t olaf_sven_entry_track(const Olaf_Sven_Entry * entry){
	return read_number(entry->track);
}

uint32_t olaf_sven_entry_position(const Olaf_Sven_Entry * entry){
	return read_number(entry->position);
}

static Olaf_Sven_Entry create_entry(uint32_t track, uint32_t position, const Olaf_Sven_Code * code){
	Olaf_Sven_Entry entry;
	write_number(entry.track, track);
	write_number(entry.position, position);
	memcpy(entry.sketch, code->sign, sizeof(entry.sketch));
	return entry;
}

static bool delete_entries(Olaf_Sven_Index * sven_index, uint32_t first){
	Olaf_Sven_Track track;
	uint32_t i = 0;
	do{
		//Deleting an entry can move the page with the track, so find it again.
		if(!olaf_sven_index_find_track(sven_index, first, &track)) return check(sven_index, MDB_CORRUPTED);
		const uint64_t cell = track.cells[CELL_BYTES * i] | (uint64_t) track.cells[CELL_BYTES * i + 1] << 8;
		const Olaf_Sven_Entry entry = create_entry(first, i, &track.codes[i]);
		MDB_val key = to_val(&cell, sizeof(cell));
		MDB_val val = to_val(&entry, sizeof(entry));
		if(!check(sven_index, mdb_del(sven_index->txn, sven_index->dbi_cells, &key, &val))) return check(sven_index, MDB_CORRUPTED);
		i++;
	}while(i < track.count);
	return true;
}

bool olaf_sven_index_delete(Olaf_Sven_Index * sven_index, uint32_t audio_id){
	struct Olaf_Sven_Resource_Header header;
	MDB_val key = to_val(&audio_id, sizeof(audio_id));
	MDB_val val;
	if(!is_writable(sven_index)) return false;
	if(!check(sven_index, mdb_get(sven_index->txn, sven_index->dbi_resource_map, &key, &val))) return false;
	memcpy(&header, val.mv_data, sizeof(header));

	MDB_val track_key = to_val(&header.first, sizeof(header.first));
	return delete_entries(sven_index, header.first)
		&& check(sven_index, mdb_del(sven_index->txn, sven_index->dbi_tracks, &track_key, NULL))
		&& check(sven_index, mdb_del(sven_index->txn, sven_index->dbi_resource_map, &key, NULL));
}

//LMDB reserves space for the values, which are then written in place.
static bool store_track(Olaf_Sven_Index * sven_index, uint32_t first, uint32_t audio_id, const Olaf_Sven_Code * codes, const uint16_t * cells, uint32_t count){
	const struct Olaf_Sven_Track_Header header = {audio_id, count};
	MDB_val key = to_val(&first, sizeof(first));
	MDB_val val = to_val(NULL, sizeof(header) + (size_t) count * (sizeof(Olaf_Sven_Code) + CELL_BYTES));
	if(!check(sven_index, mdb_put(sven_index->txn, sven_index->dbi_tracks, &key, &val, MDB_RESERVE | MDB_APPEND))) return false;

	uint8_t * out = (uint8_t *) val.mv_data;
	memcpy(out, &header, sizeof(header));
	out += sizeof(header);
	memcpy(out, codes, count * sizeof(Olaf_Sven_Code));
	out += count * sizeof(Olaf_Sven_Code);
	for(uint32_t i = 0 ; i < count ; i++){
		*out++ = (uint8_t) cells[i];
		*out++ = (uint8_t) (cells[i] >> 8);
	}
	return true;
}

static bool store_meta_data(Olaf_Sven_Index * sven_index, uint32_t first, uint32_t audio_id, const Olaf_Resource_Metadata * metadata){
	const struct Olaf_Sven_Resource_Header header = {first, metadata->duration};
	const size_t length = strlen(metadata->path);
	MDB_val key = to_val(&audio_id, sizeof(audio_id));
	MDB_val val = to_val(NULL, sizeof(header) + length);
	if(!check(sven_index, mdb_put(sven_index->txn, sven_index->dbi_resource_map, &key, &val, MDB_RESERVE))) return false;
	memcpy(val.mv_data, &header, sizeof(header));
	memcpy((char *) val.mv_data + sizeof(header), metadata->path, length);
	return true;
}

//A new recording has the highest number, so its entries go behind all others in a cell.
//Telling LMDB so keeps the pages full. The index would be about twice as large otherwise.
static bool store_entries(Olaf_Sven_Index * sven_index, uint32_t first, const Olaf_Sven_Code * codes, const uint16_t * cells, uint32_t count){
	for(uint32_t i = 0 ; i < count ; i++){
		const uint64_t cell = cells[i];
		const Olaf_Sven_Entry entry = create_entry(first, i, &codes[i]);
		MDB_val key = to_val(&cell, sizeof(cell));
		MDB_val val = to_val(&entry, sizeof(entry));
		if(!check(sven_index, mdb_put(sven_index->txn, sven_index->dbi_cells, &key, &val, MDB_APPENDDUP))) return false;
	}
	return true;
}

bool olaf_sven_index_store(Olaf_Sven_Index * sven_index, uint32_t audio_id, const Olaf_Resource_Metadata * metadata, const Olaf_Sven_Code * codes, const uint16_t * cells, uint32_t count){
	if(!is_writable(sven_index) || count == 0) return false;
	olaf_sven_index_delete(sven_index, audio_id);

	Olaf_Sven_Track last;
	uint32_t first = 0;
	if(find_track_before(sven_index, UINT32_MAX, &last)) first = last.first + last.count;
	if(sven_index->status != MDB_SUCCESS) return false;
	if(count > UINT32_MAX - first) return check(sven_index, MDB_MAP_FULL);

	return store_track(sven_index, first, audio_id, codes, cells, count)
		&& store_meta_data(sven_index, first, audio_id, metadata)
		&& store_entries(sven_index, first, codes, cells, count);
}

bool olaf_sven_index_visit_cell(Olaf_Sven_Index * sven_index, uint16_t cell, Olaf_Sven_Entry_Callback callback, void * context){
	const uint64_t cell_key = cell;
	MDB_val key = to_val(&cell_key, sizeof(cell_key));
	MDB_val val;
	//An empty cell is not an error
	if(!check(sven_index, mdb_cursor_get(sven_index->cell_cursor, &key, &val, MDB_SET))) return sven_index->status == MDB_SUCCESS;

	//LMDB gives up to a page of entries at a time.
	int status = mdb_cursor_get(sven_index->cell_cursor, &key, &val, MDB_GET_MULTIPLE);
	while(status == MDB_SUCCESS){
		if(!callback(context, (const Olaf_Sven_Entry *) val.mv_data, val.mv_size / sizeof(Olaf_Sven_Entry))) return false;
		status = mdb_cursor_get(sven_index->cell_cursor, &key, &val, MDB_NEXT_MULTIPLE);
	}
	check(sven_index, status);
	return sven_index->status == MDB_SUCCESS;
}

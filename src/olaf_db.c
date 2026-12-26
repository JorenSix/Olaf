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
 * @file olaf_db.c
 *
 * @brief Persistent LMDB-backed fingerprint database for desktop builds; implements olaf_db.h.
 */

#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include <inttypes.h>
#include <pthread.h>

#include "lmdb.h"
#include "olaf_db.h"

//The registry owns one environment per directory identity. Handles retain an
//entry before waiting for initialization or a transaction, so neither can race
//the last close. The registry lock is never held while beginning a transaction.
#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <errno.h>

/** File system identity of a database folder, used to share one environment. */
struct Olaf_DB_Identity{
#ifdef _WIN32
	DWORD volume;
	DWORD index_high;
	DWORD index_low;
#else
	dev_t device;
	ino_t inode;
#endif
};

/** Reference-counted LMDB environment shared by all handles on the same folder. */
struct Olaf_DB_Environment{
	struct Olaf_DB_Identity identity;
	char *path;
	MDB_env *env;
	MDB_dbi dbi_profile;
	MDB_dbi dbi_fps;
	MDB_dbi dbi_resource_map;
	size_t references;
	pthread_mutex_t initialized;
	pthread_mutex_t writer; /**< Serializes this environment's write handle lifetime */
	pthread_mutex_t snapshots; /**< Coordinates snapshot registration with writer operations */
	int status;
	struct Olaf_DB_Environment *next;
};

static pthread_mutex_t olaf_db_registry_lock = PTHREAD_MUTEX_INITIALIZER;
//LMDB requires transactions opening DBIs to finish before another such
//transaction starts. This mutex is not used by ordinary reader/writer handles.
static pthread_mutex_t olaf_db_dbi_lock = PTHREAD_MUTEX_INITIALIZER;
static struct Olaf_DB_Environment *olaf_db_environments = NULL;

/** @cond INTERNAL */
struct Olaf_DB{
	struct Olaf_DB_Environment *shared; /**< Retained environment */
	MDB_txn *txn; /**< Owned transaction, used serially by this handle */
	MDB_dbi dbi_profile;
	MDB_dbi dbi_fps; /**< Borrowed from shared */
	MDB_dbi dbi_resource_map; /**< Borrowed from shared */
	bool readonly;
	bool warning_given;
	const char *mdb_folder; /**< Borrowed from shared, never from the caller */
};
/** @endcond */

/** @cond INTERNAL */
void e_ctx(int status_code, const char *operation, const char *db_folder) {
	if (status_code != MDB_SUCCESS) {
		fprintf(stderr, "Database Error in '%s': %s\n", operation, mdb_strerror(status_code));
		if (db_folder) {
			fprintf(stderr, "  Database folder: '%s'\n", db_folder);
			if (status_code == MDB_VERSION_MISMATCH || status_code == MDB_INVALID)
				fprintf(stderr, "  Olaf 3.4 requires LMDB 1.0. Back up older databases and reindex in a new folder or migrate with mdb_dump and mdb_load.\n");
			else
				fprintf(stderr, "  Hint: Ensure the folder exists and is writable (mkdir -p %s)\n", db_folder);
		}
		exit(-42);
	}
}
/** @endcond */

/** @cond INTERNAL */
void e(int status_code){
	e_ctx(status_code,"database operation",NULL);
}
/** @endcond */

static bool olaf_db_same_identity(struct Olaf_DB_Identity a,struct Olaf_DB_Identity b){
#ifdef _WIN32
	return a.volume == b.volume && a.index_high == b.index_high && a.index_low == b.index_low;
#else
	return a.device == b.device && a.inode == b.inode;
#endif
}

//Inspect the directory, not data.mdb: closing an extra descriptor for an LMDB
//file can release process-associated locks. Own the absolute path as well.
static int olaf_db_directory(const char *folder,struct Olaf_DB_Identity *identity,char **path){
#ifdef _WIN32
	HANDLE dir = CreateFileA(folder,0,FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
	if(dir == INVALID_HANDLE_VALUE) return (int) GetLastError();
	BY_HANDLE_FILE_INFORMATION info;
	int status = 0;
	if(!GetFileInformationByHandle(dir,&info)) status = (int) GetLastError();
	if(!status && !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) status = ERROR_DIRECTORY;
	DWORD length = 0;
	if(!status){
		length = GetFinalPathNameByHandleA(dir,NULL,0,FILE_NAME_NORMALIZED);
		if(!length) status = (int) GetLastError();
	}
	if(!status){
		*path = malloc((size_t) length + 1);
		if(!*path) status = ENOMEM;
		else {
			DWORD actual = GetFinalPathNameByHandleA(dir,*path,length + 1,FILE_NAME_NORMALIZED);
			if(!actual || actual > length){
				status = actual ? ERROR_INSUFFICIENT_BUFFER : (int) GetLastError();
				free(*path);
				*path = NULL;
			}
		}
	}
	CloseHandle(dir);
	if(!status){
		identity->volume = info.dwVolumeSerialNumber;
		identity->index_high = info.nFileIndexHigh;
		identity->index_low = info.nFileIndexLow;
	}
	return status;
#else
	*path = realpath(folder,NULL);
	if(!*path) return errno;
	struct stat info;
	int status = 0;
	if(stat(*path,&info) != 0) status = errno;
	else if(!S_ISDIR(info.st_mode)) status = ENOTDIR;
	if(status){
		free(*path);
		*path = NULL;
		return status;
	}
	identity->device = info.st_dev;
	identity->inode = info.st_ino;
	return 0;
#endif
}

static int olaf_db_environment_open(struct Olaf_DB_Environment *shared){
	int status = mdb_env_create(&shared->env);
	if(status) return status;
	if((status = mdb_env_set_maxreaders(shared->env,1024))) return status;
	size_t mapsize = (size_t)(1024*1024) * (size_t)(1024*1024);
	if((status = mdb_env_set_mapsize(shared->env,mapsize))) return status;
	if((status = mdb_env_set_maxdbs(shared->env,3))) return status;
	return mdb_env_open(shared->env,shared->path,MDB_NOTLS,0664);
}

static int olaf_db_environment_init(struct Olaf_DB_Environment *shared,bool readonly){
	//A readonly request must not create a missing database. The shared env is
	//write-capable, but each reader uses a strictly readonly transaction. The
	//bundled LMDB already needs write access to data.mdb even with MDB_RDONLY.
	if(readonly){
		size_t size = strlen(shared->path) + sizeof("/data.mdb");
		char *file = malloc(size);
		if(!file) return ENOMEM;
		#ifdef _WIN32
		snprintf(file,size,"%s\\data.mdb",shared->path);
		DWORD attributes = GetFileAttributesA(file);
		int status = attributes == INVALID_FILE_ATTRIBUTES ? (int) GetLastError() : 0;
#else
		snprintf(file,size,"%s/data.mdb",shared->path);
		struct stat info;
		int status = stat(file,&info) == 0 ? 0 : errno;
#endif
		free(file);
		if(status) return status;
	}

	int status = olaf_db_environment_open(shared);
#ifndef _WIN32
	//On macOS LMDB keeps its locks in named semaphores, removed by the last
	//process that closes the database. A process opening it at that moment
	//waits for the lock file, then finds no semaphores (ENOENT). The folder
	//exists, so close and try again: a sole user creates them. Bounded to
	//about a second for a folder that disappears in the meantime.
	for(int attempt = 0; status == ENOENT && attempt < 1000; attempt++){
		mdb_env_close(shared->env);
		shared->env = NULL;
		poll(NULL,0,1); //one millisecond
		status = olaf_db_environment_open(shared);
	}
#endif
	if(status) return status;

	pthread_mutex_lock(&olaf_db_dbi_lock);
	MDB_txn *txn = NULL;
	status = mdb_txn_begin(shared->env,NULL,readonly ? MDB_RDONLY : 0,&txn);
	unsigned int create = readonly ? 0 : MDB_CREATE;
	if(!status) status = mdb_dbi_open(txn,"olaf_fingerprints",
		MDB_INTEGERKEY | MDB_DUPSORT | MDB_DUPFIXED | MDB_INTEGERDUP | create,&shared->dbi_fps);
	if(!status) status = mdb_dbi_open(txn,"olaf_resource_map",MDB_INTEGERKEY | create,&shared->dbi_resource_map);
	if(!status){
		status = mdb_dbi_open(txn,"olaf_profile",create,&shared->dbi_profile);
		if(readonly && status == MDB_NOTFOUND){
			shared->dbi_profile = 0;
			status = 0;
		}
	}
	//Commit even the initial read transaction: this publishes DBI handles.
	if(!status) status = mdb_txn_commit(txn);
	else if(txn) mdb_txn_abort(txn);
	pthread_mutex_unlock(&olaf_db_dbi_lock);
	return status;
}

static void olaf_db_environment_release(struct Olaf_DB_Environment *shared){
	pthread_mutex_lock(&olaf_db_registry_lock);
	if(--shared->references == 0){
		struct Olaf_DB_Environment **entry = &olaf_db_environments;
		while(*entry != shared) entry = &(*entry)->next;
		*entry = shared->next;
		//Keep acquisition excluded until the old mapping and descriptors close.
		if(shared->env) mdb_env_close(shared->env);
		pthread_mutex_destroy(&shared->snapshots);
		pthread_mutex_destroy(&shared->writer);
		pthread_mutex_destroy(&shared->initialized);
		free(shared->path);
		free(shared);
	}
	pthread_mutex_unlock(&olaf_db_registry_lock);
}

Olaf_DB * olaf_db_new(const char *mdb_folder,bool readonly){
	struct Olaf_DB_Identity identity;
	char *path = NULL;
	e_ctx(olaf_db_directory(mdb_folder,&identity,&path),"database directory",mdb_folder);
	Olaf_DB *db = calloc(1,sizeof(Olaf_DB));
	if(!db){
		free(path);
		e_ctx(ENOMEM,"database handle",mdb_folder);
		return NULL;
	}

	pthread_mutex_lock(&olaf_db_registry_lock);
	struct Olaf_DB_Environment *shared = olaf_db_environments;
	while(shared && !olaf_db_same_identity(shared->identity,identity)) shared = shared->next;
	bool initialize = shared == NULL;
	if(initialize){
		shared = calloc(1,sizeof(*shared));
		int status = shared ? pthread_mutex_init(&shared->initialized,NULL) : ENOMEM;
		if(!status){
			status = pthread_mutex_init(&shared->writer,NULL);
			if(status) pthread_mutex_destroy(&shared->initialized);
			else {
				status = pthread_mutex_init(&shared->snapshots,NULL);
				if(status){
					pthread_mutex_destroy(&shared->writer);
					pthread_mutex_destroy(&shared->initialized);
				}
			}
		}
		if(status){
			free(shared);
			pthread_mutex_unlock(&olaf_db_registry_lock);
			free(path);
			free(db);
			e_ctx(status,"environment allocation",mdb_folder);
			return NULL;
		}
		shared->identity = identity;
		shared->path = path;
		path = NULL;
		pthread_mutex_lock(&shared->initialized);
		shared->next = olaf_db_environments;
		olaf_db_environments = shared;
	}
	shared->references++;
	pthread_mutex_unlock(&olaf_db_registry_lock);
	free(path);

	if(initialize){
		shared->status = olaf_db_environment_init(shared,readonly);
		pthread_mutex_unlock(&shared->initialized);
	}else{
		pthread_mutex_lock(&shared->initialized);
		pthread_mutex_unlock(&shared->initialized);
	}
	int status = shared->status;
	if(!status){
		//This LMDB version reads its reusable writer's flags before acquiring
		//its writer lock. Serialize local writers before entering mdb_txn_begin.
		//LMDB scans reader slots without locking during writes. Coordinate
		//snapshot begin/end with writer operations, never reader lifetimes.
		//Do not hold the snapshot lock while waiting for an external writer.
		pthread_mutex_t *lock = readonly ? &shared->snapshots : &shared->writer;
		pthread_mutex_lock(lock);
		// If a legacy reader opened first, publish a new DBI in its own
		// transaction. Older readers retain their original unmarked snapshot.
		if(!readonly && !shared->dbi_profile){
			MDB_txn *setup = NULL;
			status = mdb_txn_begin(shared->env,NULL,0,&setup);
			if(!status){
				pthread_mutex_lock(&olaf_db_dbi_lock);
				pthread_mutex_lock(&shared->snapshots);
				MDB_dbi profile;
				status = mdb_dbi_open(setup,"olaf_profile",MDB_CREATE,&profile);
				if(!status) status = mdb_txn_commit(setup);
				else mdb_txn_abort(setup);
				if(!status) shared->dbi_profile = profile;
				pthread_mutex_unlock(&shared->snapshots);
				pthread_mutex_unlock(&olaf_db_dbi_lock);
			}
		}
		if(!status) status = mdb_txn_begin(shared->env,NULL,readonly ? MDB_RDONLY : 0,&db->txn);
		db->dbi_profile = shared->dbi_profile;
		if(readonly || status) pthread_mutex_unlock(lock);
	}
	if(status){
		olaf_db_environment_release(shared);
		free(db);
		e_ctx(status,"environment/transaction open",mdb_folder);
		return NULL;
	}
	db->shared = shared;
	db->readonly = readonly;
	db->mdb_folder = shared->path;
	db->dbi_fps = shared->dbi_fps;
	db->dbi_resource_map = shared->dbi_resource_map;
	return db;
}

#ifdef OLAF_DB_TESTING
//Test-build-only inspection; deliberately absent from the public header.
const void *olaf_db_test_environment(Olaf_DB *db){
	return db->shared->env;
}

size_t olaf_db_test_environment_count(void){
	size_t count = 0;
	pthread_mutex_lock(&olaf_db_registry_lock);
	for(struct Olaf_DB_Environment *s = olaf_db_environments; s; s = s->next) count++;
	pthread_mutex_unlock(&olaf_db_registry_lock);
	return count;
}
#endif

//olaf_db_string_hash and olaf_db_identifier_id are implemented in
//olaf_db_id.c, shared with the other database implementations

/** @cond INTERNAL */
void olaf_db_store_internal(Olaf_DB * olaf_db,uint64_t * keys,uint64_t * values, size_t size,unsigned int flags){
	pthread_mutex_lock(&olaf_db->shared->snapshots);
	MDB_val mdb_key, mdb_value;

	//store
	for(size_t i = 0 ; i < size ; i++){
		uint64_t key =  keys[i];
		uint64_t value = values[i];

		mdb_key.mv_size = sizeof(uint64_t);
		mdb_key.mv_data = &key;

		mdb_value.mv_size = sizeof(uint64_t);
		mdb_value.mv_data = &value;

		mdb_put(olaf_db->txn, olaf_db->dbi_fps, &mdb_key, &mdb_value, flags);
	}
	pthread_mutex_unlock(&olaf_db->shared->snapshots);
}
/** @endcond */

//store the meta data 
void olaf_db_store_meta_data(Olaf_DB * olaf_db, uint32_t * key, Olaf_Resource_Metadata * value){
	MDB_val mdb_key, mdb_value;

	mdb_key.mv_size = sizeof(uint32_t);
	mdb_key.mv_data = key;

	Olaf_Resource_Metadata r;
	snprintf(r.path,sizeof(r.path),"%s",value->path);
	r.duration = value->duration;
	r.fingerprints = value->fingerprints;

	mdb_value.mv_size = sizeof(Olaf_Resource_Metadata);
	mdb_value.mv_data = &r;

	//printf("Storing: %s %f %ld \n" ,value->path, value->duration, value->fingerprints);

	pthread_mutex_lock(&olaf_db->shared->snapshots);
	int status = mdb_put(olaf_db->txn, olaf_db->dbi_resource_map, &mdb_key, &mdb_value,0);
	pthread_mutex_unlock(&olaf_db->shared->snapshots);
	e(status);
}

void olaf_db_delete_meta_data(Olaf_DB * olaf_db, uint32_t * key){
	MDB_val mdb_key, mdb_value;

	mdb_key.mv_size = sizeof(uint32_t);
	mdb_key.mv_data = key;

	Olaf_Resource_Metadata r;
	
	mdb_value.mv_size = sizeof(Olaf_Resource_Metadata);
	mdb_value.mv_data = &r;

	pthread_mutex_lock(&olaf_db->shared->snapshots);
	int status = mdb_del(olaf_db->txn, olaf_db->dbi_resource_map, &mdb_key, &mdb_value);
	pthread_mutex_unlock(&olaf_db->shared->snapshots);
	e(status);
}

//return meta data
void olaf_db_find_meta_data(Olaf_DB * olaf_db, uint32_t * key, Olaf_Resource_Metadata * value){
	MDB_val mdb_key, mdb_value;

	mdb_key.mv_size = sizeof(uint32_t);
	mdb_key.mv_data = key;

	Olaf_Resource_Metadata r;

	mdb_value.mv_size = sizeof(Olaf_Resource_Metadata);
	mdb_value.mv_data = &r;

	int result = mdb_get(olaf_db->txn, olaf_db->dbi_resource_map, &mdb_key, &mdb_value);

	if(result == 0){
		r = *((Olaf_Resource_Metadata *) (mdb_value.mv_data));

		snprintf(value->path,sizeof(value->path),"%s",r.path);
		value->duration=r.duration;
		value->fingerprints = r.fingerprints;
		//printf("For key %u, meta data: '%s'  %ld %f \n",*key ,r.path,r.fingerprints,r.duration);
	}else if (result == MDB_NOTFOUND){
		printf("No meta data with key %u \n", *key);
	}
}

static int walk_metadata(Olaf_DB *db, Olaf_DB_Visitor visit, void *context){
	MDB_cursor *cursor;
	MDB_val key, value;
	int rc = mdb_cursor_open(db->txn, db->dbi_resource_map, &cursor);
	if(rc != MDB_SUCCESS) return rc;
	rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
	while(rc == MDB_SUCCESS){
		// LMDB values need not have the alignment of the corresponding C type.
		uint32_t id;
		Olaf_Resource_Metadata row;
		if(key.mv_size != sizeof(id) || value.mv_size != sizeof(row)){
			rc = MDB_CORRUPTED;
			break;
		}
		memcpy(&id, key.mv_data, sizeof(id));
		memcpy(&row, value.mv_data, sizeof(row));
		row.path[sizeof(row.path)-1] = 0;
		if(!visit(context, id, &row)){
			rc = ECANCELED;
			break;
		}
		rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
	}
	mdb_cursor_close(cursor);
	return rc == MDB_NOTFOUND ? MDB_SUCCESS : rc;
}

bool olaf_db_visit_metadata(Olaf_DB *db, Olaf_DB_Visitor visit, void *context){
	return db && visit && walk_metadata(db, visit, context) == MDB_SUCCESS;
}

static bool count_recording(void *context, uint32_t id, const Olaf_Resource_Metadata *row){
	(void)id;
	Olaf_DB_Stats *stats = context;
	stats->total_duration += row->duration;
	stats->total_fingerprints += row->fingerprints;
	stats->song_count++;
	return true;
}

static bool print_recording(void *context, uint32_t id, const Olaf_Resource_Metadata *row){
	const Olaf_DB_Stats *stats = context;
	if(!stats->song_count) printf("  key  \tduration(s)\tPrints(#)\tPrints(#/s)\tpath\n");
	float rate = row->duration > 0 ? (float)row->fingerprints / row->duration : 0;
	printf("%12u\t%.3fs\t%6ldfps\t%.3ffps/s\t'%s'\n",id,row->duration,row->fingerprints,rate,row->path);
	return count_recording(context, id, row);
}

static Olaf_DB_Stats olaf_db_stats_walk(Olaf_DB *db, bool verbose){
	Olaf_DB_Stats stats = {0};
	e(walk_metadata(db, verbose ? print_recording : count_recording, &stats));
	return stats;
}

Olaf_DB_Stats olaf_db_stats_struct(Olaf_DB * olaf_db){
	return olaf_db_stats_walk(olaf_db, false);
}

void olaf_db_stats_meta_data(Olaf_DB * olaf_db,bool verbose){
	Olaf_DB_Stats stats = olaf_db_stats_walk(olaf_db, verbose);

	if(stats.song_count == 0){
		printf("Number of songs (#):\t%u\n",0);
		printf("Total duration (s):\t%.3f\n",0.0f);
		printf("Avg prints/s (fp/s):\t%.3f\n",0.0f);
		return;
	}

	float fps_per_second =  (float) stats.total_fingerprints / stats.total_duration;

	printf("Number of songs (#):\t%u\n",stats.song_count);
	printf("Total duration (s):\t%.3f\n",stats.total_duration);
	printf("Avg prints/s (fp/s):\t%.3f\n",fps_per_second);
	printf("\n");
}

bool olaf_db_has_meta_data(Olaf_DB * olaf_db, uint32_t * key){
	MDB_val mdb_key, mdb_value;

	mdb_key.mv_size = sizeof(uint32_t);
	mdb_key.mv_data = key;

	mdb_value.mv_size = sizeof(Olaf_Resource_Metadata);
	mdb_value.mv_data = NULL;

	int result = mdb_get(olaf_db->txn, olaf_db->dbi_resource_map, &mdb_key, &mdb_value);

	return result == 0;
}

void olaf_db_store(Olaf_DB * olaf_db,uint64_t * keys,uint64_t * values, size_t size){
	olaf_db_store_internal(olaf_db,keys,values,size,0);
}

void olaf_db_delete(Olaf_DB * olaf_db,uint64_t * keys,uint64_t * values, size_t size){
	pthread_mutex_lock(&olaf_db->shared->snapshots);
	MDB_val mdb_key, mdb_value;

	//store
	for(size_t i = 0 ; i < size ; i++){
		uint64_t key =  keys[i];
		uint64_t value = values[i];

		mdb_key.mv_size = sizeof(uint64_t);
		mdb_key.mv_data = &key;

		mdb_value.mv_size = sizeof(uint64_t);
		mdb_value.mv_data = &value;

		//printf("store: %u %u \n",key,value);

		mdb_del(olaf_db->txn, olaf_db->dbi_fps, &mdb_key, &mdb_value);
	}
	pthread_mutex_unlock(&olaf_db->shared->snapshots);
}
bool olaf_db_profile(Olaf_DB *db,const char *profile,bool legacy){
	if(!db || !profile || !*profile) return false;
	if(!db->dbi_profile) return legacy && db->readonly;
	MDB_val key = {sizeof("extraction")-1,(void *)"extraction"}, actual;
	size_t len = strlen(profile);
	int rc = mdb_get(db->txn,db->dbi_profile,&key,&actual);
	if(rc == MDB_SUCCESS){
		if(actual.mv_size == len && !memcmp(actual.mv_data,profile,len)) return true;
		fprintf(stderr,"Olaf extraction profile mismatch (expected %s, stored %.*s)\n",
		        profile,(int)(actual.mv_size > 256 ? 256 : actual.mv_size),(char *)actual.mv_data);
		return false;
	}
	if(rc != MDB_NOTFOUND) return false;
	MDB_stat fps, resources;
	if(mdb_stat(db->txn,db->dbi_fps,&fps) || mdb_stat(db->txn,db->dbi_resource_map,&resources))
		return false;
	if(fps.ms_entries || resources.ms_entries) return legacy;
	if(db->readonly) return true; // Empty, unmarked database.
	MDB_val expected = {len,(void *)profile};
	pthread_mutex_lock(&db->shared->snapshots);
	rc = mdb_put(db->txn,db->dbi_profile,&key,&expected,MDB_NOOVERWRITE);
	pthread_mutex_unlock(&db->shared->snapshots);
	return rc == MDB_SUCCESS;
}

size_t olaf_db_range(Olaf_DB *db,uint64_t lo,uint64_t hi,struct Olaf_DB_Hit *out,size_t cap){
	if(!db || (!out && cap) || cap >= SIZE_MAX-1) return SIZE_MAX;
	if(lo > hi) return 0;
	MDB_cursor *cursor;
	if(mdb_cursor_open(db->txn,db->dbi_fps,&cursor)) return SIZE_MAX;
	MDB_val key = {sizeof(lo),&lo},value;
	size_t n = 0;
	int rc = mdb_cursor_get(cursor,&key,&value,MDB_SET_RANGE);
	while(rc == MDB_SUCCESS){
		uint64_t current;
		if(key.mv_size != sizeof(current) || value.mv_size != sizeof(uint64_t)){
			n = SIZE_MAX;
			break;
		}
		memcpy(&current,key.mv_data,sizeof(current));
		if(current > hi) break;
		if(n == cap){
			n++;
			break;
		}
		out[n].key = current;
		memcpy(&out[n].value,value.mv_data,sizeof(out[n].value));
		n++;
		rc = mdb_cursor_get(cursor,&key,&value,MDB_NEXT);
	}
	mdb_cursor_close(cursor);
	return rc == MDB_SUCCESS || rc == MDB_NOTFOUND ? n : SIZE_MAX;
}

bool olaf_db_find_single(Olaf_DB * olaf_db,uint64_t start_key,uint64_t stop_key){
	uint64_t results[1];
	return 0 != olaf_db_find(olaf_db,start_key,stop_key,results,1);
}

size_t olaf_db_find(Olaf_DB * olaf_db,uint64_t start_key,uint64_t stop_key, uint64_t * results, size_t results_size){
	//fprintf(stderr,"start key: %u stop key: %u \n",start_key,stop_key);
	int rc;
	size_t number_of_results = 0;
	MDB_cursor *cursor;
	MDB_val mdb_key, mdb_value;

	e(mdb_cursor_open(olaf_db->txn, olaf_db->dbi_fps, &cursor));

	mdb_key.mv_size = sizeof(uint64_t);
	mdb_key.mv_data = &start_key;

	uint64_t s = 0;
	mdb_value.mv_size = sizeof(uint64_t);
	mdb_value.mv_data = &s;

	size_t result_index = 0;

	//Position at first key greater than or equal to specified key.
	rc = mdb_cursor_get(cursor, &mdb_key, &mdb_value, MDB_SET_RANGE );

	//query
	do {

		uint64_t keyInt = *((uint64_t *) (mdb_key.mv_data));
		uint64_t valueInt = *((uint64_t *) (mdb_value.mv_data));

		if( keyInt > stop_key) break;

		//fprintf(stderr,"Found key:  %p %llu, value: %p  %llu \n",mdb_key.mv_data,keyInt,mdb_value.mv_data,valueInt);

		if(result_index >= results_size){
			//warn only once!
			if(!olaf_db->warning_given){
				olaf_db->warning_given = true;
				fprintf(stderr,"Warning: Results full, expected less than %zu hash collisions, configure config->maxDBCollisions to a higher number for larger indexex \n",results_size);
			}
			break;
		}

		//ignore empty results, currently unsure why these
		//are present: check DB API call order to verify 
		if(valueInt != 0){
			results[result_index] = valueInt;
			result_index++;
			number_of_results = result_index; 
		}

		rc = mdb_cursor_get(cursor, &mdb_key, &mdb_value, MDB_NEXT_DUP );
		if(rc == MDB_NOTFOUND ){
			//printf("No Next Dup for key:  %p %llu \n",mdb_key.mv_data,keyInt);
			rc = mdb_cursor_get(cursor, &mdb_key, &mdb_value, MDB_NEXT);
		}

	} while (rc == 0);

	mdb_cursor_close(cursor);

	//fprintf(stderr,"start key: %llu stop key: %llu  results %zu \n",start_key,stop_key,number_of_results);

	return number_of_results;
}

static bool olaf_db_size(Olaf_DB *olaf_db, uint64_t *bytes){
	size_t size = strlen(olaf_db->mdb_folder) + sizeof("/data.mdb");
	char *path = malloc(size);
	if(!path) return false;
	//Inspect the file without opening/closing an additional DB descriptor.
	bool ok = false;
#ifdef _WIN32
	snprintf(path,size,"%s\\data.mdb",olaf_db->mdb_folder);
	WIN32_FILE_ATTRIBUTE_DATA info;
	ok = GetFileAttributesExA(path,GetFileExInfoStandard,&info);
	if(ok)
		*bytes = ((uint64_t) info.nFileSizeHigh << 32) | info.nFileSizeLow;
#else
	snprintf(path,size,"%s/data.mdb",olaf_db->mdb_folder);
	struct stat info;
	ok = stat(path,&info) == 0 && info.st_size >= 0;
	if(ok) *bytes = (uint64_t)info.st_size;
#endif
	free(path);
	return ok;
}

bool olaf_db_storage(Olaf_DB *db, Olaf_DB_Storage *out){
	MDB_stat stats;
	if(!db || !out || mdb_stat(db->txn, db->dbi_fps, &stats) != MDB_SUCCESS) return false;
	if(!olaf_db_size(db, &out->file_bytes)) return false;
	out->entries = stats.ms_entries;
	out->page_size = stats.ms_psize;
	out->depth = stats.ms_depth;
	return true;
}

/** @cond INTERNAL */
void olaf_db_stats_verbose(Olaf_DB * olaf_db){
	int rc;
	MDB_cursor *cursor;
	MDB_val mdb_key, mdb_value;

	e(mdb_cursor_open(olaf_db->txn, olaf_db->dbi_fps, &cursor));

	uint64_t key = 0;
	mdb_key.mv_size = sizeof(uint64_t);
	mdb_key.mv_data = &key;

	uint64_t value;
	mdb_value.mv_size = sizeof(uint64_t);
	mdb_value.mv_data = &value;

	//Position at first key greater than or equal to specified key.
	rc = mdb_cursor_get(cursor, &mdb_key, &mdb_value, MDB_SET_RANGE);

	if(rc != 0){
		printf("Total fingerprints:\t%u\n",0);
		return;
	}

	uint64_t number_of_fps = 0;

	printf("  key  \tduration(s)\tPrints(#)\tPrints(#/s)\tpath\n");
	//query
	do {
		uint64_t hash = *((uint64_t *) (mdb_key.mv_data));
		uint64_t val = *((uint64_t *) (mdb_value.mv_data));

		uint32_t ref_t1 = (uint32_t) (val >> 32);
		uint32_t ref_id = (uint32_t) val;

		number_of_fps++;
		printf("%12"PRIu64"\t%12"PRIu64": [%8d,%8d]\n",number_of_fps,hash,ref_id,ref_t1);
		
		rc = mdb_cursor_get(cursor, &mdb_key, &mdb_value, MDB_NEXT_DUP );
		if(rc == MDB_NOTFOUND ){
			rc = mdb_cursor_get(cursor, &mdb_key, &mdb_value, MDB_NEXT);
		}
	} while (rc == 0);
	printf("Total fingerprints:\t%"PRIu64"\n",number_of_fps);
}
/** @endcond */

void olaf_db_stats(Olaf_DB * olaf_db,bool verbose){
	if(verbose){
		olaf_db_stats_verbose(olaf_db);
	}
	olaf_db_print_stats(olaf_db, true);
}

void olaf_db_print_stats(Olaf_DB * olaf_db, bool include_files){

	/* Get a database statistics */
	MDB_stat stats;
	int err = mdb_stat(olaf_db->txn, olaf_db->dbi_fps, &stats);
	if (err == MDB_SUCCESS) {
		printf("[MDB database statistics]\n");
		printf("=========================\n");
		printf("> Size of database page:        %u\n", stats.ms_psize);
		printf("> Depth of the B-tree:          %u\n", stats.ms_depth);
		printf("> Number of items in databases: %d\n", (int)stats.ms_entries);
		uint64_t bytes = 0;
		olaf_db_size(olaf_db, &bytes);
		printf("> File size of the databases:   %" PRIu64 "MB\n", bytes / (1024 * 1024));
		printf("=========================\n\n");

		olaf_db_stats_meta_data(olaf_db,include_files);
	} else {
		fprintf(stderr, "Can't retrieve the database statistics: %s\n", mdb_strerror(err));
	}
}

//End the transaction before releasing its environment reference.
// A partial last row is a truncated cache, even when its prefix parses.
static bool cache_line(FILE *fp,char *line,int size){
	if(!fgets(line,size,fp)) return false;
	size_t n = strlen(line);
	if(!n || line[n-1] != '\n') return false;
	line[--n] = 0;
	if(n && line[n-1] == '\r') line[n-1] = 0;
	return true;
}

static bool cache_row(char *line,bool full,uint64_t *key,uint64_t *time){
	int columns = full ? 10 : 2;
	for(int i=0;i<columns;i++){
		while(*line == ' ' || *line == '\t') line++;
		if(*line < '0' || *line > '9') return false;
		if(i && i%3 == 0){
			double magnitude = strtod(line,&line);
			if(!isfinite(magnitude)) return false;
		}else{
			errno = 0;
			uint64_t value = strtoull(line,&line,10);
			if(errno || (i && value > UINT32_MAX)) return false;
			if(i == 0) *key = value;
			if(i == 1) *time = value;
		}
		while(*line == ' ' || *line == '\t') line++;
		if(i+1 == columns) return *line == 0;
		if(*line++ != ',') return false;
	}
	return false;
}

bool olaf_db_import(Olaf_DB *db,const char *path,uint32_t id,uint64_t expected_count){
	if(!db || db->readonly || !path) return false;
	FILE *fp = fopen(path,"rb");
	if(!fp) return false;
	char line[512];
	bool ok = cache_line(fp,line,sizeof(line));
	bool full = ok && !strcmp(line,"fp_hash, t1, f1, m1, t2, f2, m2, t3, f3, m3");
	ok = ok && (full || !strcmp(line,"fp_hash, t1"));
	for(uint64_t row=0;ok && row<expected_count;row++){
		uint64_t key=0,time=0;
		ok = cache_line(fp,line,sizeof(line)) && cache_row(line,full,&key,&time);
		if(!ok) break;
		uint64_t value = (time<<32) | id;
		MDB_val k = {sizeof(key),&key}, v = {sizeof(value),&value};
		pthread_mutex_lock(&db->shared->snapshots);
		int rc = mdb_put(db->txn,db->dbi_fps,&k,&v,0);
		pthread_mutex_unlock(&db->shared->snapshots);
		ok = rc == MDB_SUCCESS;
	}
	ok = ok && fgetc(fp) == EOF && !ferror(fp);
	return fclose(fp) == 0 && ok;
}

static void olaf_db_finish(Olaf_DB *olaf_db,bool commit){
	pthread_mutex_lock(&olaf_db->shared->snapshots);
	int status = 0;
	if(!commit || olaf_db->readonly) mdb_txn_abort(olaf_db->txn);
	else status = mdb_txn_commit(olaf_db->txn);
	pthread_mutex_unlock(&olaf_db->shared->snapshots);
	if(!olaf_db->readonly) pthread_mutex_unlock(&olaf_db->shared->writer);
	//Commit consumes the transaction even on failure; never abort it again.
	if(status) fprintf(stderr,"Database commit failed for '%s'\n",olaf_db->mdb_folder);
	olaf_db_environment_release(olaf_db->shared);
	free(olaf_db);
	e_ctx(status,"mdb_txn_commit",NULL);
}

void olaf_db_destroy(Olaf_DB *db){
	olaf_db_finish(db,true);
}

void olaf_db_abort(Olaf_DB *db){
	olaf_db_finish(db,false);
}

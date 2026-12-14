// SPDX-License-Identifier: AGPL-3.0-or-later
/** @file scale_snapshot.c
 *  @brief Copy one historical set of recording IDs from a read-only robust index.
 */
#include "lmdb.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define CHECK(call) do { int rc_=(call); if (rc_) { \
    fprintf(stderr,"%s: %s\n",#call,mdb_strerror(rc_)); return 1; } } while (0)

static uint32_t ids[16384];
static int occupied[16384];

static size_t slot(uint32_t id) {
    size_t i=(id*2654435761u)>>18;
    while (occupied[i] && ids[i]!=id) i=(i+1)%16384;
    return i;
}

int main(int argc,char **argv) {
    if (argc!=3) return 2;
    unsigned n;
    if (scanf("%u",&n)!=1 || n>5000 || !n) return 2;
    for (unsigned j=0;j<n;++j) {
        uint32_t id;
        if (scanf("%"SCNu32,&id)!=1) return 2;
        size_t i=slot(id);
        if (occupied[i]) return 2;
        occupied[i]=1;
        ids[i]=id;
    }
    if (mkdir(argv[2],0700)) { perror(argv[2]); return 3; }
    MDB_env *env[2];
    MDB_txn *txn[2];
    for (int i=0;i<2;++i) {
        CHECK(mdb_env_create(&env[i]));
        CHECK(mdb_env_set_maxdbs(env[i],3));
        CHECK(mdb_env_set_mapsize(env[i],UINT64_C(1)<<40));
        CHECK(mdb_env_open(env[i],argv[i+1],i ? 0 : MDB_RDONLY,0600));
        CHECK(mdb_txn_begin(env[i],NULL,i ? 0 : MDB_RDONLY,&txn[i]));
    }
    const char *names[]={"olaf_profile","olaf_resource_map","olaf_fingerprints"};
    for (int table=0;table<3;table++) {
        MDB_dbi src,dst;
        MDB_cursor *cur;
        unsigned flags;
        CHECK(mdb_dbi_open(txn[0],names[table],0,&src));
        CHECK(mdb_dbi_flags(txn[0],src,&flags));
        CHECK(mdb_dbi_open(txn[1],names[table],flags|MDB_CREATE,&dst));
        CHECK(mdb_cursor_open(txn[0],src,&cur));
        MDB_val key,value;
        int rc=mdb_cursor_get(cur,&key,&value,MDB_FIRST);
        uint64_t count=0,last=0;
        while (!rc) {
            uint32_t id=0;
            uint64_t hash=0;
            if (table==1) {
                if (key.mv_size!=sizeof(id)) return 4;
                memcpy(&id,key.mv_data,sizeof(id));
            } else if (table==2) {
                uint64_t occurrence;
                if (key.mv_size!=8 || value.mv_size!=8) return 4;
                memcpy(&hash,key.mv_data,8);
                memcpy(&occurrence,value.mv_data,8);
                id=(uint32_t)occurrence;
            }
            if (!table || occupied[slot(id)]) {
                unsigned append=(table==2 && count && hash==last) ? MDB_APPENDDUP : MDB_APPEND;
                CHECK(mdb_put(txn[1],dst,&key,&value,append));
                count++;
                last=hash;
            }
            rc=mdb_cursor_get(cur,&key,&value,MDB_NEXT);
        }
        if (rc!=MDB_NOTFOUND) CHECK(rc);
        if ((table==1 && count!=n) || !count) return 5;
        printf("%s %"PRIu64"\n",names[table],count);
        mdb_cursor_close(cur);
    }
    CHECK(mdb_txn_commit(txn[1]));
    mdb_txn_abort(txn[0]);
    mdb_env_close(env[1]);
    mdb_env_close(env[0]);
    return 0;
}

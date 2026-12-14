// SPDX-License-Identifier: AGPL-3.0-or-later
// Read-only occupancy of ordered robust keys and their invariant prefixes.
#include "lmdb.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define CHECK(call) do { int rc_=(call); if (rc_) { \
    fprintf(stderr,"%s: %s\n",#call,mdb_strerror(rc_)); return 1; } } while (0)

struct Summary { uint64_t groups, shared, largest, pairs; };

static void record(struct Summary *s, uint64_t n) {
    if (!n) return;
    s->groups++;
    s->shared += n>1;
    if (s->largest<n) s->largest=n;
    s->pairs += n*(n-1)/2;
}

static void output(struct Summary s) {
    printf("{\"distinct\":%"PRIu64",\"shared\":%"PRIu64",\"max\":%"PRIu64
           ",\"pairs\":%"PRIu64"}",s.groups,s.shared,s.largest,s.pairs);
}

int main(int argc, char **argv) {
    if (argc!=2) return 2;
    MDB_env *env;
    MDB_txn *txn;
    MDB_dbi db;
    MDB_cursor *cursor;
    CHECK(mdb_env_create(&env));
    CHECK(mdb_env_set_maxdbs(env,4));
    CHECK(mdb_env_set_mapsize(env,UINT64_C(1)<<40));
    CHECK(mdb_env_open(env,argv[1],MDB_RDONLY,0));
    CHECK(mdb_txn_begin(env,NULL,MDB_RDONLY,&txn));
    CHECK(mdb_dbi_open(txn,"olaf_fingerprints",0,&db));
    CHECK(mdb_cursor_open(txn,db,&cursor));
    MDB_val k,v;
    uint64_t last=0, size=0, total=0;
    struct Summary full={0}, geometry={0};
    int status=mdb_cursor_get(cursor,&k,&v,MDB_FIRST);
    while (!status) {
        uint64_t key;
        if (k.mv_size!=sizeof(key)) return 3;
        memcpy(&key,k.mv_data,sizeof(key));
        size_t count;
        CHECK(mdb_cursor_count(cursor,&count));
        record(&full,count);
        total+=count;
        if (last!=(key>>19)) {
            record(&geometry,size);
            last=key>>19;
            size=0;
        }
        size+=count;
        status=mdb_cursor_get(cursor,&k,&v,MDB_NEXT_NODUP);
    }
    if (status!=MDB_NOTFOUND) CHECK(status);
    record(&geometry,size);
    printf("{\"occurrences\":%"PRIu64",\"full\":",total);
    output(full);
    printf(",\"geometry\":");
    output(geometry);
    puts("}");
    mdb_cursor_close(cursor);
    mdb_txn_abort(txn);
    mdb_env_close(env);
    return 0;
}

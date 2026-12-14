// SPDX-License-Identifier: AGPL-3.0-or-later
// Replay a fingerprint stream against a historical prefix of a growing index.
// Link the production geometry code against this filtered read-only range scan.
#include "lmdb.h"
#include "olaf_geometry.h"
#include <stdio.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

struct Olaf_DB {
    MDB_cursor *cursor;
    uint32_t ids[16384];
    bool occupied[16384];
};

static size_t slot(struct Olaf_DB *db, uint32_t id) {
    size_t i=(id*2654435761u)>>18;
    while (db->occupied[i] && db->ids[i]!=id) i=(i+1)%16384;
    return i;
}

size_t olaf_db_range(Olaf_DB *db,uint64_t lo,uint64_t hi,struct Olaf_DB_Hit *out,size_t cap) {
    MDB_val k={sizeof(lo),&lo},v;
    size_t n=0;
    int rc=mdb_cursor_get(db->cursor,&k,&v,MDB_SET_RANGE);
    while (!rc) {
        uint64_t key,value;
        if (k.mv_size!=8 || v.mv_size!=8) return SIZE_MAX;
        memcpy(&key,k.mv_data,8);
        if (key>hi) break;
        memcpy(&value,v.mv_data,8);
        if (db->occupied[slot(db,(uint32_t)value)]) {
            if (n==cap) return cap+1;
            out[n++]=(struct Olaf_DB_Hit){key,value};
        }
        rc=mdb_cursor_get(db->cursor,&k,&v,MDB_NEXT);
    }
    return rc && rc!=MDB_NOTFOUND ? SIZE_MAX : n;
}

int main(int argc,char **argv) {
    enum Olaf_Lookup lookup=OLAF_LOOKUP_BROAD;
    if (argc==3) {
        if (!strcmp(argv[2],"--anchor-window")) lookup=OLAF_LOOKUP_ANCHOR_WINDOW;
        else if (!strcmp(argv[2],"--exact-geometry")) lookup=OLAF_LOOKUP_EXACT_GEOMETRY;
        else if (!strcmp(argv[2],"--ratio-window")) lookup=OLAF_LOOKUP_RATIO_WINDOW;
        else if (!strcmp(argv[2],"--adaptive")) lookup=OLAF_LOOKUP_ADAPTIVE;
        else return 2;
    } else if (argc!=2) return 2;
    MDB_env *env;
    MDB_txn *txn;
    MDB_dbi dbi;
    struct Olaf_DB db={0};
    if (mdb_env_create(&env) || mdb_env_set_maxdbs(env,4) ||
        mdb_env_set_mapsize(env,UINT64_C(1)<<40) ||
        mdb_env_open(env,argv[1],MDB_RDONLY,0) ||
        mdb_txn_begin(env,NULL,MDB_RDONLY,&txn) ||
        mdb_dbi_open(txn,"olaf_fingerprints",0,&dbi) ||
        mdb_cursor_open(txn,dbi,&db.cursor)) return 3;
    unsigned n;
    if (scanf("%u",&n)!=1 || n>5000) return 4;
    for (unsigned j=0;j<n;j++) {
        uint32_t id;
        if (scanf("%"SCNu32,&id)!=1) return 4;
        size_t i=slot(&db,id);
        if (db.occupied[i]) return 5;
        db.ids[i]=id;
        db.occupied[i]=true;
    }
    Olaf_Alignment *a=olaf_alignment_new(&db,4,24,0);
    if (!olaf_alignment_set_lookup(a,lookup)) return 8;
    uint64_t key,prints=0;
    uint32_t t;
    int rc;
    while ((rc=scanf("%"SCNu64" %"SCNu32,&key,&t))==2) {
        if (!olaf_alignment_add(a,key,t)) return 6;
        prints++;
    }
    if (rc!=EOF || !prints) return 7;
    struct Olaf_Alignment_Stats s=olaf_alignment_stats(a);
    printf("%"PRIu64" %"PRIu64" %"PRIu64" %"PRIu64" %"PRIu64"\n",
           prints,s.scans,s.suppressed_ranges,s.hits,s.dropped_hits);
    struct Olaf_Alignment_Result best;
    size_t count=olaf_alignment_results(a,&best,1);
    if (count==SIZE_MAX) return 9;
    if (count && best.count>=6 && best.score>=0.05)
        printf("%"PRIu32" %.12g\n",best.id,best.offset*0.008);
    olaf_alignment_destroy(a);
    mdb_cursor_close(db.cursor);
    mdb_txn_abort(txn);
    mdb_env_close(env);
    return 0;
}

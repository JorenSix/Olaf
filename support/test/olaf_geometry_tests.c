// SPDX-License-Identifier: AGPL-3.0-or-later
// Unit test with a brute-force range oracle; link without the LMDB backend.
#include "olaf_geometry.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

struct Olaf_DB {
    struct Olaf_DB_Hit rows[2048];
    size_t n;
    bool fail;
};

size_t olaf_db_range(Olaf_DB *db, uint64_t lo, uint64_t hi, struct Olaf_DB_Hit *out, size_t cap) {
    if (db->fail) return SIZE_MAX;
    assert(lo<=hi);
    size_t n=0;
    for (size_t i=0;i<db->n;++i) {
        struct Olaf_DB_Hit item=db->rows[i];
        if (item.key<lo || item.key>hi) continue;
        if (n==cap) return cap+1;
        out[n++]=item;
    }
    return n;
}

static bool index_key(void *ctx,uint64_t key,uint32_t time) {
    Olaf_DB *db=ctx;
    assert(db->n<2048);
    db->rows[db->n++]=(struct Olaf_DB_Hit){key,((uint64_t)time<<32)|42};
    return true;
}

static uint64_t encode(int a,int b,int c,int middle,int span) {
    uint64_t key;
    struct Olaf_Triplet t={a,b,c,middle,span};
    assert(olaf_triplet_encode(&t,&key));
    return key;
}

static void packing(void) {
    uint64_t k=encode(30,42,35,15,40);
    assert(k>>19 == encode(33,45,38,12,32)>>19);
    assert(k == ((UINT64_C(517)<<37)|(UINT64_C(1043)<<26)|(24<<19)|(30<<10)|40));
    struct Olaf_Triplet out;
    assert(olaf_triplet_decode(k,&out));
    assert(out.a==30 && out.b==42 && out.c==35 && out.middle==15 && out.span==40);
    assert(!olaf_triplet_decode(k|(UINT64_C(1)<<47),&out));
    assert(!olaf_triplet_decode(k^(1<<26),&out));
    assert(!olaf_triplet_decode(0,&out));
    assert(!olaf_triplet_encode(&(struct Olaf_Triplet){0,1,2,2,2},&k));
    assert(!olaf_triplet_encode(&(struct Olaf_Triplet){0,1,2,1,1024},&k));
    assert(!olaf_triplet_encode(&(struct Olaf_Triplet){0,1,512,1,2},&k));
    for (int span=2;span<1024;++span) {
        for (int m=1;m<span;++m) {
            assert(olaf_triplet_decode(encode(0,511,0,m,span),&out));
            assert(abs(out.middle-m)<=8 && out.span==span);
        }
    }
}

static void extraction(int strategy) {
    struct Olaf_DB db={0};
    Olaf_Geometry *g=olaf_geometry_new(strategy,24,index_key,&db);
    assert(g);
    for (int i=0;i<10;++i) {
        assert(olaf_geometry_peak(g,i*100,30,1));
        assert(olaf_geometry_peak(g,i*100,30,1));
        assert(olaf_geometry_peak(g,i*100+15,42,2));
        if (strategy!=2) assert(olaf_geometry_peak(g,i*100+30,35,3));
    }
    assert(olaf_geometry_flush(g));
    assert(db.n==10);
    assert(!olaf_geometry_peak(g,1000,30,1));
    olaf_geometry_destroy(g);
    if (strategy==2) assert(db.rows[0].key==((30u<<20)|(524u<<10)|15));
    if (strategy==4) assert(db.rows[0].key==encode(30,42,35,15,30));
    Olaf_Alignment *a=olaf_alignment_new(&db,strategy,24,5);
    for (int i=0;i<10;++i) assert(olaf_alignment_add(a,db.rows[0].key,20+i*100));
    struct Olaf_Alignment_Result best;
    assert(olaf_alignment_results(a,&best,1)==1);
    assert(best.id==42 && best.count==10 && best.offset==-20);
    assert(olaf_alignment_add(a,db.rows[0].key,6000));
    assert(olaf_alignment_results(a,&best,1)==1 && best.count==1);
    olaf_alignment_destroy(a);
}

static void query_fanout(void) {
    uint64_t ranked[10];
    assert(!olaf_geometry_query_new(36,0,index_key,NULL));
    assert(!olaf_geometry_query_new(36,11,index_key,NULL));
    for (int k=10;k>=0;k--) {
        struct Olaf_DB db={0};
        Olaf_Geometry *g=k ? olaf_geometry_query_new(36,k,index_key,&db)
                           : olaf_geometry_new(4,36,index_key,&db);
        assert(g);
        for (int i=0;i<10;i++) assert(olaf_geometry_peak(g,i*5,i,1+i));
        assert(olaf_geometry_flush(g));
        size_t n=0;
        while (n<db.n && (db.rows[n].value>>32)==0) {
            assert(n<10);
            if (k==10) ranked[n]=db.rows[n].key;
            else assert(db.rows[n].key==ranked[n]);
            n++;
        }
        assert(n==(size_t)(k ? k : 5));
        olaf_geometry_destroy(g);
    }
}

static void alignment(int scale,int shift) {
    struct Olaf_DB db={0};
    Olaf_Alignment *a=olaf_alignment_new(&db,4,24,5);
    assert(a);
    for (int i=0;i<20;++i) {
        uint32_t t=500+i*100;
        uint64_t ref=encode(30,42,35,2*scale,4*scale);
        assert(index_key(&db,ref,t*scale/10-150));
        db.rows[db.n++]=(struct Olaf_DB_Hit){ref,((uint64_t)(500+i*150)<<32)|15};
    }
    for (int i=0;i<20;++i) {
        uint64_t q=encode(30+shift,42+shift,35+shift+(i%2),20,40);
        for (int j=0;j<3;++j) assert(olaf_alignment_add(a,q,500+i*100));
    }
    struct Olaf_Alignment_Result out[2];
    assert(olaf_alignment_results(a,out,2)==2);
    assert(out[0].count==20 && out[0].id==42 && out[1].id==15);
    assert(fabs(out[0].time_factor-scale/10.0)<1e-6);
    assert(fabs(out[0].offset+150)<1e-6);
    assert(fabs(24*log2(out[0].pitch_factor)-shift)<0.5);
    assert(out[0].score>0.5);
    assert(olaf_alignment_stats(a).scans<=60*15);
    olaf_alignment_destroy(a);
}

/* More than 65,536 plausible hits. Only the first anchors support the
 * target. A FIFO alone loses every one of them before the final query. */
static void pressure(void) {
    struct Olaf_DB db={0};
    uint64_t k=encode(30,42,35,20,40);
    Olaf_Alignment *a=olaf_alignment_new(&db,4,24,5);
    assert(a);
    for (uint32_t i=0;i<150;i++) {
        db.n=0;
        if (i<15) assert(index_key(&db,k,100+i*10));
        for (uint32_t j=0;j<512;j++) {
            uint32_t id=1000+i*512+j;
            db.rows[db.n++]=(struct Olaf_DB_Hit){k,((uint64_t)i*10<<32)|id};
        }
        assert(olaf_alignment_add(a,k,i*10));
    }
    assert(olaf_alignment_stats(a).dropped_hits>0);
    struct Olaf_Alignment_Result best;
    assert(olaf_alignment_results(a,&best,1)==1);
    assert(best.id==42 && best.count==15 && best.offset==100);
    olaf_alignment_destroy(a);
}

static void anchor_window(void) {
    for (int band=0;band<=511;band+=511) {
        struct Olaf_DB db={0};
        int other=band==0 ? 511 : 0;
        int near=band==0 ? 5 : 506;
        for (int i=0;i<1025;i++)
            assert(index_key(&db,encode(other,other,other,20,40),i));
        assert(index_key(&db,encode(near,near,near,20,40),37));
        uint64_t query=encode(band,band,band,20,40);
        Olaf_Alignment *a=olaf_alignment_new(&db,4,24,5);
        assert(olaf_alignment_use_anchor_window(a));
        assert(olaf_alignment_add(a,query,0));
        assert(!olaf_alignment_use_anchor_window(a));
        struct Olaf_Alignment_Stats stats=olaf_alignment_stats(a);
        assert(stats.hits==1 && !stats.suppressed_ranges && stats.scans==35);
        struct Olaf_Alignment_Result best;
        assert(olaf_alignment_results(a,&best,1)==1 && best.offset==37);
        olaf_alignment_destroy(a);
    }
}

static void exact_geometry(void) {
    struct Olaf_DB db={0};
    assert(index_key(&db,encode(30,42,35,22,44),60));
    assert(index_key(&db,encode(30,42,36,22,44),61));
    assert(index_key(&db,encode(30,42,35,23,44),62));
    Olaf_Alignment *a=olaf_alignment_new(&db,4,24,5);
    assert(olaf_alignment_use_exact_geometry(a));
    assert(olaf_alignment_add(a,encode(33,45,38,20,40),0));
    struct Olaf_Alignment_Stats stats=olaf_alignment_stats(a);
    assert(stats.scans==1 && stats.hits==1);
    assert(!olaf_alignment_use_exact_geometry(a));
    olaf_alignment_destroy(a);

    assert(index_key(&db,encode(30,42,35,21,44),63));
    assert(index_key(&db,encode(30,42,35,24,44),64));
    assert(index_key(&db,encode(27,39,32,22,44),65));
    a=olaf_alignment_new(&db,4,24,5);
    assert(!olaf_alignment_set_lookup(a,(enum Olaf_Lookup)99));
    assert(olaf_alignment_set_lookup(a,OLAF_LOOKUP_RATIO_WINDOW));
    assert(olaf_alignment_add(a,encode(33,45,38,20,40),0));
    stats=olaf_alignment_stats(a);
    assert(stats.scans==3 && stats.hits==3);
    assert(!olaf_alignment_set_lookup(a,OLAF_LOOKUP_BROAD));
    /* Ratios 0 and 64 each have only one neighbor. */
    assert(olaf_alignment_add(a,encode(33,45,38,1,200),1));
    assert(olaf_alignment_add(a,encode(33,45,38,199,200),2));
    assert(olaf_alignment_stats(a).scans==7);
    olaf_alignment_destroy(a);
}

static void adaptive(void) {
    uint64_t center=encode(30,42,35,20,40);
    uint64_t neighbor=encode(30,42,36,20,40);
    struct Olaf_DB db={0};
    assert(index_key(&db,neighbor,1));
    for (int n=0;n<=1025;n++) {
        if (n) assert(index_key(&db,center,n+1));
        if (n!=0 && n!=7 && n!=8 && n!=1025) continue;
        Olaf_Alignment *a=olaf_alignment_new(&db,4,24,5);
        assert(olaf_alignment_set_lookup(a,OLAF_LOOKUP_ADAPTIVE));
        assert(olaf_alignment_add(a,center,0));
        struct Olaf_Alignment_Stats stats=olaf_alignment_stats(a);
        /* Sparse shapes include exactly one copy of the center cell.
         * Suppressed ranges must not trigger extra scans. */
        assert(stats.scans==(n<8 ? 21 : 3));
        assert(stats.suppressed_ranges==(n==1025));
        assert(stats.hits==(uint64_t)(n==1025 ? 0 : n+(n<8)));
        olaf_alignment_destroy(a);
    }
}

static void bounded(void) {
    struct Olaf_DB db={0};
    uint64_t key=encode(30,42,35,20,40);
    for (int i=0;i<1025;i++)
        assert(index_key(&db,encode(30,42,35,40,80),i));
    assert(index_key(&db,key,123));
    for (int b=24;b<=96;b*=2) {
        Olaf_Alignment *a=olaf_alignment_new(&db,4,b,5);
        assert(a && olaf_alignment_set_lookup(a,OLAF_LOOKUP_BOUNDED));
        assert(olaf_alignment_add(a,key,0));
        struct Olaf_Alignment_Stats s=olaf_alignment_stats(a);
        assert(s.suppressed_ranges==1 && s.scans<=21);
        assert(s.hits==(b==24 ? 1 : 0));
        struct Olaf_Alignment_Result hit;
        if (b==24) assert(olaf_alignment_results(a,&hit,1)==1 && hit.offset==123);
        olaf_alignment_destroy(a);
    }
}

static void collisions(void) {
    struct Olaf_DB db={0};
    uint64_t k=encode(30,42,35,20,40);
    for (int i=0;i<1500;++i) assert(index_key(&db,k,i));
    Olaf_Alignment *a=olaf_alignment_new(&db,4,24,5);
    assert(olaf_alignment_add(a,k,0));
    assert(olaf_alignment_stats(a).suppressed_ranges==1);
    struct Olaf_Alignment_Result out;
    assert(!olaf_alignment_results(a,&out,1));
    db.fail=true;
    assert(!olaf_alignment_add(a,k,1));
    olaf_alignment_destroy(a);
}

/* Two copies of the same ten query anchors, with distinct shapes per
 * anchor. Omit middle votes so both support spans still cover the query. */
static void repeated(uint32_t distance,int missing,double step,uint32_t minimum,bool expected) {
    struct Olaf_DB db={0};
    Olaf_Alignment *a=olaf_alignment_new(&db,OLAF_GEOMETRY_INVARIANT,24,5);
    assert(a);
    for (int i=0;i<10;i++) {
        uint64_t key=encode(30,42,35+i*3,20,40);
        assert(index_key(&db,key,500+i*100));
        if (i<4 || i>=4+missing) assert(index_key(&db,key,500+i*100+distance));
        for (int j=0;j<3;j++) assert(olaf_alignment_add(a,key,i*100));
    }
    struct Olaf_Alignment_Result best;
    assert(olaf_alignment_results_timed(a,&best,1,step,minimum)==1);
    assert(best.id==42 && best.offset==500 && best.count==10 && best.score==1);
    assert(best.ambiguous==expected);
    if (expected) {
        assert(best.alternative_offset==500+distance);
        assert(fabs(best.alternative_score-(10-missing)/10.0)<1e-8);
    }
    /* Checking a different timing policy must not mutate the live history. */
    assert(olaf_alignment_results(a,&best,1)==1);
    assert(best.ambiguous==(distance>16 && missing<=1));
    olaf_alignment_destroy(a);
}

int main(void) {
    packing();
    query_fanout();
    for (int i=2;i<=4;i++) extraction(i);
    alignment(9,-4);
    alignment(11,3);
    alignment(10,3);
    alignment(11,0);
    anchor_window();
    exact_geometry();
    adaptive();
    bounded();
    collisions();
    pressure();
    repeated(1177,0,0.008,6,true);
    repeated(1177,1,0.008,6,true);
    repeated(1177,2,0.008,6,false);
    repeated(1177,1,0.008,10,false);
    repeated(16,0,0.008,6,false);
    repeated(17,0,0.008,6,true);
    repeated(17,0,0.004,6,false);
    puts("Geometry tests passed");
}

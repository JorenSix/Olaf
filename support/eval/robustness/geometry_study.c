// SPDX-License-Identifier: AGPL-3.0-or-later
// Built by geometry_study.py. Only the matcher object redirects its range
// calls through traced_range, so the exact and approximate probes use the
// same production LMDB cursor and identical query fingerprints.
#include "olaf_geometry.h"
#include "olaf_spectral_frontend.h"
#include "olaf_log_peaks.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

struct Probe {
    unsigned long long scans, hits, suppressed, recovered;
    bool found;
};
static struct Probe exact, nearby;
static double expected;
static unsigned long long peaks, fingerprints;
static uint32_t id;
static Olaf_DB *db;

static size_t probe(struct Probe *p, Olaf_DB *database, uint64_t lo, uint64_t hi,
                    struct Olaf_DB_Hit *out, size_t cap) {
    size_t n = olaf_db_range(database,lo,hi,out,cap);
    assert(n != SIZE_MAX);
    p->scans++;
    if (n > cap) {
        p->suppressed++;
        return n;
    }
    p->hits += n;
    for (size_t i=0; i<n; i++) {
        if ((uint32_t)out[i].value == 11266 &&
            fabs((double)(out[i].value >> 32)-expected) <= 4) p->found = true;
    }
    return n;
}

size_t traced_range(Olaf_DB *database, uint64_t lo, uint64_t hi,
                    struct Olaf_DB_Hit *out, size_t cap) {
    return probe(&nearby,database,lo,hi,out,cap);
}

static double scale;
static bool emit(void *ctx,uint64_t key,uint32_t frame) {
    fingerprints++;
    if (id) {
        uint64_t value = ((uint64_t)frame << 32) | id;
        olaf_db_store(db,&key,&value,1);
        return true;
    }
    expected = 69.0/0.008 + scale*frame;
    struct Olaf_DB_Hit buffer[1024];
    uint64_t mask = (1ULL << 19)-1;
    exact.found = nearby.found = false;
    probe(&exact,db,key & ~mask,key | mask,buffer,1024);
    if (!olaf_alignment_add(ctx,key,frame)) return false;
    exact.recovered += exact.found;
    nearby.recovered += nearby.found;
    return true;
}

static bool peak(void *ctx,int64_t t,int f,float power) {
    peaks++;
    return olaf_geometry_peak(ctx,t,f,power);
}

int main(int argc,char **argv) {
    assert(argc == 5);
    int bands = atoi(argv[2]);
    id = (uint32_t)atoi(argv[3]);
    scale = atof(argv[4]);
    db = olaf_db_new(argv[1],id==0);
    Olaf_Alignment *alignment = id ? NULL : olaf_alignment_new(db,4,bands,5);
    Olaf_Geometry *geometry = olaf_geometry_new(4,bands,emit,alignment);
    Olaf_Spectral_Config cfg = {true,false,16000,128,bands,100,4000,440};
    Olaf_Spectral_Frontend *s = olaf_spectral_frontend_new(&cfg);
    assert(db && s && geometry && (id || alignment));
    Olaf_Log_Peaks *l = olaf_log_peaks_new(olaf_spectral_frontend_bin_count(s),9,24,0.00001f);
    assert(l);
    unsigned long long total = 0;
    for (;;) {
        float pcm[2048];
        size_t n = fread(pcm,sizeof(float),2048,stdin);
        assert(!ferror(stdin));
        total += n;
        assert(n ? olaf_spectral_frontend_feed(s,pcm,n) : olaf_spectral_frontend_flush(s));
        Olaf_Spectral_Frame frame;
        while (olaf_spectral_frontend_next(s,&frame)) {
            assert(olaf_log_peaks_feed(l,&frame,peak,geometry));
        }
        assert(!olaf_spectral_frontend_failed(s));
        if (!n) break;
    }
    assert(olaf_log_peaks_flush(l,peak,geometry));
    assert(olaf_geometry_flush(geometry));
    printf("%llu %llu %llu",total,peaks,fingerprints);
    if (alignment) {
        struct Olaf_Alignment_Stats stats = olaf_alignment_stats(alignment);
        assert(stats.hits==nearby.hits && stats.suppressed_ranges==nearby.suppressed);
        printf(" %llu %llu %llu %llu %llu %llu %llu %llu %llu",
               exact.scans,exact.hits,exact.suppressed,exact.recovered,
               nearby.scans,nearby.hits,nearby.suppressed,nearby.recovered,
               (unsigned long long)stats.dropped_hits);
    }
    puts("");
    olaf_geometry_destroy(geometry);
    olaf_alignment_destroy(alignment);
    olaf_log_peaks_destroy(l);
    olaf_spectral_frontend_destroy(s);
    olaf_db_destroy(db);
}

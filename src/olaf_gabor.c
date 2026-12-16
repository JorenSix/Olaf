// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_gabor.c
 *
 * @brief Desktop Gabor pipeline for files and live PCM streams.
 */

#include "olaf_gabor.h"
#ifdef OLAF_GABOR
#include <inttypes.h>
#include <time.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "olaf_log_peaks.h"

bool olaf_gabor_available(void) { return true; }

struct Olaf_Gabor_Sink {
    int mode;
    uint32_t id;
    Olaf_DB *db;
    FILE *cache;
    Olaf_Alignment *alignment;
    Olaf_Gabor_Stats *stats;
};

static bool emit(void *ctx,uint64_t key,uint32_t frame) {
    struct Olaf_Gabor_Sink *s=ctx;
    s->stats->fingerprints++;
    if (s->alignment) return olaf_alignment_add(s->alignment,key,frame);
    if (s->cache) return fprintf(s->cache,"%" PRIu64 ", %" PRIu32 "\n",key,frame)>0;
    uint64_t value=((uint64_t)frame<<32)|s->id;
    if (s->mode==OLAF_RUNNER_MODE_DELETE) olaf_db_delete(s->db,&key,&value,1);
    else olaf_db_store(s->db,&key,&value,1);
    return true;
}

/* Keep at most maxResults records between reports. For live streams this
 * represents the preceding report. For files it holds the best verified
 * window per recording, preserving early matches on long queries. */
struct Olaf_Gabor_Reports {
    struct Olaf_Alignment_Result *window, *kept;
    size_t count;
};

static bool better(struct Olaf_Alignment_Result x,struct Olaf_Alignment_Result y) {
    if (x.score!=y.score) return x.score>y.score;
    if (x.count!=y.count) return x.count>y.count;
    return x.id<y.id;
}

static void remember(struct Olaf_Gabor_Reports *reports,size_t cap,struct Olaf_Alignment_Result x) {
    struct Olaf_Alignment_Result *v=reports->kept;
    for (size_t i=0;i<reports->count;i++) {
        if (v[i].id!=x.id) continue;
        if (!better(x,v[i])) return;
        memmove(v+i,v+i+1,(--reports->count-i)*sizeof(*v));
        break;
    }
    if (reports->count==cap && !better(x,v[cap-1])) return;
    if (reports->count<cap) reports->count++;
    size_t pos=reports->count-1;
    while (pos && better(x,v[pos-1])) {
        v[pos]=v[pos-1];
        pos--;
    }
    v[pos]=x;
}

/* Compare predictions at a common local time. Direct offset comparisons
 * amplify tiny slope changes as a live session gets longer. */
static bool continuing(const struct Olaf_Gabor_Reports *reports,struct Olaf_Alignment_Result current,double step) {
    for (size_t i=0;i<reports->count;i++) {
        struct Olaf_Alignment_Result prior=reports->kept[i];
        if (prior.id!=current.id || prior.query_stop<current.query_start) continue;
        if (prior.query_stop==current.query_stop) return true;
        double drift=prior.offset-current.offset+
                     (prior.time_factor-current.time_factor)*prior.query_stop;
        if (fabs(drift*step)<=0.15 && fabs(prior.time_factor-current.time_factor)<=0.02 &&
            fabs(log2(prior.pitch_factor/current.pitch_factor))<=1.0/12.0) return true;
    }
    return false;
}

static void deliver(struct Olaf_Gabor_Sink *s,struct Olaf_Alignment_Result *r,Olaf_Gabor_Callback cb,double step) {
    Olaf_Resource_Metadata meta={0};
    olaf_db_find_meta_data(s->db,&r->id,&meta);
    cb(r,meta.path,step);
}

static bool report(struct Olaf_Gabor_Sink *s,const Olaf_Gabor_Config *g,const Olaf_Config *c,
                   Olaf_Gabor_Callback cb,struct Olaf_Gabor_Reports *reports,bool live,
                   int64_t frame,bool final) {
    struct Olaf_Alignment_Result *r=reports->window;
    const double step=(double)c->audioStepSize/c->audioSampleRate;
    size_t n=olaf_alignment_results_timed(s->alignment,r,c->maxResults,step,c->minMatchCount);
    if (n==SIZE_MAX) return false;
    size_t accepted=0;
    for (size_t i=0;i<n;i++) {
        if (!g->candidates && (r[i].count<(uint32_t)c->minMatchCount ||
            (g->strategy==4 && r[i].score<g->threshold))) continue;
        if (live) {
            /* Silence produces no anchors to drive the matcher's own aging. */
            if (c->keepMatchesFor>0 && (frame-r[i].query_stop)*step>c->keepMatchesFor)
                continue;
            if (!continuing(reports,r[i],step)) deliver(s,r+i,cb,step);
            r[accepted++]=r[i];
        } else {
            remember(reports,c->maxResults,r[i]);
        }
    }
    if (live) {
        memcpy(reports->kept,r,accepted*sizeof(*r));
        reports->count=accepted;
    } else if (final) {
        for (size_t i=0;i<reports->count;i++) deliver(s,reports->kept+i,cb,step);
    }
    return true;
}

bool olaf_gabor_run(const Olaf_Gabor_Config *g,const Olaf_Config *c,int mode,
                    const char *path,const char *id,Olaf_DB *db, FILE *cache,FILE *meta,
                    Olaf_Gabor_Callback cb,Olaf_Gabor_Stats *stats) {
    if (!c || !g || !stats || !id || c->audioSampleRate<=0 || c->audioStepSize<=0 ||
        (mode==OLAF_RUNNER_MODE_CACHE ? (!cache || !meta) : (!db || cache)) ||
        (mode==OLAF_RUNNER_MODE_QUERY && !cb)) return false;
    FILE *in=c->pcmRead ? NULL : path ? fopen(path,"rb") : stdin;
    if (!in && !c->pcmRead) return false;
    clock_t start=clock();
    *stats=(Olaf_Gabor_Stats){0};
    struct Olaf_Gabor_Sink s={mode,olaf_db_identifier_id(id,strlen(id)),db,cache,NULL,stats};
    Olaf_Spectral_Config sc={true,false,c->audioSampleRate,c->audioStepSize,
                             g->bands,g->low,g->high,g->reference};
    Olaf_Spectral_Frontend *front=olaf_spectral_frontend_new(&sc);
    Olaf_Log_Peaks *peaks=NULL;
    Olaf_Geometry *geometry=NULL;
    struct Olaf_Gabor_Reports reports={0};
    bool ok=false;
    if (!front || olaf_spectral_frontend_bin_count(front)>512) goto done;
    peaks=olaf_log_peaks_new(olaf_spectral_frontend_bin_count(front),
            c->filterSizeFrequency,c->filterSizeTime,c->minEventPointMagnitude);
    if (!peaks) goto done;
    if (mode==OLAF_RUNNER_MODE_QUERY) {
        s.alignment=olaf_alignment_new(db,g->strategy,g->bands,c->searchRange);
        if (g->lookup!=OLAF_LOOKUP_BROAD && !olaf_alignment_set_lookup(s.alignment,g->lookup)) goto done;
        reports.window=calloc(c->maxResults,sizeof(struct Olaf_Alignment_Result));
        reports.kept=calloc(c->maxResults,sizeof(struct Olaf_Alignment_Result));
        if (!s.alignment || !reports.window || !reports.kept || !c->maxResults) goto done;
    }
    int limit=s.alignment ? g->query_triplets : g->index_triplets;
    geometry=g->strategy==OLAF_GEOMETRY_INVARIANT && limit
        ? olaf_geometry_invariant_new(g->bands,limit,emit,&s)
        : olaf_geometry_new(g->strategy,g->bands,emit,&s);
    if (!geometry || (cache && fprintf(cache,"fp_hash, t1\n")<0)) goto done;
    int64_t total=0,last=0;
    const double cadence=(c->printResultEvery>0 ? c->printResultEvery : 3.0)*c->audioSampleRate;
    /* Same 3750-hop horizon as the geometric matcher. Advance by half
     * the history to retain support across adjacent window boundaries. */
    int64_t next_window=3750;
    for (;;) {
        float samples[2048];
        int n=c->pcmRead ? c->pcmRead(c->pcmContext,samples,2048) : (int)fread(samples,sizeof(float),2048,in);
        if (n<0 || n>2048 || (in && ferror(in))) goto done;
        total+=n;
        if (n ? !olaf_spectral_frontend_feed(front,samples,n) :
                !olaf_spectral_frontend_flush(front)) goto done;
        Olaf_Spectral_Frame frame;
        while (olaf_spectral_frontend_next(front,&frame)) {
            if (!olaf_log_peaks_feed(peaks,&frame,olaf_geometry_peak,geometry)) goto done;
            if (!s.alignment) continue;
            if (!path && frame.sample_time-last>=cadence) {
                if (!report(&s,g,c,cb,&reports,true,frame.frame_index,false)) goto done;
                last=frame.sample_time;
            } else if (path && frame.frame_index>=next_window) {
                if (!report(&s,g,c,cb,&reports,false,frame.frame_index,false)) goto done;
                next_window+=1875;
            }
        }
        if (olaf_spectral_frontend_failed(front)) goto done;
        if (!n) break;
    }
    if (!olaf_log_peaks_flush(peaks,olaf_geometry_peak,geometry) ||
        !olaf_geometry_flush(geometry)) goto done;
    stats->duration=(double)total/c->audioSampleRate;
    stats->cpu=(double)(clock()-start)/CLOCKS_PER_SEC;
    if (s.alignment) ok=report(&s,g,c,cb,&reports,!path,total/c->audioStepSize,true);
    else if (cache) ok=fflush(cache)==0 &&
        fprintf(meta,"path=%s\nduration=%.6f\nfingerprints=%zu\n",id,stats->duration,stats->fingerprints)>0 &&
        fflush(meta)==0;
    else {
        if (mode==OLAF_RUNNER_MODE_DELETE) olaf_db_delete_meta_data(db,&s.id);
        else {
            Olaf_Resource_Metadata data={0};
            snprintf(data.path,sizeof(data.path),"%s",id);
            data.duration=stats->duration;
            data.fingerprints=stats->fingerprints;
            olaf_db_store_meta_data(db,&s.id,&data);
        }
        ok=true;
    }
done:
    free(reports.window);
    free(reports.kept);
    olaf_geometry_destroy(geometry);
    olaf_alignment_destroy(s.alignment);
    olaf_log_peaks_destroy(peaks);
    olaf_spectral_frontend_destroy(front);
    if (path && in) fclose(in);
    return ok;
}
#else
bool olaf_gabor_available(void) { return false; }
bool olaf_gabor_run(const Olaf_Gabor_Config *g,const Olaf_Config *c,int mode,
                    const char *path,const char *id,Olaf_DB *db, FILE *cache,FILE *meta,
                    Olaf_Gabor_Callback cb,Olaf_Gabor_Stats *stats) {
    (void)g;(void)c;(void)mode;(void)path;(void)id;(void)db;
    (void)cache;(void)meta;(void)cb;(void)stats;
    return false;
}
#endif

// SPDX-License-Identifier: AGPL-3.0-or-later
// Private host harness. Input and output use native byte order.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/resource.h>
#include <time.h>
#include "olaf_fft_backend.h"
#include "olaf_features.h"
#include "olaf_window.h"

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec + t.tv_nsec*1e-9;
}

// One ordered record per peak or fingerprint, independent of batch boundaries.
typedef struct { uint64_t value; int32_t time, kind; } Record;

static void measure(uint32_t samples, int query, int pairs, int batch, int repeats) {
    float *pcm = calloc((size_t)samples+896,sizeof(float));
    float *out = malloc(batch*512*sizeof(float));
    const int frames = samples/128;
    const size_t limit = ((size_t)frames+1)*360;
    Record *events = malloc(limit*sizeof(Record));
    if (!pcm || !out || !events || fread(pcm+768,4,samples,stdin)!=samples) abort();
    double start = now();
    Olaf_Config *config = olaf_config_default();
    if (pairs) config->numberOfEPsPerFP = 2;
    Olaf_Feature_Reader reader = {0};
    size_t bytes = olaf_features_bytes(config);
    void *memory = malloc(bytes);
    Olaf_Features *stream = olaf_features_bind(memory,bytes,config,&reader);
    Backend *b = backend_new(batch,olaf_fft_window(1024),pcm,samples);
    if (!stream || !b) abort();
    double setup = now()-start;
    for (int rep=0; rep<repeats; rep++) {
        if (rep) {
            backend_destroy(b);
            b=backend_new(batch,olaf_fft_window(1024),pcm,samples);
        }
        reader=(Olaf_Feature_Reader){.power=true,.query=query};
        olaf_features_reset(stream,&reader);
        size_t used=0;
        double spectral=0;
        start=now();
        for (int first=0;;first+=batch) {
            int n=frames-first < batch ? frames-first : batch;
            double t=now();
            if (n) backend_power(b,first,n,out);
            spectral+=now()-t;
            reader.frames=out;
            reader.count=n;
            reader.closed=first+n==frames;
            Olaf_Feature_Batch data;
            Olaf_Status status;
            while ((status=olaf_features_next(stream,&data))==OLAF_READY) {
                if (used+data.peak_count+data.fingerprint_count>limit) abort();
                for (size_t j=0;j<data.peak_count;j++) {
                    struct eventpoint ep=data.peaks[j];
                    events[used++]=(Record){ep.frequencyBin,ep.timeIndex,0};
                }
                for (size_t j=0;j<data.fingerprint_count;j++) {
                    struct fingerprint f=data.fingerprints[j];
                    events[used++]=(Record){olaf_fp_extractor_hash(f),f.timeIndex1,1};
                }
            }
            if (status==OLAF_EOF) break;
            if (status!=OLAF_NEED_INPUT || reader.closed) abort();
        }
        double elapsed=now()-start;
        const Olaf_Feature_Totals *stats=olaf_features_totals(stream);
        if (stats->frames!=(size_t)frames) abort();
        struct rusage usage;
        getrusage(RUSAGE_SELF,&usage);
        printf("%.9f %.9f %.9f %ld %zu %zu %zu %zu\n",setup,spectral,elapsed,
               usage.ru_maxrss,used,stats->peaks,stats->peak_overflows,stats->fingerprint_overflows);
        if (rep==repeats-1) fwrite(events,sizeof(*events),used,stdout);
        fflush(stdout);
    }
    backend_destroy(b);
    olaf_config_destroy(config);
    free(memory); free(out); free(pcm); free(events);
}

int main(void) {
    uint32_t h[5];
    while (fread(h,sizeof(*h),5,stdin)==5) {
        if (h[0]>16000*600 || h[3]<1 || h[3]>4096 || !h[4]) return 2;
        measure(h[0],h[1],h[2],h[3],h[4]);
    }
    return ferror(stdin);
}

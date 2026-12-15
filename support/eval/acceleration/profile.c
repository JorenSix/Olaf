// SPDX-License-Identifier: AGPL-3.0-or-later
// Private single-process timers. Only the profiling binary links these wrappers.
#include <time.h>
#include "olaf_features.h"
#include "olaf_max_filter.h"

static double frequency, detection, combination, hashing;
static double seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec+t.tv_nsec*1e-9;
}

void timed_max(const float *power,size_t n,float *out) {
    double start=seconds();
    olaf_max_filter(power,n,out);
    frequency+=seconds()-start;
}

struct extracted_event_points *timed_detect(Olaf_EP_Extractor *ep,const float *power,int frame) {
    double start=seconds();
    struct extracted_event_points *r=olaf_ep_extractor_extract_power(ep,power,frame);
    detection+=seconds()-start;
    return r;
}

struct extracted_fingerprints *timed_combine(Olaf_FP_Extractor *fp,struct extracted_event_points *ep,int frame) {
    double start=seconds();
    struct extracted_fingerprints *r=olaf_fp_extractor_extract(fp,ep,frame);
    combination+=seconds()-start;
    return r;
}

uint64_t timed_hash(struct fingerprint f) {
    double start=seconds();
    uint64_t hash=olaf_fp_extractor_hash(f);
    hashing+=seconds()-start;
    return hash;
}

__attribute__((destructor)) static void report(void) {
    fprintf(stderr,"%.9f %.9f %.9f %.9f\n",frequency,detection-frequency,combination,hashing);
}

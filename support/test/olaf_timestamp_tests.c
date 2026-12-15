// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <limits.h>
#include "olaf_db_mem_pack.h"
#include "olaf_fp_extractor.h"

static void check_peak(int bin, int limit) {
    Olaf_Config *config = olaf_config_default();
    assert(config && config->maxFrequencyBin == 470 && config->searchRange == 4);
    config->maxFrequencyBin = limit;
    Olaf_EP_Extractor *ep = olaf_ep_extractor_new(config);
    assert(ep);
    float power[512] = {0};
    struct extracted_event_points *points = NULL;
    for (int i = 0; i < config->filterSizeTime; ++i) {
        power[bin] = i == config->halfFilterSizeTime ? 1 : 0;
        if (limit < 511 && bin == limit) power[limit + 1] = 10;
        points = olaf_ep_extractor_extract_power(ep, power, i);
    }
    assert(points->eventPointIndex == (bin >= 9 && bin <= limit));
    if (points->eventPointIndex) assert(points->eventPoints[0].frequencyBin == bin);
    olaf_ep_extractor_destroy(ep);
    olaf_config_destroy(config);
}

// One mature anchor, two possible second points and three possible thirds.
// The largest products arrive late in the enumeration.
static void check_ranked_triplets(bool query, size_t capacity) {
    Olaf_Config c = {.maxEventPoints=6, .maxFingerprints=capacity, .numberOfEPsPerFP=3,
                     .minTimeDistance=2, .maxTimeDistance=33, .maxFreqDistance=128,
                     .maxEventPointUsages=10};
    struct eventpoint events[6] = {
        {10,1,1,0}, {20,3,1,0}, {21,3,4,0}, {30,5,1,0}, {31,5,2,0}, {32,5,3,0}
    };
    struct extracted_event_points points = {events,6};
    Olaf_FP_Extractor *fp = query ? olaf_fp_extractor_query_new(&c) : olaf_fp_extractor_new(&c);
    assert(fp);
    struct extracted_fingerprints *out = olaf_fp_extractor_extract(fp, &points, 34);
    assert(out->fingerprintIndex == (capacity == 1 ? 1 : query ? 4 : 2));
    unsigned scores = 0;
    for (size_t i = 0; i < out->fingerprintIndex; ++i) {
        struct fingerprint f = out->fingerprints[i];
        assert(f.frequencyBin1 == 10);
        scores |= 1U << (unsigned)(f.magnitude2 * f.magnitude3);
    }
    unsigned expected = 1U << 12;
    if (capacity > 1) expected |= 1U << 8;
    if (capacity > 1 && query) expected |= (1U << 4) | (1U << 3);
    assert(scores == expected);
    olaf_fp_extractor_destroy(fp);
}

int main(void) {
    check_ranked_triplets(false, 10);
    check_ranked_triplets(true, 10);
    check_ranked_triplets(true, 1);
    const int bins[] = {8,9,81,82,100,132,133,460,461,470,471,510,511};
    for (size_t i = 0; i < sizeof bins / sizeof bins[0]; ++i) {
        check_peak(bins[i], 470);
        check_peak(bins[i], 511);
    }
    check_peak(9, 9);
    check_peak(82, 82);
    struct fingerprint edge = {.frequencyBin1=511, .frequencyBin2=383, .frequencyBin3=511};
    uint64_t hash = olaf_fp_extractor_hash(edge);
    assert(((hash >> 14) & 255) == 255);
    assert(((hash >> 22) & 63) == 32 && ((hash >> 28) & 63) == 32);

    struct fingerprint f = {.frequencyBin1=42, .frequencyBin2=67, .frequencyBin3=42,
        .timeIndex2=10, .timeIndex3=20, .magnitude1=4, .magnitude3=1};
    uint64_t neutral = olaf_fp_extractor_hash(f);
    assert(((neutral >> 9) & 7) == 0);
    f.magnitude1 = 5;
    assert(olaf_fp_extractor_hash(f) == (neutral | (1u << 9)));
    f.magnitude1 = 1;
    f.magnitude3 = 4;
    assert(olaf_fp_extractor_hash(f) == neutral);
    f.magnitude3 = 5;
    assert(olaf_fp_extractor_hash(f) == (neutral | (2u << 9)));
    f.frequencyBin3++;
    assert(((olaf_fp_extractor_hash(f) >> 9) & 7) == 0);
    f.frequencyBin3 = f.frequencyBin1;
    f.timeIndex3 = f.timeIndex2;
    assert(((olaf_fp_extractor_hash(f) >> 9) & 7) == 0);

    // Only bit 11 distinguishes gaps 8 and 10 with this low anchor.
    struct fingerprint low = {.frequencyBin1=15, .frequencyBin2=23, .frequencyBin3=38,
        .timeIndex2=8, .timeIndex3=20};
    uint64_t coarse = olaf_fp_extractor_hash(low);
    assert((coarse & (1u << 11)) == 0);
    low.frequencyBin2 = 25;
    assert(olaf_fp_extractor_hash(low) == (coarse | (1u << 11)));
    low.frequencyBin2 = 5;
    assert(olaf_fp_extractor_hash(low) & (1u << 11));
    low.frequencyBin3 = low.frequencyBin2;
    low.timeIndex3 = low.timeIndex2;
    assert((olaf_fp_extractor_hash(low) & (1u << 11)) == 0);
    low.timeIndex3 = 20;
    low.frequencyBin1 = 16;
    assert((olaf_fp_extractor_hash(low) & (1u << 11)) == 0);

    uint64_t packed = 0;
    assert(olaf_db_mem_try_pack(UINT64_MAX >> 16, UINT16_MAX, &packed));
    assert(packed == UINT64_MAX);
    assert(!olaf_db_mem_try_pack(1, UINT16_MAX + 1U, &packed));
    assert(!olaf_db_mem_try_pack(UINT64_C(1) << 48, 0, &packed));
    assert(packed == UINT64_MAX);
    assert(olaf_db_mem_try_pack(0, 0, &packed) && packed == 0);

    Olaf_Config c = {.maxEventPoints=6, .maxFingerprints=10, .numberOfEPsPerFP=3,
                     .minTimeDistance=2, .maxTimeDistance=33, .maxFreqDistance=128,
                     .maxEventPointUsages=10};
    Olaf_FP_Extractor *fp = olaf_fp_extractor_new(&c);
    assert(fp);
    const int boundary = 1 << 23;
    struct eventpoint events[6] = {
        {1,boundary-50,1,0}, {2,boundary-1,1,0}, {3,boundary,1,0}, {4,boundary+1,1,0}
    };
    struct extracted_event_points points = {events,4};
    olaf_fp_extractor_extract(fp,&points,boundary+1);
    assert(points.eventPointIndex == 3);
    for (int i=0; i<3; ++i) assert(events[i].timeIndex == boundary-1+i);
    events[3] = (struct eventpoint){4,INT_MAX,1,0};
    points.eventPointIndex = 4;
    olaf_fp_extractor_extract(fp,&points,INT_MAX);
    assert(points.eventPointIndex == 1 && events[0].timeIndex == INT_MAX);
    olaf_fp_extractor_destroy(fp);
    return 0;
}

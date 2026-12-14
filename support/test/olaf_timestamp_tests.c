// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <limits.h>
#include "olaf_db_mem_pack.h"
#include "olaf_fp_extractor.h"

int main(void) {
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

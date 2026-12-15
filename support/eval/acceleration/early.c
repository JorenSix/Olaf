// SPDX-License-Identifier: AGPL-3.0-or-later
// Alternative power-only detector for the benchmark. Keep the original API,
// ring layout, candidate order and overflow handling. No scratch time slice.
#include "olaf_features_storage.h"
#include "olaf_max_filter.h"

static bool survives(const float *rows, int count, int j, float candidate) {
    // All rows participate, so physical order suffices for finite powers.
    // Negating <= rejects unordered comparisons on the NEON reference path.
    for (int t=0; t<count; ++t)
        if (!(rows[t*OLAF_BINS+j] <= candidate)) return false;
    return true;
}

struct extracted_event_points *bench_early_power(
    Olaf_EP_Extractor *ep, const float *power, int frame) {
    const Olaf_Config *c=ep->config;
    int rows=c->filterSizeTime;
    int first=c->minFrequencyBin<9 ? 9 : c->minFrequencyBin;
    float *row=ep->maxes+ep->head*OLAF_BINS;
    unsigned char *mask=ep->masks+ep->head*OLAF_MASK_BYTES;
    memset(mask,0,OLAF_MASK_BYTES);
    olaf_max_filter(power,c->maxFrequencyBin+1,row);
    for (int j=first;j<=c->maxFrequencyBin;++j) {
        if (power[j]>=c->minEventPointMagnitude && power[j]==row[j])
            mask[j/8]|=1u<<(j%8);
    }
    ep->head=(ep->head+1)%rows;
    if (ep->filled<rows) ep->filled++;
    if (ep->filled<rows) return &ep->eventPoints;
    int center=(ep->head+c->halfFilterSizeTime)%rows;
    row=ep->maxes+center*OLAF_BINS;
    mask=ep->masks+center*OLAF_MASK_BYTES;
    for (int byte=first/8;byte<=c->maxFrequencyBin/8;++byte) {
        unsigned bits=mask[byte];
        while (bits) {
            int j=byte*8+__builtin_ctz(bits);
            bits&=bits-1;
            if (!survives(ep->maxes,rows,j,row[j])) continue;
            if (ep->eventPoints.eventPointIndex==c->maxEventPoints) {
                ep->overflows++;
                continue;
            }
            ep->eventPoints.eventPoints[ep->eventPoints.eventPointIndex++]=
                (struct eventpoint){j,frame-c->halfFilterSizeTime,row[j],0};
        }
    }
    return &ep->eventPoints;
}

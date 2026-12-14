// Olaf: Overly Lightweight Acoustic Fingerprinting
// Copyright (C) 2019-2025  Joren Six

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.

// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

/**
 * @file olaf_ep_extractor.c
 *
 * @brief Event point extraction: spectral peaks on the linear FFT grid.
 */

#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <assert.h>

#include "olaf_ep_extractor.h"
#include "olaf_config.h"
#include "olaf_config_internal.h"
#include "olaf_max_filter.h"

#include "olaf_features_storage.h"

// Compatibility adapter for callers that supply their own frame clock.
Olaf_EP_Extractor *olaf_ep_extractor_new(Olaf_Config *config){
    if (!olaf_config_check(olaf_config_ep_error(config))) return NULL;
    Olaf_EP_Extractor *ep = (Olaf_EP_Extractor *)calloc(1, sizeof(*ep));
    if (!ep) { errno = ENOMEM; return NULL; }
    ep->config = config;
    ep->eventPoints.eventPoints = (struct eventpoint *)calloc(config->maxEventPoints, sizeof(struct eventpoint));
    if (!ep->eventPoints.eventPoints) goto failed;
    ep->time_slice = (float *)calloc(config->filterSizeTime, sizeof(float));
    if (!ep->time_slice) goto failed;
    ep->maxes = (float *)calloc(config->filterSizeTime, OLAF_BINS * sizeof(float));
    if (!ep->maxes) goto failed;
    ep->masks = (unsigned char *)calloc(config->filterSizeTime, OLAF_MASK_BYTES);
    if (!ep->masks) goto failed;
    return ep;
failed:
    olaf_ep_extractor_destroy(ep);
    errno = ENOMEM;
    return NULL;
}

void olaf_ep_extractor_destroy(Olaf_EP_Extractor *ep){
    if (!ep) return;
    free(ep->eventPoints.eventPoints);
    free(ep->time_slice);
    free(ep->maxes);
    free(ep->masks);
    free(ep);
}

#if defined(__ARM_NEON)

	#include <arm_neon.h>
	
	// ARM NEON implementation here
	float olaf_ep_extractor_max_filter_time(float* array, size_t array_size){
		if(array_size < 4){
			float max = -10000000;
			for(size_t i = 0; i < array_size; i++) if(array[i] > max) max = array[i];
			return max;
		}
		float32x4_t vec_max = vld1q_f32(array);
		for (size_t j = 4; j + 4 <= array_size; j += 4) {
			float32x4_t vec = vld1q_f32(array + j);
			vec_max = vmaxq_f32(vec_max, vec);
		}
		float32x2_t max_val = vpmax_f32(vget_low_f32(vec_max), vget_high_f32(vec_max));
		max_val = vpmax_f32(max_val, max_val);
		float max = vget_lane_f32(max_val, 0);
		for(size_t j = array_size - array_size % 4; j < array_size; j++) if(array[j] > max) max = array[j];
		return max;
	}

#else
	//naive fallback here, sse version is slower!
	float olaf_ep_extractor_max_filter_time(float* array,size_t array_size){
		float max = -10000000;
		for(size_t i = 0 ; i < array_size;i++){
			if(array[i]>max) max = array[i];
		}
		return max;
	}
#endif


void olaf_ep_extractor_print_ep(struct eventpoint e){
	fprintf(stderr,"t:%d, f:%d, u:%d, mag:%.4f\n",e.timeIndex,e.frequencyBin,e.usages,e.magnitude);
}

float *olaf_ep_extractor_mags(Olaf_EP_Extractor *ep){
    return ep->latest;
}

static struct extracted_event_points *process_magnitudes(Olaf_EP_Extractor *ep, int frame){
    const Olaf_Config *c = ep->config;
    const int first = c->minFrequencyBin < 9 ? 9 : c->minFrequencyBin;
    const int rows = c->filterSizeTime;
    float *row = ep->maxes + (size_t)ep->head * OLAF_BINS;
    unsigned char *mask = ep->masks + (size_t)ep->head * OLAF_MASK_BYTES;
    memset(mask, 0, OLAF_MASK_BYTES);
    memset(row, 0, 9 * sizeof(float));
    memset(row + c->maxFrequencyBin + 1, 0, (OLAF_BINS - c->maxFrequencyBin - 1) * sizeof(float));
    olaf_max_filter(ep->latest, c->maxFrequencyBin + 1, row);
    for (int j = first; j <= c->maxFrequencyBin; ++j) {
        float value = ep->latest[j];
        if (value >= c->minEventPointMagnitude && value == row[j]) {
            mask[j / 8] |= 1u << (j % 8);
            row[j] = value; // Preserve the input sign for tied zeros.
        }
    }

    if (++ep->head == rows) ep->head = 0;
    if (ep->filled < rows) ++ep->filled;
    if (ep->filled < rows) return &ep->eventPoints;

    // head now points to the oldest row. With an even window the legacy
    // timestamp precedes the physical center by one hop.
    size_t center = ((size_t)ep->head + c->halfFilterSizeTime) % rows;
    mask = ep->masks + center * OLAF_MASK_BYTES;
    row = ep->maxes + center * OLAF_BINS;
    for (int byte = first / 8; byte <= c->maxFrequencyBin / 8; ++byte) {
        unsigned bits = mask[byte];
        if (!bits) continue;
        for (int j = byte * 8; bits; ++j, bits >>= 1) {
            if (!(bits & 1)) continue;
            // Keep chronological reduction order, including NEON NaN behavior.
            int slot = ep->head;
            for (int t = 0; t < rows; ++t) {
                ep->time_slice[t] = ep->maxes[(size_t)slot * OLAF_BINS + j];
                if (++slot == rows) slot = 0;
            }
            if (row[j] != olaf_ep_extractor_max_filter_time(ep->time_slice, rows)) continue;
            if (ep->eventPoints.eventPointIndex == c->maxEventPoints) {
                ++ep->overflows;
                continue;
            }
            ep->eventPoints.eventPoints[ep->eventPoints.eventPointIndex++] =
                (struct eventpoint){j, frame - c->halfFilterSizeTime, row[j], 0};
        }
    }
    return &ep->eventPoints;
}

struct extracted_event_points *olaf_ep_extractor_extract_power(Olaf_EP_Extractor *ep, const float *power, int frame){
    memcpy(ep->latest, power, sizeof(ep->latest));
    return process_magnitudes(ep, frame);
}

struct extracted_event_points *olaf_ep_extractor_extract(Olaf_EP_Extractor *ep, float *fft, int frame){
    for (int j = 0; j < OLAF_BINS; ++j) {
        float re = fft[2*j], im = fft[2*j+1];
        float power = re * re + im * im;
        ep->latest[j] = ep->config->sqrtMagnitude ? (float)sqrt(power) : power;
    }
    return process_magnitudes(ep, frame);
}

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
 * @file olaf_fp_extractor.c
 *
 * @brief Combines event points into fingerprints.
 */

#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <assert.h>
#include <math.h>
#include <inttypes.h>

#include "olaf_fp_extractor.h"
#include "olaf_config.h"
#include "olaf_config_internal.h"


#include "olaf_features_storage.h"

Olaf_FP_Extractor * olaf_fp_extractor_new(Olaf_Config * config){

	if(!olaf_config_check(olaf_config_fp_error(config))) return NULL;
	Olaf_FP_Extractor *fp_extractor = (Olaf_FP_Extractor *) malloc(sizeof(Olaf_FP_Extractor));
	if(fp_extractor == NULL){ errno = ENOMEM; return NULL; }

	fp_extractor->warn = true;
    fp_extractor->verbose = config->verbose;
    fp_extractor->overflows = 0;
	fp_extractor->triplet_limit = 2;
	
	fp_extractor->config = config;

	fp_extractor->fingerprints.fingerprints = (struct fingerprint *) calloc(config->maxFingerprints , sizeof(struct fingerprint));

	if(fp_extractor->fingerprints.fingerprints == NULL){
		free(fp_extractor);
		errno = ENOMEM;
		return NULL;
	}
	fp_extractor->fingerprints.fingerprintIndex = 0;
	fp_extractor->total_fp_extracted=0;

	return fp_extractor;
}

Olaf_FP_Extractor *olaf_fp_extractor_query_new(Olaf_Config *config){
    Olaf_FP_Extractor *fp = olaf_fp_extractor_new(config);
    if (fp) fp->triplet_limit = 4;
    return fp;
}

void olaf_fp_extractor_destroy(Olaf_FP_Extractor * fp_extractor){
	if(fp_extractor == NULL) return;
	free(fp_extractor->fingerprints.fingerprints);
	free(fp_extractor);
}

int olaf_ep_compare_event_points (const void * a, const void * b) {
	struct eventpoint aPoint = *(struct eventpoint*) a;
	struct eventpoint bPoint = *(struct eventpoint*) b;
	if(aPoint.usages < 0 || bPoint.usages < 0)
		return (aPoint.usages < 0) - (bPoint.usages < 0);
	return (aPoint.timeIndex > bPoint.timeIndex) - (aPoint.timeIndex < bPoint.timeIndex);
}

size_t olaf_fp_extractor_total(Olaf_FP_Extractor * fp_extractor){
	return fp_extractor->total_fp_extracted;
}

// Calculates a hash from a fingerprint struct. A hash fits in a 32bit unsigned int.
//
// The hash consists of time info and time independent info.
// The LSB's of the hash are used to store the time information.
// This makes it so that when the hashes are stored __in order__ matches can be 
// found using the MSB's.
//
// An example: say that the MSB part is 1546 and the time info 11, 
// combined this makes 154611
// The reference database contains for example:
//
// ...
// 1000 17
// 1264 20
// 1164 01
// 1164 07
// 1546 12 <--
// 1546 14 <--
// 1546 19 <--
// 1546 77 <--
// 1687 16
// ...
//
//A binary search for 1546xx in the reference database ends up at one of the above arrows. 
//Subsequently all the 1546xx values are identified by iteration in both directions.
//
uint64_t olaf_fp_extractor_hash(struct fingerprint f){
	int f1 = f.frequencyBin1;
	int f2 = f.frequencyBin2;
	int f3 = f.frequencyBin3;

	int t1 = f.timeIndex1;
	int t2 = f.timeIndex2;
	int t3 = f.timeIndex3;

	float m1 = f.magnitude1;
	float m2 = f.magnitude2;
	float m3 = f.magnitude3;

	uint64_t f1LargerThanF2 = f1 > f2 ? 1 : 0;
	uint64_t f2LargerThanF3 = f2 > f3 ? 1 : 0;
	uint64_t f3LargerThanF1 = f3 > f1 ? 1 : 0;

	uint64_t m1LargerThanm2 = m1 > m2 ? 1 : 0;
	uint64_t m2LargerThanm3 = m2 > m3 ? 1 : 0;
	uint64_t m3LargerThanm1 = m3 > m1 ? 1 : 0;
	
	m1LargerThanm2 = 0;
	m2LargerThanm3 = 0;
	m3LargerThanm1 = 0;

	uint64_t dt1t2LargerThant3t2 = (t2 - t1) > (t3 - t2) ? 1 : 0;
	uint64_t df1f2LargerThanf3f2 = abs(f2 - f1) > abs(f3 - f2) ? 1 : 0;

	//9 bits f in range( 0 - 512) to 8 bits
	uint64_t f1Range = (f1 >> 1);
		
	//7 bits (0-128) -> 5 bits
	uint64_t df2f1 = (abs(f2 - f1) >> 2);
	uint64_t df3f2 = (abs(f3 - f2) >> 2);
		
	//6 bits max
	uint64_t diffT = (t3 - t1);

	uint64_t hash = 
				((diffT                &  ((1<<6)  -1)   ) << 0 ) +
		        ((f1LargerThanF2       &  ((1<<1 ) -1)   ) << 6 ) +
		        ((f2LargerThanF3       &  ((1<<1 ) -1)   ) << 7 ) +
		        ((f3LargerThanF1       &  ((1<<1 ) -1)   ) << 8 ) +
		        ((m1LargerThanm2       &  ((1<<1 ) -1)   ) << 9 ) +
		        ((m2LargerThanm3       &  ((1<<1 ) -1)   ) << 10) +
		        ((m3LargerThanm1       &  ((1<<1 ) -1)   ) << 11) +
		        ((dt1t2LargerThant3t2  &  ((1<<1 ) -1)   ) << 12) +
		        ((df1f2LargerThanf3f2  &  ((1<<1 ) -1)   ) << 13) +
		        ((f1Range              &  ((1<<8 ) -1)   ) << 14) +
		        ((df2f1                &  ((1<<6 ) -1)   ) << 22) +
		        ((df3f2                &  ((uint64_t) (1<<6 ) -1)   ) << 28) ;
	
	return hash;
}

void olaf_fp_extractor_print(struct fingerprint f){
	fprintf(stderr,"FP hash: %" PRIu64 " \n", olaf_fp_extractor_hash(f));
	fprintf(stderr,"\tt1: %d, f1: %d, m1: %.3f\n", f.timeIndex1,f.frequencyBin1,f.magnitude1);
	fprintf(stderr,"\tt2: %d, f2: %d, m2: %.3f\n", f.timeIndex2,f.frequencyBin2,f.magnitude2);
	fprintf(stderr,"\tt3: %d, f3: %d, m3: %.3f\n", f.timeIndex3,f.frequencyBin3,f.magnitude3);
}

// Within one anchor the first magnitude is constant. Rank the two targets
// by their product, keeping the winners in the existing output buffer.
static void extract_triplets(Olaf_FP_Extractor *fp, struct extracted_event_points *points, int frame){
    const Olaf_Config *c = fp->config;
    struct extracted_fingerprints *out = &fp->fingerprints;
    const struct eventpoint *events = points->eventPoints;
    for (int i = 0; i < points->eventPointIndex; ++i) {
        const struct eventpoint *a = &events[i];
        if (a->timeIndex > frame - c->maxTimeDistance) break;
        const size_t start = out->fingerprintIndex;
        for (int j = i + 1; j < points->eventPointIndex; ++j) {
            const struct eventpoint *b = &events[j];
            const int dt = b->timeIndex - a->timeIndex;
            if (dt > c->maxTimeDistance) break;
            const int df = abs(b->frequencyBin - a->frequencyBin);
            if (dt < c->minTimeDistance || df < c->minFreqDistance || df > c->maxFreqDistance) continue;

            for (int k = j + 1; k < points->eventPointIndex; ++k) {
                const struct eventpoint *d = &events[k];
                const int dt2 = d->timeIndex - b->timeIndex;
                if (dt2 > c->maxTimeDistance) break;
                const int df2 = abs(d->frequencyBin - b->frequencyBin);
                if (dt2 < c->minTimeDistance || df2 < c->minFreqDistance || df2 > c->maxFreqDistance) continue;

                size_t slot = out->fingerprintIndex;
                if (slot - start < (size_t)fp->triplet_limit && slot < c->maxFingerprints) {
                    ++out->fingerprintIndex;
                } else {
                    if (slot - start < (size_t)fp->triplet_limit) ++fp->overflows;
                    if (fp->overflows && fp->warn) {
                        fprintf(stderr, "Warning: Fingerprint maximum index %zu reached, fingerprints are ignored.\n", slot);
                        fp->warn = false;
                    }
                    if (slot == start) return;
                    size_t weakest = start;
                    float low = INFINITY;
                    for (size_t n = start; n < slot; ++n) {
                        const struct fingerprint *f = &out->fingerprints[n];
                        float score = f->magnitude2 * f->magnitude3;
                        if (score < low) {
                            weakest = n;
                            low = score;
                        }
                    }
                    if (b->magnitude * d->magnitude <= low) continue;
                    slot = weakest;
                }
                out->fingerprints[slot] = (struct fingerprint){
                    a->frequencyBin, a->timeIndex, a->magnitude,
                    b->frequencyBin, b->timeIndex, b->magnitude,
                    d->frequencyBin, d->timeIndex, d->magnitude
                };
            }
        }
        if (fp->verbose)
            for (size_t n = start; n < out->fingerprintIndex; ++n)
                olaf_fp_extractor_print(out->fingerprints[n]);
    }
}

struct extracted_fingerprints * olaf_fp_extractor_extract_two(Olaf_FP_Extractor * fp_extractor,struct extracted_event_points * eventPoints,int audioBlockIndex){
		
	for(int i = 0; i < eventPoints->eventPointIndex ; i++){

		int t1 = eventPoints->eventPoints[i].timeIndex;
		int f1 = eventPoints->eventPoints[i].frequencyBin;
		float m1 =  eventPoints->eventPoints[i].magnitude;
		int u1 =  eventPoints->eventPoints[i].usages;

		//do not evaluate empty points
		if(f1==0 && t1==0)
			break;

		//do not reuse each event point to much
		if(u1 > fp_extractor->config->maxEventPointUsages){
			break;
		}

		//do not evaluate event points that are too recent
		int diffToCurrentTime = audioBlockIndex-fp_extractor->config->maxTimeDistance;
		if(t1>diffToCurrentTime)
			break;

		for(int j = i+1; j < eventPoints->eventPointIndex; j++){

			int t2 =  eventPoints->eventPoints[j].timeIndex;
			int f2 =  eventPoints->eventPoints[j].frequencyBin;
			float m2 =  eventPoints->eventPoints[j].magnitude;
			int u2 =  eventPoints->eventPoints[j].usages;

			int fDiff = abs(f1 - f2);
			int tDiff = t2-t1;

			assert(t2>=t1);
			assert(tDiff>=0);

			//do not reuse each event point to much
			if(u2 > fp_extractor->config->maxEventPointUsages){
				break;
			}

			//do not evaluate points to far in the future
			if(tDiff > fp_extractor->config->maxTimeDistance)
				break;

			if(tDiff >= fp_extractor->config->minTimeDistance && 
				tDiff <= fp_extractor->config->maxTimeDistance && 
				fDiff >= fp_extractor->config->minFreqDistance && 
				fDiff <= fp_extractor->config->maxFreqDistance){

				assert(t2>t1);

				if(fp_extractor->fingerprints.fingerprintIndex ==  fp_extractor->config->maxFingerprints){
					// We have reached the max amount of fingerprints we can store in this batch
					// This can mean a lot of fingerprints at the same time: 
					//so not much is lost when this happens
					++fp_extractor->overflows;
					if(fp_extractor->warn){
						fprintf(stderr,"Warning: Fingerprint maximum index %zu reached, fingerprints are ignored, consider increasing config->maxFingerprints if you see this often. \n",fp_extractor->fingerprints.fingerprintIndex);
						fp_extractor->warn = false;
					}
				}else{
					
					//temporarily store (do not increment fingerprint index, unless it is not yet discovered)
					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].timeIndex1 = t1;
					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].timeIndex2 = t2;
					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].timeIndex3 = t2;

					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].frequencyBin1 = f1;				
					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].frequencyBin2 = f2;
					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].frequencyBin3 = f2;
					
					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].magnitude1 = m1;				
					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].magnitude2 = m2;
					fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex].magnitude3 = m2;

					//count event point usages:
					eventPoints->eventPoints[i].usages++;
					eventPoints->eventPoints[j].usages++;

					if(fp_extractor->verbose){
						olaf_fp_extractor_print(fp_extractor->fingerprints.fingerprints[fp_extractor->fingerprints.fingerprintIndex]);
					}
					
					fp_extractor->fingerprints.fingerprintIndex++;
				}
				
				assert(fp_extractor->fingerprints.fingerprintIndex <= fp_extractor->config->maxFingerprints);
			}
		}
	}
	return &fp_extractor->fingerprints;
}

struct extracted_fingerprints * olaf_fp_extractor_extract(Olaf_FP_Extractor * fp_extractor,struct extracted_event_points * eventPoints,int audioBlockIndex){
	
	if(fp_extractor->verbose){
		fprintf(stderr,"Combining event points into fingerprints: \n");
		for(int i = 0 ; i < eventPoints->eventPointIndex ; i++){
			fprintf(stderr,"\t idx: %d, ",i);
			olaf_ep_extractor_print_ep(eventPoints->eventPoints[i]);
		}
	}

	if(fp_extractor->config->numberOfEPsPerFP == 2){
		olaf_fp_extractor_extract_two(fp_extractor,eventPoints,audioBlockIndex);
	}else if (fp_extractor->config->numberOfEPsPerFP == 3) {
		extract_triplets(fp_extractor,eventPoints,audioBlockIndex);
	} else{
		//fp_extractor->config->numberOfEPsPerFP should be 2 or 3
		assert(false);
	}


	if(eventPoints->eventPointIndex == 0) return &fp_extractor->fingerprints;
	int cutoffTime = eventPoints->eventPoints[eventPoints->eventPointIndex-1].timeIndex - fp_extractor->config->maxTimeDistance;
	int maxEventPointUsages = fp_extractor->config->maxEventPointUsages;
	struct eventpoint *points = eventPoints->eventPoints;
	int retained = 0;
#if defined(__GLIBC__)
	// glibc's stable merge sort can allocate scratch space. The input is
	// already chronological, so compact survivors in their original order.
	for(int i = 0; i < eventPoints->eventPointIndex; ++i){
		if(points[i].timeIndex > cutoffTime && points[i].usages != maxEventPointUsages)
			points[retained++] = points[i];
	}
#else
	// Darwin, ESP32 newlib and WASI use in-place sorts. Equal timestamps can
	// change order, so include inactive slots to preserve the legacy hashes.
	for(int i = 0; i < fp_extractor->config->maxEventPoints; ++i){
		if(i >= eventPoints->eventPointIndex || points[i].timeIndex <= cutoffTime ||
		   points[i].usages == maxEventPointUsages)
			points[i] = (struct eventpoint){0, 0, 0, -1};
		else
			++retained;
	}
	qsort(points, fp_extractor->config->maxEventPoints, sizeof(*points), olaf_ep_compare_event_points);
#endif
	eventPoints->eventPointIndex = retained;

	fp_extractor->total_fp_extracted+=fp_extractor->fingerprints.fingerprintIndex;
	//eventPoints->eventPointIndex  = 0;
	
	if(fp_extractor->verbose){
		fprintf(stderr,"New EP index %d, cutoffTime %d \n",eventPoints->eventPointIndex,cutoffTime);
		for(int i = 0 ; i < eventPoints->eventPointIndex ; i++){
			fprintf(stderr,"idx:%d, ",i);
			olaf_ep_extractor_print_ep(eventPoints->eventPoints[i]);
		}
	}
	

	return &fp_extractor->fingerprints;
}

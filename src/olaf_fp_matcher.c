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
 * @file olaf_fp_matcher.c
 *
 * @brief Matches query fingerprints against the database and reports aligned matches.
 */

#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <inttypes.h>

#include "hash-table.h"
#include "olaf_fp_matcher.h"
#include "olaf_config_internal.h"
#include "olaf_fp_matcher_internal.h"
#include "olaf_fp_extractor.h"
#include "olaf_db.h"

/** @struct Olaf_FP_Match_Result
 * @brief Represents a single fingerprint match result between a query and a reference.
 */
struct Olaf_FP_Match_Result{
	int referenceFingerprintT1; /**< The time of the matched reference fingerprint t1 */

	int queryFingerprintT1; /**< The time of the query fingerprint t1 */

	int firstReferenceFingerprintT1; /**< The first found match in the reference for this time difference */

	int lastReferenceFingerprintT1; /**< The last found match in the reference for this time difference */

	int matchCount; /**< The number of occurrences with this exact time difference */

	// The low 32 bits of result_hash_table_key already hold the recording ID.
	uint32_t frame_runs; /**< Consecutive runs of query anchor timestamps, saturated at five. */

	uint64_t result_hash_table_key; /**< The key used in the hash table */
};

static inline int max ( int a, int b ) { return a > b ? a : b; }
static inline int min ( int a, int b ) { return a < b ? a : b; }



//For the hash table use a 64 bit key mapped to 32 bits
/** @cond INTERNAL */
unsigned int uint64_t_hash(void *vlocation){
	uint64_t *location;

	location = (uint64_t *) vlocation;

	uint32_t low_bits = (uint32_t) *location;
	uint32_t high_bits = (uint32_t) ((*location) >> 32);

	//simply or them together
	return (unsigned int) (low_bits ^ high_bits);
}
/** @endcond */

//Check whether two hash keys are equal
/** @cond INTERNAL */
int uint64_t_equal(void *vlocation1, void *vlocation2){
	uint64_t *location1;
	uint64_t *location2;

	location1 = (uint64_t *) vlocation1;
	location2 = (uint64_t *) vlocation2;

	return *location1 == *location2;
}
/** @endcond */


//void olaf_hash_table_key_free_func(void *key){
	//NOOP, key is freed by value free func
	//
	//fprintf(stderr,"%llu free key\n", *((uint64_t *)key));
	//free(key);
//}

/** @cond INTERNAL */
void olaf_hash_table_value_free_func(void *value){
	free(value);
}
/** @endcond */

//Creates a new matcher 
Olaf_FP_Matcher * olaf_fp_matcher_new(Olaf_Config * config,Olaf_DB* db,Olaf_FP_Matcher_Result_Callback callback ){
	if(!olaf_config_check(olaf_config_matcher_error(config))) return NULL;
	Olaf_FP_Matcher *fp_matcher = (Olaf_FP_Matcher *) calloc(1, sizeof(Olaf_FP_Matcher));
	if(fp_matcher == NULL){ errno = ENOMEM; return NULL; }
	
	//The database results are integers which combine a time info and match id
	fp_matcher->db_results = (uint64_t *) calloc(config->maxDBCollisions , sizeof(uint64_t));
	fp_matcher->result_hash_table = hash_table_new(uint64_t_hash,uint64_t_equal);
	fp_matcher->last_print_at = 0;
	fp_matcher->config = config;
	fp_matcher->db = db;
	fp_matcher->result_callback = callback;
	fp_matcher->header = NULL;

	fp_matcher->match_results = (struct Olaf_FP_Match_Result **) calloc(config->maxResults, sizeof(struct Olaf_FP_Match_Result *));
	if(!fp_matcher->db_results || !fp_matcher->result_hash_table || !fp_matcher->match_results){
		olaf_fp_matcher_destroy(fp_matcher);
		errno = ENOMEM;
		return NULL;
	}
	fp_matcher->max_age = olaf_config_duration_blocks(config->keepMatchesFor, config);
	fp_matcher->print_interval = olaf_config_duration_blocks(config->printResultEvery, config);
	hash_table_register_free_functions(fp_matcher->result_hash_table,NULL, olaf_hash_table_value_free_func);

	return fp_matcher;
}

// This iterates the hash table with matches and 
// removes old matches for streaming purposes reset all matches which are too old
/** @cond INTERNAL */
void olaf_fp_matcher_remove_old_matches(Olaf_FP_Matcher * fp_matcher, int current_query_time ){
	
	//from seconds to the number of blocks 
	int max_age = fp_matcher->max_age;

	HashTableIterator iterator;
	HashTablePair pair;
	hash_table_iterate(fp_matcher->result_hash_table, &iterator);
	while (hash_table_iter_has_more(&iterator)) {
		pair = hash_table_iter_next(&iterator);
		struct Olaf_FP_Match_Result * match = (struct Olaf_FP_Match_Result *) pair.value;
		int age = current_query_time - match->queryFingerprintT1;
		bool too_old = age > max_age;
		if(too_old){
			hash_table_remove(fp_matcher->result_hash_table, pair.key);
			//printf("Match too old and removed. Current query time %d, match time %d, age %d, max age %d\n",current_query_time,match->queryFingerprintT1,age,max_age);
		}
	}
}
/** @endcond */

// Counts matches for each hash hit and puts them in a hash table.
// A match_id and time difference are keys in the hash table, the value
// is a match_result struct pointer.
//
// This method should be fast since a single fingerprint hash could 
// return a thousand hits (collisons) from a large database
// 
static void tally_result(Olaf_FP_Matcher *fp_matcher, int queryFingerprintT1,
                         int referenceFingerprintT1, uint32_t matchIdentifier, bool allow_new){
	
	int timeDiff = (queryFingerprintT1 - referenceFingerprintT1) >> 2;

	//The time difference is expected to remain equal for a real match
	//The time difference to a certain match should remain equal
	uint64_t diff_part = ((uint64_t) timeDiff) << 32;
	uint64_t match_part = (uint64_t) matchIdentifier;

	uint64_t result_hash_table_key = diff_part + match_part;
	
	struct Olaf_FP_Match_Result * match = (struct Olaf_FP_Match_Result *) hash_table_lookup(fp_matcher->result_hash_table,&result_hash_table_key);

	if(match!=NULL){
		// Multiple fingerprints and database hits from one frame count as one
		// run for coverage. Keep the original vote count for ranking.
		if(match->frame_runs < 5 && match->queryFingerprintT1 != queryFingerprintT1)
			++match->frame_runs;
		match->referenceFingerprintT1 = referenceFingerprintT1;
		match->queryFingerprintT1 = queryFingerprintT1;
		match->matchCount = match->matchCount + 1;
		match->firstReferenceFingerprintT1 = min(referenceFingerprintT1,match->firstReferenceFingerprintT1);
		match->lastReferenceFingerprintT1 = max(referenceFingerprintT1,match->lastReferenceFingerprintT1);
		//if(match->matchCount>5) printf("UPDATE  %llu hash table size: %d  match_count: %d  %llu index, query time %d \n",result_hash_table_key,hash_table_num_entries(fp_matcher->result_hash_table),match->matchCount,fp_matcher->m_results_index,match->queryFingerprintT1);
	}else if(allow_new){

		match = (struct Olaf_FP_Match_Result *) malloc(sizeof(struct Olaf_FP_Match_Result));

		match->referenceFingerprintT1 = referenceFingerprintT1;
		match->firstReferenceFingerprintT1 = referenceFingerprintT1;
		match->lastReferenceFingerprintT1 = referenceFingerprintT1;
		match->queryFingerprintT1 = queryFingerprintT1;
		match->matchCount = 1;
		match->frame_runs = 1;
		match->result_hash_table_key = result_hash_table_key;
	
		//printf("INSERT  %llu hash table size: %d \n",result_hash_table_key,hash_table_num_entries(fp_matcher->result_hash_table));

		hash_table_insert(fp_matcher->result_hash_table, &match->result_hash_table_key, match);
	}
}

//Match a single fingerprint with the database
/** @cond INTERNAL */
void olaf_fp_matcher_match_single_fingerprint(Olaf_FP_Matcher * fp_matcher,uint32_t queryFingerprintT1,uint64_t queryFingerprintHash){

	int range = olaf_fp_matcher_radius(fp_matcher->config, queryFingerprintHash);
	size_t number_of_results = olaf_db_find(fp_matcher->db,queryFingerprintHash-range,queryFingerprintHash+range,fp_matcher->db_results,fp_matcher->config->maxDBCollisions);

	if(fp_matcher->config->verbose){
		fprintf(stderr,"Matched fp hash %" PRIu64 " with database at q t1 %u, search range %d.\n\tNumber of results: %zu \n\tMax num results: %zu \n",queryFingerprintHash,queryFingerprintT1,range,number_of_results,fp_matcher->config->maxDBCollisions);
	}
	
	if(number_of_results >= fp_matcher->config->maxDBCollisions){
		fprintf(stderr,"Expected less results for fp hash %" PRIu64 ", Number of results: %zu, search range %d, max: %zu \n",queryFingerprintHash,number_of_results,range,fp_matcher->config->maxDBCollisions);
	}

	// Common ranges can reinforce an existing offset but should not populate
	// the candidate table. maxDBCollisions still bounds the returned hits.
	const bool allow_new = fp_matcher->config->numberOfEPsPerFP != 3 || number_of_results <= 1024;
	for(size_t i = 0 ; i < number_of_results && i < fp_matcher->config->maxDBCollisions  ; i++){
		
		//The 32 most significant bits represent ref t1
		uint32_t referenceFingerprintT1 =  (uint32_t) (fp_matcher->db_results[i] >> 32);
		//The last 32 bits represent the match identifier
		uint32_t matchIdentifier = (uint32_t) fp_matcher->db_results[i]; 

		if(fp_matcher->config->verbose){
			int delta = (int) queryFingerprintT1 - (int) referenceFingerprintT1;
			fprintf(stderr,"\taudio id: %u\n\tref t1: %u \n\tdelta qt1-ft1: %d \n",matchIdentifier,referenceFingerprintT1,delta);
		}

		tally_result(fp_matcher,queryFingerprintT1,referenceFingerprintT1,matchIdentifier,allow_new);
	}
}
/** @endcond */

void olaf_fp_matcher_set_header(Olaf_FP_Matcher * fp_matcher, const char * header){
	fp_matcher->header = header;
}

void olaf_fp_matcher_print_header(Olaf_FP_Matcher * fp_matcher){
	if(fp_matcher->header == NULL) return;
	printf("%s", fp_matcher->header);
}

void olaf_fp_matcher_match(Olaf_FP_Matcher * fp_matcher, Olaf_Fingerprints *  fingerprints ){
	
	for(size_t i = 0 ; i < fingerprints->fingerprintIndex ; i++ ){
		Olaf_Fingerprint f = fingerprints->fingerprints[i];
		uint64_t hash = olaf_fp_extractor_hash(f);
		olaf_fp_matcher_match_single_fingerprint(fp_matcher,f.timeIndex1,hash);
	}
	
	if(fingerprints->fingerprintIndex > 0 && fp_matcher->config->printResultEvery != 0){
		int printResultEvery = fp_matcher->print_interval;
		int current_query_time = fingerprints->fingerprints[fingerprints->fingerprintIndex-1].timeIndex3;
		//printf("Current time: %d, Last print at: %d \n", current_query_time,fp_matcher->last_print_at );
		if( current_query_time - fp_matcher->last_print_at > printResultEvery){
			olaf_fp_matcher_print_header(fp_matcher);
			olaf_fp_matcher_print_results(fp_matcher);
			fp_matcher->last_print_at = current_query_time;
		}
	}

	//remove old matches.
	if( fingerprints->fingerprintIndex > 0 && fp_matcher->config->keepMatchesFor != 0 ){
		int current_query_time = fingerprints->fingerprints[fingerprints->fingerprintIndex-1].timeIndex3;
		olaf_fp_matcher_remove_old_matches(fp_matcher,current_query_time);
	}
	
	
	//make room for new fingerprints in the shared struct!
	fingerprints->fingerprintIndex=0;
}

//for use with qsort: a comparator that sorts result structs by match count
//Highest count first!
/** @cond INTERNAL */
int olaf_fp_sort_results_by_match_count(const void * a, const void * b) {
	struct Olaf_FP_Match_Result * aResult = *(struct Olaf_FP_Match_Result**)a;
	struct Olaf_FP_Match_Result * bResult = *(struct Olaf_FP_Match_Result**)b;

	//first sort by match count from high to Low
	int diff = (bResult->matchCount - aResult->matchCount);

	return diff;
}
/** @endcond */

void olaf_fp_matcher_callback_print_result(int matchCount, float queryStart, float queryStop, const char* path, uint32_t matchIdentifier, float referenceStart, float referenceStop) {
    printf("%d, %.2f, %.2f, %s, %u, %.2f, %.2f\n", matchCount, queryStart, queryStop, path, matchIdentifier, referenceStart, referenceStop);
}


//Print the final results: sort the m_results array and print
void olaf_fp_matcher_print_results(Olaf_FP_Matcher * fp_matcher){
	const Olaf_Config *config = fp_matcher->config;
	const int required_runs = config->numberOfEPsPerFP == 3 ? min(3, config->minMatchCount) : config->minPairFrameRuns;
	size_t match_results_index = 0;
	size_t match_results_max = fp_matcher->config->maxResults;
	struct Olaf_FP_Match_Result ** match_results = fp_matcher->match_results;

	HashTableIterator iterator;
	HashTablePair pair;
	hash_table_iterate(fp_matcher->result_hash_table, &iterator);
	while (hash_table_iter_has_more(&iterator)) {
		pair = hash_table_iter_next(&iterator);
		struct Olaf_FP_Match_Result * match = (struct Olaf_FP_Match_Result *) pair.value;

		if(match->frame_runs < (uint32_t)required_runs) continue;
		if(match->matchCount >= config->minMatchCount){

			if(match_results_max == match_results_index){
				qsort(match_results, match_results_index, sizeof(struct Olaf_FP_Match_Result *), olaf_fp_sort_results_by_match_count);
		
				//replace the match with the lowes count with the current if it has a higher count
				int current_least = match_results[match_results_index-1]->matchCount;

			
				if(match->matchCount > current_least){
					match_results[match_results_index-1] = match;
				}
			}else{
				match_results[match_results_index] = match;
				match_results_index++;
			}
		}
	}

	if(match_results_index > 0){

		qsort(match_results, match_results_index, sizeof(struct Olaf_FP_Match_Result *), olaf_fp_sort_results_by_match_count);
	}

	//print the result from high to low
	for(size_t i = 0 ; i < match_results_index ; i++){
		struct Olaf_FP_Match_Result * match = match_results[i];
		float secondsPerBlock = ((float) fp_matcher->config->audioStepSize) / ((float) fp_matcher->config->audioSampleRate);
		float timeDelta = secondsPerBlock * (match->queryFingerprintT1 - match->referenceFingerprintT1);
		
		float referenceStart =  match->firstReferenceFingerprintT1 * secondsPerBlock;
		float referenceStop =  match->lastReferenceFingerprintT1 * secondsPerBlock;

		if((referenceStop - referenceStart) >=  fp_matcher->config->minMatchTimeDiff ){

			float queryStart =  match->firstReferenceFingerprintT1 * secondsPerBlock + timeDelta;
			float queryStop =  match->lastReferenceFingerprintT1 * secondsPerBlock  + timeDelta;
			
			uint32_t matchIdentifier = (uint32_t)match->result_hash_table_key;

			Olaf_Resource_Metadata meta_data;
			olaf_db_find_meta_data(fp_matcher->db,&matchIdentifier,&meta_data);

			fp_matcher->result_callback(match->matchCount,queryStart,queryStop,meta_data.path,matchIdentifier,referenceStart,referenceStop);
		}
	}

	//report empty results if not results are found
	if(match_results_index == 0 ){
		//printf("%d, %.2f, %.2f, %s, %u, %.2f, %.2f\n",0,0.0,0.0,"",0,0.0,0.0);
		fp_matcher->result_callback(0,0,0,"",0,0,0);
	}
}


void olaf_fp_matcher_destroy(Olaf_FP_Matcher * fp_matcher){
	if(fp_matcher == NULL) return;
	free(fp_matcher->match_results);
	if(fp_matcher->result_hash_table) hash_table_free(fp_matcher->result_hash_table);
	free(fp_matcher->db_results);
	free(fp_matcher);
}

/**
 * @file olaf_fp_matcher_internal.h
 *
 * @brief Private matcher state shared with the stream processor; keeps Olaf_FP_Matcher opaque in the public API.
 */

#ifndef OLAF_FP_MATCHER_INTERNAL_H
#define OLAF_FP_MATCHER_INTERNAL_H
#include "olaf_fp_matcher.h"
#include "hash-table.h"

/* Private state shared with the owning stream processor. Public headers keep
 * Olaf_FP_Matcher opaque; callback setup adds no exported API symbol. */
struct Olaf_FP_Matcher{

	struct Olaf_FP_Match_Row * match_rows; /**< Ranked candidates for one report, at most maxResults */
	int max_age;
	int print_interval;
	HashTable *result_hash_table; /**< Hash table mapping match_id/time-diff combinations to match structs */

	Olaf_DB * db; /**< The database to use */

	Olaf_Config * config; /**< The configuration of Olaf */

	uint64_t * db_results; /**< List of results returned by the database, limited to maxDBCollisions */

	Olaf_FP_Matcher_Result_Callback result_callback; /**< Callback invoked for each match result */

	const char * header; /**< Optional header string for result output */

	int last_print_at; /**< Audio block index of the last printed result */

	int reported_first_hop; /**< Lowest query minus reference hop of the current result, valid during its callback */
};

/* Equal quantized frequency gaps produce crowded FFT triplet ranges.
 * Use the same bounds for matching and inspector evidence. */
static inline int olaf_fp_matcher_radius(const Olaf_Config *config, uint64_t key) {
    if (config->numberOfEPsPerFP != 3) return config->searchRange;
    const unsigned first = (key >> 22) & 63;
    const unsigned second = (key >> 28) & 63;
    const int radius = first == second ? config->searchRange / 2 : config->searchRange;
    // The anchor is stored in two-bin units and the gaps in four-bin units.
    if (radius > 1 && ((key >> 14) & 255) < 8 && first < 8 && second < 8)
        return 1;
    return radius;
}

void olaf_fp_matcher_match_single_fingerprint(Olaf_FP_Matcher *matcher,
                                              uint32_t query_frame, uint64_t key);

static inline void olaf_fp_matcher_set_callback_internal(Olaf_FP_Matcher * fp_matcher, Olaf_FP_Matcher_Result_Callback callback){
	fp_matcher->result_callback = callback;
}
#endif

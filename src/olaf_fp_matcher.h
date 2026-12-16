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
 * @file olaf_fp_matcher.h
 * @brief Provides an algorithm to match extracted fingerprints with the 
 * indexed fingerprints in the database.
 */

#ifndef OLAF_FP_MATCHER_H
#define OLAF_FP_MATCHER_H

	#include "olaf_fp_extractor.h"
	#include "olaf_db.h"
	#include "olaf_config.h"

	
	/**
	 * @brief Callback function template to respond to a result.
	 *
	 * @param matchCount         The number of matches. If zero, this means an empty result.
	 * @param queryStart         The match start time, in seconds,  in the query.
	 * @param queryStop          The match end time, in seconds, of the query fingerprint.
	 * @param path               The path of the matched resource.
	 * @param matchIdentifier    The identifier of the matched audio file.
	 * @param referenceStart     The match start time, in seconds, of the reference fingerprint.
	 * @param referenceStop      The match end time, in seconds, of the reference fingerprint.
	 */
	typedef void (*Olaf_FP_Matcher_Result_Callback)(int matchCount, float queryStart, float queryStop, const char* path, uint32_t matchIdentifier, float referenceStart, float referenceStop);
	
	/** @struct Olaf_FP_Matcher
     * @brief Accumulated votes for a query against a borrowed database.
     * @see olaf_fp_matcher_new
     * @see olaf_fp_matcher_destroy
     */
    /** @typedef Olaf_FP_Matcher
     *  Handle returned by @ref olaf_fp_matcher_new.
     */
    typedef struct Olaf_FP_Matcher Olaf_FP_Matcher;


	/**
	 * @brief      Initialize a new matcher
	 *
	 * @param      config    Borrowed configuration
	 * @param      db        Borrowed database
	 * @param      callback  The callback function for match results
	 *
	 * @return     A matcher or NULL on invalid configuration or allocation failure.
	 */
	Olaf_FP_Matcher * olaf_fp_matcher_new(Olaf_Config * config,Olaf_DB* db,Olaf_FP_Matcher_Result_Callback callback );

	
	/**
	 * @brief      Match fingerprints with the database.
	 *
	 * @param      olaf_fp_matcher  The olaf fp matcher
	 * @param      olaf_fps         The fingerprints
	 */
	void olaf_fp_matcher_match(Olaf_FP_Matcher * olaf_fp_matcher, Olaf_Fingerprints * olaf_fps);
	
	/**
	 * @brief      Print a header for the CSV output.
	 */
	void olaf_fp_matcher_print_header(Olaf_FP_Matcher * fp_matcher);

	/** Print one CSV result. See @ref Olaf_FP_Matcher_Result_Callback for units. */
    void olaf_fp_matcher_callback_print_result(int matchCount, float queryStart, float queryStop, const char* path, uint32_t matchIdentifier, float referenceStart, float referenceStop);

	/**
	 * @brief      Print the current results.
	 *
	 * @param      olaf_fp_matcher  The olaf fp matcher
	 */
	void olaf_fp_matcher_print_results(Olaf_FP_Matcher * olaf_fp_matcher);

	/**
	 * @brief      Free used memory and resources, does not close the database resources!
	 *
	 * @param      olaf_fp_matcher  The olaf fp matcher
	 */
	void olaf_fp_matcher_destroy(Olaf_FP_Matcher * olaf_fp_matcher);


	/**
	 * @brief      Set the result header for the matcher.
	 *
	 * @param      fp_matcher  The fingerprint matcher
	 * @param      header      The header string
	 */
	void olaf_fp_matcher_set_header(Olaf_FP_Matcher * fp_matcher, const char * header);


#endif // OLAF_FP_MATCHER_H

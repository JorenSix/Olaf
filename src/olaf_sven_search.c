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
 * @file olaf_sven_search.c
 *
 * @brief Looks up single codes, counts votes and aligns the best candidates.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "olaf_sven_search.h"

//Steps between two codes in the index.
enum { STEPS_PER_CODE = OLAF_SVEN_STEPS_PER_SECOND / 2 };

//The first alignment skips query vectors to save time. Only the best match is done precisely.
enum { COARSE_STEP = STEPS_PER_CODE, FINE_STEP = 1, FINE_MATCHES = 1 };

//Playback speeds to try, in percent.
enum { SLOWEST = 88, FASTEST = 112 };

//Prefer the original speed when another one is hardly better. This similarity is subtracted
//for every percent of difference.
#define SVEN_SPEED_PENALTY 0.001f

//The part of the similarity of the last neighbor that does not count in a vote.
#define SVEN_USUAL_VOTE 0.8f

//Positions to try around the voted position, in steps.
enum { MARGIN = 10 };

//The number of other recordings that show how similar unrelated audio gets. Small indexes
//have fewer, the usual similarity then replaces the missing ones.
enum { RIVALS = 20 };
#define SVEN_USUAL_SIMILARITY 0.2f

void olaf_sven_search_init(Olaf_Sven_Search * sven_search, const int8_t * centers){
	sven_search->centers = centers;
}

uint16_t olaf_sven_search_cell(Olaf_Sven_Search * sven_search, const float * vector){
	Olaf_Sven_Query query;
	olaf_sven_query_init(&query, vector);
	olaf_sven_compare_centers(&query, sven_search->centers, OLAF_SVEN_CELLS, sven_search->sums);

	int best = 0;
	for(int cell = 1 ; cell < OLAF_SVEN_CELLS ; cell++){
		if(sven_search->sums[cell] > sven_search->sums[best]) best = cell;
	}
	return (uint16_t) best;
}

static const Olaf_Sven_Query * get_query(Olaf_Sven_Search * sven_search, int pitch, int step){
	Olaf_Sven_Query * query = &sven_search->queries[pitch][step];
	if(!sven_search->query_ready[pitch][step]){
		float vector[OLAF_SVEN_DIMENSIONS];
		sven_search->vector_callback(sven_search->context, pitch, step, vector);
		olaf_sven_query_init(query, vector);
		sven_search->query_ready[pitch][step] = true;
	}
	return query;
}

//Add an item to a heap that keeps the highest ranks, with the lowest of those on top.
static void keep_best(Olaf_Sven_Ranked * heap, size_t * count, size_t capacity, Olaf_Sven_Ranked ranked){
	size_t position;
	if(*count < capacity){
		//Move up from the end until the parent ranks lower
		position = (*count)++;
		while(position > 0 && heap[(position - 1) / 2].rank > ranked.rank){
			heap[position] = heap[(position - 1) / 2];
			position = (position - 1) / 2;
		}
	}else{
		if(ranked.rank <= heap[0].rank) return;
		//Replace the top and move down until both children rank higher
		position = 0;
		for(size_t child = 1 ; child < capacity ; child = 2 * position + 1){
			if(child + 1 < capacity && heap[child + 1].rank < heap[child].rank) child++;
			if(heap[child].rank >= ranked.rank) break;
			heap[position] = heap[child];
			position = child;
		}
	}
	heap[position] = ranked;
}

static bool compare_entries(void * context, const Olaf_Sven_Entry * entries, size_t count){
	Olaf_Sven_Search * sven_search = (Olaf_Sven_Search *) context;
	while(count > 0){
		const size_t part = count < OLAF_SVEN_CELLS ? count : OLAF_SVEN_CELLS;
		olaf_sven_compare_sketches(sven_search->current, entries->sketch, sizeof(Olaf_Sven_Entry), part, sven_search->sums);
		for(size_t i = 0 ; i < part ; i++){
			//Most entries are not similar enough, skip those quickly
			if(sven_search->neighbor_count == OLAF_SVEN_MAX_NEIGHBORS && sven_search->sums[i] <= sven_search->neighbors[0].rank) continue;
			const Olaf_Sven_Ranked neighbor = {sven_search->sums[i], olaf_sven_entry_track(&entries[i]), olaf_sven_entry_position(&entries[i])};
			keep_best(sven_search->neighbors, &sven_search->neighbor_count, OLAF_SVEN_MAX_NEIGHBORS, neighbor);
		}
		entries += part;
		count -= part;
	}
	return true;
}

static bool find_neighbors(Olaf_Sven_Search * sven_search, Olaf_Sven_Index * sven_index){
	olaf_sven_compare_centers(sven_search->current, sven_search->centers, OLAF_SVEN_CELLS, sven_search->sums);
	sven_search->cell_count = 0;
	for(uint32_t cell = 0 ; cell < OLAF_SVEN_CELLS ; cell++){
		const Olaf_Sven_Ranked ranked = {sven_search->sums[cell], cell, 0};
		keep_best(sven_search->cells, &sven_search->cell_count, OLAF_SVEN_MAX_PROBES, ranked);
	}

	sven_search->neighbor_count = 0;
	for(size_t i = 0 ; i < sven_search->cell_count ; i++){
		if(!olaf_sven_index_visit_cell(sven_index, (uint16_t) sven_search->cells[i].item, compare_entries, sven_search)) return false;
	}
	return true;
}

static void add_vote(Olaf_Sven_Search * sven_search, uint32_t track, int second, int pitch, float score){
	//The overlapping vote at the last half-second can fall beyond the recording limit.
	if(second > UINT16_MAX) return;
	uint32_t slot = track * 2654435761u + (uint32_t) second * 40503u + (uint32_t) pitch * 7919u;
	slot ^= slot >> 15;
	//The table is much larger than the number of votes, so a free slot is close
	for(int i = 0 ; i < 64 ; i++){
		Olaf_Sven_Vote * vote = &sven_search->votes[(slot + i) % OLAF_SVEN_VOTE_SLOTS];
		if(!vote->used){
			vote->track = track;
			vote->second = (uint16_t) second;
			vote->pitch = (int8_t) pitch;
			vote->used = 1;
			vote->score = 0;
		}
		if(vote->track == track && vote->second == second && vote->pitch == pitch){
			vote->score += score;
			return;
		}
	}
}

//The middle of the query in half seconds. Votes count there, because a different playback
//speed then moves early and late codes by equal amounts in opposite directions.
static int middle_code(int step_count){
	return (step_count - 1) / (2 * STEPS_PER_CODE);
}

static bool vote_for_positions(Olaf_Sven_Search * sven_search, Olaf_Sven_Index * sven_index, int pitch, int step, int step_count){
	sven_search->current = get_query(sven_search, pitch, step);
	if(!find_neighbors(sven_search, sven_index)) return false;

	//Neighbors that stand out from the others are more likely to be right
	const float scale = olaf_sven_query_sketch_scale(sven_search->current);
	const float usual = sven_search->neighbor_count > 0 ? SVEN_USUAL_VOTE * sven_search->neighbors[0].rank : 0;
	for(size_t i = 0 ; i < sven_search->neighbor_count ; i++){
		const Olaf_Sven_Ranked * neighbor = &sven_search->neighbors[i];
		const float score = scale * (neighbor->rank - usual);
		if(score <= 0) continue;

		//Votes go to two overlapping seconds, so one of them holds all votes of a match
		//that is close to the edge of a second.
		const int position = (int) neighbor->position - step / STEPS_PER_CODE + middle_code(step_count);
		if(position < 0) continue;
		add_vote(sven_search, neighbor->item, position / 2, pitch, score);
		add_vote(sven_search, neighbor->item, (position + 1) / 2, pitch, score);
	}
	return true;
}

//Keep the best vote of every recording, for the recordings with most votes.
static void select_candidates(Olaf_Sven_Search * sven_search){
	Olaf_Sven_Vote * candidates = sven_search->candidates;
	size_t count = 0;
	for(size_t i = 0 ; i < OLAF_SVEN_VOTE_SLOTS ; i++){
		const Olaf_Sven_Vote * vote = &sven_search->votes[i];
		if(!vote->used) continue;
		if(count == OLAF_SVEN_MAX_CANDIDATES && vote->score <= candidates[count - 1].score) continue;

		//Take the place of an earlier vote for the same recording, or of the last one
		size_t position = 0;
		while(position < count && candidates[position].track != vote->track) position++;
		if(position < count && candidates[position].score >= vote->score) continue;
		if(position == count){
			if(count < OLAF_SVEN_MAX_CANDIDATES) count++;
			position = count - 1;
		}
		while(position > 0 && candidates[position - 1].score < vote->score){
			candidates[position] = candidates[position - 1];
			position--;
		}
		candidates[position] = *vote;
	}
	sven_search->candidate_count = count;
}

/** A query next to a part of a recording. Positions are in steps from the first code. */
struct Olaf_Sven_Alignment {
	int step_count; /**< Number of steps in the query. */
	int step_size; /**< Use every so many query vectors. */
	int first_code; /**< The first compared code of the recording, can be negative. */
};

//Average similarity for one position of the middle of the query and one playback speed.
static float align_once(const Olaf_Sven_Search * sven_search, const struct Olaf_Sven_Alignment * alignment, int middle, float speed){
	const int query_middle = middle_code(alignment->step_count) * STEPS_PER_CODE;
	const float start = middle - speed * query_middle;
	const float stop = start + speed * (alignment->step_count - 1);
	const int last_vector = (alignment->step_count - 1) / alignment->step_size;
	float total = 0;
	int count = 0;

	for(int code = (int) ceilf(start / STEPS_PER_CODE) ; code * STEPS_PER_CODE <= stop ; code++){
		int vector = (int) ((code * STEPS_PER_CODE - start) / speed / alignment->step_size + 0.5f);
		if(vector > last_vector) vector = last_vector;
		total += sven_search->similarities[code - alignment->first_code][vector];
		count++;
	}
	return count > 0 ? total / count : -1;
}

static void compare_window(Olaf_Sven_Search * sven_search, const struct Olaf_Sven_Alignment * alignment, const Olaf_Sven_Track * track, int pitch){
	for(int step = 0 ; step < alignment->step_count ; step += alignment->step_size){
		const Olaf_Sven_Query * query = get_query(sven_search, pitch, step);
		for(int i = 0 ; i < OLAF_SVEN_WINDOW ; i++){
			const int code = alignment->first_code + i;
			const bool exists = code >= 0 && (uint32_t) code < track->count;
			sven_search->similarities[i][step / alignment->step_size] = exists ? olaf_sven_compare_code(query, &track->codes[code]) : 0;
		}
	}
}

//Find the query vector that is most similar to a code, close to the expected one. A parabola
//through the peak and its neighbors gives the position between two vectors.
static bool find_peak(const float * similarities, int expected, int last_vector, float * peak){
	const int reach = 2;
	int best = expected;
	for(int i = expected - reach ; i <= expected + reach ; i++){
		if(i >= 0 && i <= last_vector && similarities[i] > similarities[best]) best = i;
	}
	if(best < 1 || best >= last_vector || abs(best - expected) == reach) return false;

	const float before = similarities[best - 1];
	const float after = similarities[best + 1];
	const float curve = before - 2 * similarities[best] + after;
	*peak = best + (curve < 0 ? 0.5f * (before - after) / curve : 0);
	return true;
}

//Every code gives a pair of times, in the query and in the recording. The best line through
//these pairs has the playback speed as slope and is more precise than the tried positions.
static void fit_line(const Olaf_Sven_Search * sven_search, const struct Olaf_Sven_Alignment * alignment, int middle, Olaf_Sven_Match * match){
	const float start = middle - match->time_factor * middle_code(alignment->step_count) * STEPS_PER_CODE;
	const float stop = start + match->time_factor * (alignment->step_count - 1);
	double total = 0, sum_x = 0, sum_y = 0, sum_xx = 0, sum_xy = 0;
	int count = 0;

	for(int code = (int) ceilf(start / STEPS_PER_CODE) ; code * STEPS_PER_CODE <= stop ; code++){
		const float * similarities = sven_search->similarities[code - alignment->first_code];
		const int expected = (int) ((code * STEPS_PER_CODE - start) / match->time_factor + 0.5f);
		float x;
		if(expected >= alignment->step_count || !find_peak(similarities, expected, alignment->step_count - 1, &x)) continue;
		//Similar codes are more reliable
		const double weight = similarities[expected] > 0 ? similarities[expected] : 0;
		const double y = code * STEPS_PER_CODE;
		total += weight;
		sum_x += weight * x;
		sum_y += weight * y;
		sum_xx += weight * x * x;
		sum_xy += weight * x * y;
		count++;
	}

	const double spread = total * sum_xx - sum_x * sum_x;
	if(count < 4 || spread <= 0) return;
	const double slope = (total * sum_xy - sum_x * sum_y) / spread;
	if(fabs(slope - match->time_factor) > 0.03) return;
	match->time_factor = (float) slope;
	match->offset = (float) ((sum_y - slope * sum_x) / total / OLAF_SVEN_STEPS_PER_SECOND);
}

//Slide the query along a recording around the given position of its middle, in steps.
static void align(Olaf_Sven_Search * sven_search, const Olaf_Sven_Track * track, int position, int step_count, int step_size, Olaf_Sven_Match * match){
	const int query_middle = middle_code(step_count) * STEPS_PER_CODE;
	const int earliest = position - MARGIN - query_middle * FASTEST / 100 - 1;
	const struct Olaf_Sven_Alignment alignment = {step_count, step_size, (int) floorf((float) earliest / STEPS_PER_CODE)};
	int best_middle = position;
	float best_value = -1;

	compare_window(sven_search, &alignment, track, match->pitch);
	match->similarity = -1;
	match->time_factor = 1;
	for(int percent = SLOWEST ; percent <= FASTEST ; percent++){
		for(int middle = position - MARGIN ; middle <= position + MARGIN ; middle++){
			const float similarity = align_once(sven_search, &alignment, middle, percent / 100.0f);
			const float value = similarity - SVEN_SPEED_PENALTY * abs(percent - 100);
			if(value > best_value){
				best_value = value;
				match->similarity = similarity;
				match->time_factor = percent / 100.0f;
				best_middle = middle;
			}
		}
	}
	match->offset = (best_middle - match->time_factor * query_middle) / OLAF_SVEN_STEPS_PER_SECOND;
	if(step_size == FINE_STEP) fit_line(sven_search, &alignment, best_middle, match);
}

static void sort_matches(Olaf_Sven_Match * matches, size_t count){
	for(size_t i = 1 ; i < count ; i++){
		const Olaf_Sven_Match match = matches[i];
		size_t position = i;
		while(position > 0 && matches[position - 1].similarity < match.similarity){
			matches[position] = matches[position - 1];
			position--;
		}
		matches[position] = match;
	}
}

//The best similarity with unrelated audio depends on the query and on the size of the index.
//The recordings below the best one show how high it gets. What a match has on top of that does
//not depend on the length of the query, so one threshold works for short and long queries.
static void score_matches(Olaf_Sven_Match * matches, size_t count){
	float level = 0;
	for(size_t i = 1 ; i <= RIVALS ; i++){
		level += (i < count ? matches[i].similarity : SVEN_USUAL_SIMILARITY) / RIVALS;
	}
	for(size_t i = 0 ; i < count ; i++){
		matches[i].score = matches[i].similarity - level;
	}
}

static bool align_candidate(Olaf_Sven_Search * sven_search, Olaf_Sven_Index * sven_index, const Olaf_Sven_Vote * candidate, int step_count, int step_size, Olaf_Sven_Match * match){
	Olaf_Sven_Track track;
	if(!olaf_sven_index_find_track(sven_index, candidate->track, &track)) return false;
	match->audio_id = track.audio_id;
	match->pitch = candidate->pitch;
	align(sven_search, &track, candidate->second * OLAF_SVEN_STEPS_PER_SECOND, step_count, step_size, match);
	return true;
}

static bool refine_match(Olaf_Sven_Search * sven_search, Olaf_Sven_Index * sven_index, int step_count, Olaf_Sven_Match * match){
	for(size_t i = 0 ; i < sven_search->candidate_count ; i++){
		Olaf_Sven_Track track;
		if(!olaf_sven_index_find_track(sven_index, sven_search->candidates[i].track, &track)) return false;
		if(track.audio_id == match->audio_id) return align_candidate(sven_search, sven_index, &sven_search->candidates[i], step_count, FINE_STEP, match);
	}
	return true;
}

size_t olaf_sven_search_run(Olaf_Sven_Search * sven_search, Olaf_Sven_Index * sven_index, Olaf_Sven_Vector_Callback vector_callback, void * context, int pitch_count, int step_count){
	if(pitch_count < 1 || pitch_count > OLAF_SVEN_MAX_PITCHES || step_count < 1 || step_count > OLAF_SVEN_MAX_STEPS) return 0;
	sven_search->vector_callback = vector_callback;
	sven_search->context = context;
	memset(sven_search->query_ready, 0, sizeof(sven_search->query_ready));
	memset(sven_search->votes, 0, sizeof(sven_search->votes));

	//Neighboring pitches are nearly the same. To save time they look up different codes, in turns.
	for(int pitch = 0 ; pitch < pitch_count ; pitch++){
		for(int step = pitch % 2 * STEPS_PER_CODE ; step < step_count ; step += 2 * STEPS_PER_CODE){
			if(!vote_for_positions(sven_search, sven_index, pitch, step, step_count)) return 0;
		}
	}
	select_candidates(sven_search);

	Olaf_Sven_Match * matches = sven_search->matches;
	const size_t count = sven_search->candidate_count;
	for(size_t i = 0 ; i < count ; i++){
		if(!align_candidate(sven_search, sven_index, &sven_search->candidates[i], step_count, COARSE_STEP, &matches[i])) return 0;
	}
	sort_matches(matches, count);
	for(size_t i = 0 ; i < count && i < FINE_MATCHES ; i++){
		if(!refine_match(sven_search, sven_index, step_count, &matches[i])) return 0;
	}
	sort_matches(matches, count);
	score_matches(matches, count);
	return count;
}

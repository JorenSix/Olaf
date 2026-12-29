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
 * @file olaf_sven.c
 *
 * @brief Connects audio, network, index and search.
 */

#include <math.h>
#include <string.h>

#include "olaf_sven.h"

//A model file starts with this text and a digest, followed by the weights and the centers.
#define SVEN_MODEL_MAGIC "SVEN-MODEL-0001\n"
enum { MODEL_HEADER_SIZE = OLAF_SVEN_MODEL_MAGIC_SIZE + OLAF_SVEN_MODEL_DIGEST_SIZE };

//The last part of a query is only searched when it is at least this long, in frames.
enum { SHORTEST_NEXT_PART = 2 * 32 };

bool olaf_sven_model_init(Olaf_Sven_Model * sven_model, const void * data, size_t size){
	const size_t weight_size = olaf_sven_network_weight_count() * sizeof(float);
	const size_t center_size = (size_t) OLAF_SVEN_CELLS * OLAF_SVEN_DIMENSIONS;
	if(size != MODEL_HEADER_SIZE + weight_size + center_size) return false;
	if(memcmp(data, SVEN_MODEL_MAGIC, OLAF_SVEN_MODEL_MAGIC_SIZE) != 0) return false;

	const char * weights = (const char *) data + MODEL_HEADER_SIZE;
	sven_model->weights = (const float *) (const void *) weights;
	sven_model->centers = (const int8_t *) (weights + weight_size);
	return true;
}

void olaf_sven_init(Olaf_Sven * sven, const Olaf_Sven_Model * sven_model, struct PFFFT_Setup * fft){
	olaf_sven_spectrum_init(&sven->spectrum, fft);
	olaf_sven_network_init(&sven->network, sven_model->weights);
	olaf_sven_search_init(&sven->search, sven_model->centers);
}

void olaf_sven_open(Olaf_Sven * sven, Olaf_Sven_Read_Callback read_callback, void * context){
	olaf_sven_spectrum_reset(&sven->spectrum);
	sven->read_callback = read_callback;
	sven->read_context = context;
	sven->stream_ended = false;
	sven->stream_failed = false;
	sven->unused_count = 0;
	sven->sample_count = 0;
	sven->padding_count = 0;
	sven->frame_count = 0;
}

//Add silence, so a stream that is shorter than one vector still gives one.
static size_t pad_short_stream(Olaf_Sven * sven){
	const size_t shortest = (OLAF_SVEN_FRAMES - 1) * OLAF_SVEN_STEP_SIZE + OLAF_SVEN_BLOCK_SIZE;
	if(sven->sample_count == 0 || sven->sample_count >= shortest) return 0;
	size_t count = shortest - sven->sample_count - sven->padding_count;
	if(count > OLAF_SVEN_READ_SIZE) count = OLAF_SVEN_READ_SIZE;
	memset(sven->samples, 0, count * sizeof(float));
	sven->padding_count += count;
	return count;
}

static bool read_samples(Olaf_Sven * sven){
	size_t count = 0;
	if(!sven->stream_ended){
		const int result = sven->read_callback(sven->read_context, sven->samples, OLAF_SVEN_READ_SIZE);
		sven->stream_failed = result < 0 || result > OLAF_SVEN_READ_SIZE;
		sven->stream_ended = result <= 0 || sven->stream_failed;
		if(!sven->stream_ended){
			count = (size_t) result;
			sven->sample_count += count;
		}
	}
	if(sven->stream_ended && !sven->stream_failed) count = pad_short_stream(sven);
	sven->unused = sven->samples;
	sven->unused_count = count;
	return count > 0;
}

//Read audio until there is a given number of frames or no more audio.
static bool fill_frames(Olaf_Sven * sven, int frame_count){
	while(sven->frame_count < frame_count){
		if(sven->unused_count == 0 && !read_samples(sven)) return false;
		if(olaf_sven_spectrum_next(&sven->spectrum, &sven->unused, &sven->unused_count, sven->levels[sven->frame_count])){
			sven->frame_count++;
		}
	}
	return true;
}

static void drop_frames(Olaf_Sven * sven, int count){
	sven->frame_count -= count;
	memmove(sven->levels[0], sven->levels[count], sven->frame_count * sizeof(sven->levels[0]));
}

bool olaf_sven_extract(Olaf_Sven * sven, Olaf_Sven_Recording * recording){
	float vector[OLAF_SVEN_DIMENSIONS];
	recording->count = 0;
	while(fill_frames(sven, OLAF_SVEN_FRAMES)){
		if(recording->count == OLAF_SVEN_MAX_CODES) return false;
		olaf_sven_network_run(&sven->network, sven->levels[0], 0, vector);
		olaf_sven_code_pack(vector, &recording->codes[recording->count]);
		recording->cells[recording->count] = olaf_sven_search_cell(&sven->search, vector);
		recording->count++;
		drop_frames(sven, OLAF_SVEN_FRAMES_PER_CODE);
	}
	recording->duration = (float) sven->sample_count / OLAF_SVEN_SAMPLE_RATE;
	return !sven->stream_failed && recording->count > 0;
}

static void calculate_vector(void * context, int pitch, int step, float * vector){
	Olaf_Sven * sven = (Olaf_Sven *) context;
	olaf_sven_network_run(&sven->network, sven->levels[step * OLAF_SVEN_FRAMES_PER_STEP], pitch - OLAF_SVEN_SHIFTS, vector);
}

size_t olaf_sven_match(Olaf_Sven * sven, Olaf_Sven_Index * sven_index, float * query_start, float * query_stop){
	const bool first_part = sven->sample_count == 0;
	const float frames_per_second = (float) OLAF_SVEN_SAMPLE_RATE / OLAF_SVEN_STEP_SIZE;
	*query_start = first_part ? 0 : *query_stop;
	*query_stop = *query_start;

	fill_frames(sven, OLAF_SVEN_MAX_FRAMES);
	const int shortest = first_part ? OLAF_SVEN_FRAMES : SHORTEST_NEXT_PART;
	if(sven->stream_failed || sven->frame_count < shortest) return 0;

	olaf_sven_spectrum_soften(sven->levels, sven->frame_count);
	const int step_count = (sven->frame_count - OLAF_SVEN_FRAMES) / OLAF_SVEN_FRAMES_PER_STEP + 1;
	const size_t match_count = olaf_sven_search_run(&sven->search, sven_index, calculate_vector, sven, OLAF_SVEN_PITCHES, step_count);
	*query_stop = *query_start + sven->frame_count / frames_per_second;
	drop_frames(sven, sven->frame_count);
	return match_count;
}

float olaf_sven_pitch_factor(const Olaf_Sven_Match * match){
	return powf(2, (float) (match->pitch - OLAF_SVEN_SHIFTS) / OLAF_SVEN_BANDS_PER_OCTAVE);
}

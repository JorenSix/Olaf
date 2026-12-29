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
 * @file olaf_sven_spectrum.c
 *
 * @brief Calculates band levels on a logarithmic frequency axis.
 */

#include <math.h>
#include <string.h>

#include "pffft.h"
#include "olaf_sven_spectrum.h"

//The training code in support/eval/embedding/sven_net.py uses the same constants.
#define SVEN_LOWEST_FREQUENCY 125.0
#define SVEN_BIN_WIDTH ((double) OLAF_SVEN_SAMPLE_RATE / OLAF_SVEN_BLOCK_SIZE)

//A band that is louder than its neighbors during a whole query is probably noise. Half of the
//difference is removed, which was best for phone recordings. Short queries are changed less,
//because a long note looks the same as noise there.
#define SVEN_SOFTEN_STRENGTH 0.5f
enum { SOFTEN_NEIGHBORS = 32, SOFTEN_ALL_FRAMES = 320 };

double olaf_sven_spectrum_frequency(int band){
	return SVEN_LOWEST_FREQUENCY * pow(2, (double) band / OLAF_SVEN_BANDS_PER_OCTAVE);
}

//Each band is a triangle that reaches zero at the next band that the network sees. Low bands are narrower than an FFT bin, there the triangle
//interpolates between two bins.
static void init_band(Olaf_Sven_Spectrum * sven_spectrum, int band){
	const double center = olaf_sven_spectrum_frequency(band);
	const double half_width = fmax(center * (pow(2, (double) OLAF_SVEN_BANDS_PER_ROW / OLAF_SVEN_BANDS_PER_OCTAVE) - 1), SVEN_BIN_WIDTH);
	double weights[OLAF_SVEN_BAND_BINS];
	double total = 0;
	int count = 0;

	for(int bin = 0 ; bin <= OLAF_SVEN_BLOCK_SIZE / 2 && count < OLAF_SVEN_BAND_BINS ; bin++){
		const double weight = 1 - fabs(bin * SVEN_BIN_WIDTH - center) / half_width;
		if(weight <= 0) continue;
		if(count == 0) sven_spectrum->first_bin[band] = bin;
		weights[count++] = weight;
		total += weight;
	}
	for(int i = 0 ; i < count ; i++){
		sven_spectrum->weights[band][i] = (float) (weights[i] / total);
	}
	sven_spectrum->bin_count[band] = count;
}

void olaf_sven_spectrum_init(Olaf_Sven_Spectrum * sven_spectrum, struct PFFFT_Setup * fft){
	const double pi = 3.14159265358979323846;
	sven_spectrum->fft = fft;
	for(int i = 0 ; i < OLAF_SVEN_BLOCK_SIZE ; i++){
		sven_spectrum->window[i] = (float) (0.5 - 0.5 * cos(2 * pi * i / OLAF_SVEN_BLOCK_SIZE));
	}
	for(int band = 0 ; band < OLAF_SVEN_BANDS ; band++){
		init_band(sven_spectrum, band);
	}
	olaf_sven_spectrum_reset(sven_spectrum);
}

void olaf_sven_spectrum_reset(Olaf_Sven_Spectrum * sven_spectrum){
	sven_spectrum->filled = 0;
}

static float bin_power(const float * fft_out, int bin){
	//PFFFT stores the real values of the first and last bin in the first two places.
	if(bin == 0) return fft_out[0] * fft_out[0];
	if(bin == OLAF_SVEN_BLOCK_SIZE / 2) return fft_out[1] * fft_out[1];
	return fft_out[2 * bin] * fft_out[2 * bin] + fft_out[2 * bin + 1] * fft_out[2 * bin + 1];
}

bool olaf_sven_spectrum_next(Olaf_Sven_Spectrum * sven_spectrum, const float ** audio, size_t * count, float * levels){
	size_t used = OLAF_SVEN_BLOCK_SIZE - sven_spectrum->filled;
	if(used > *count) used = *count;
	memcpy(sven_spectrum->audio + sven_spectrum->filled, *audio, used * sizeof(float));
	sven_spectrum->filled += used;
	*audio += used;
	*count -= used;
	if(sven_spectrum->filled < OLAF_SVEN_BLOCK_SIZE) return false;

	for(int i = 0 ; i < OLAF_SVEN_BLOCK_SIZE ; i++){
		sven_spectrum->fft_in[i] = sven_spectrum->audio[i] * sven_spectrum->window[i];
	}
	pffft_transform_ordered(sven_spectrum->fft, sven_spectrum->fft_in, sven_spectrum->fft_out, sven_spectrum->fft_work, PFFFT_FORWARD);

	for(int band = 0 ; band < OLAF_SVEN_BANDS ; band++){
		float power = 0;
		for(int i = 0 ; i < sven_spectrum->bin_count[band] ; i++){
			power += sven_spectrum->weights[band][i] * bin_power(sven_spectrum->fft_out, sven_spectrum->first_bin[band] + i);
		}
		levels[band] = 10 * log10f(power + 1e-10f);
	}

	//Keep the samples that overlap with the next frame.
	sven_spectrum->filled = OLAF_SVEN_BLOCK_SIZE - OLAF_SVEN_STEP_SIZE;
	memmove(sven_spectrum->audio, sven_spectrum->audio + OLAF_SVEN_STEP_SIZE, sven_spectrum->filled * sizeof(float));
	return true;
}

void olaf_sven_spectrum_soften(float (* levels)[OLAF_SVEN_BANDS], int frame_count){
	const float length = frame_count < SOFTEN_ALL_FRAMES ? (float) frame_count / SOFTEN_ALL_FRAMES : 1;
	float mean[OLAF_SVEN_BANDS] = {0};
	for(int frame = 0 ; frame < frame_count ; frame++){
		for(int band = 0 ; band < OLAF_SVEN_BANDS ; band++) mean[band] += levels[frame][band] / frame_count;
	}

	for(int band = 0 ; band < OLAF_SVEN_BANDS ; band++){
		float around = 0;
		for(int i = band - SOFTEN_NEIGHBORS ; i <= band + SOFTEN_NEIGHBORS ; i++){
			const int neighbor = i < 0 ? 0 : i < OLAF_SVEN_BANDS ? i : OLAF_SVEN_BANDS - 1;
			around += mean[neighbor] / (2 * SOFTEN_NEIGHBORS + 1);
		}
		const float change = SVEN_SOFTEN_STRENGTH * length * (mean[band] - around);
		for(int frame = 0 ; frame < frame_count ; frame++) levels[frame][band] -= change;
	}
}

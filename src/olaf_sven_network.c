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
 * @file olaf_sven_network.c
 *
 * @brief Runs the small Sven network with a fixed amount of memory.
 */

#include <math.h>
#include <string.h>

#include "olaf_sven_network.h"

//The separable blocks. A stride of two halves the number of rows and columns.
//The training code in support/eval/embedding/sven_net.py has the same table.
static const struct {
	int channels;
	int stride;
} blocks[] = {
	{64, 2}, {64, 1}, {64, 1},
	{128, 2}, {128, 1}, {128, 1}, {128, 1},
	{256, 2}, {256, 1}, {256, 1}, {256, 1},
	{384, 2}, {384, 1},
};

enum { BLOCK_COUNT = sizeof(blocks) / sizeof(blocks[0]) };

//Channels take a multiple of 16 values, so the inner loops have no remainder.
static int channel_size(int rows, int columns){
	return (rows * columns + 15) / 16 * 16;
}

static int shrink(int size, int stride){
	return (size + stride - 1) / stride;
}

size_t olaf_sven_network_weight_count(void){
	int channels = OLAF_SVEN_STEM;
	int rows = OLAF_SVEN_ROWS / 2;
	int columns = OLAF_SVEN_FRAMES;
	size_t count = 10 * channels;

	for(int i = 0 ; i < BLOCK_COUNT ; i++){
		count += 10 * channels + blocks[i].channels * (channels + 1);
		channels = blocks[i].channels;
		rows = shrink(rows, blocks[i].stride);
		columns = shrink(columns, blocks[i].stride);
	}
	return count + OLAF_SVEN_DIMENSIONS * (channels * rows * columns + 1);
}

void olaf_sven_network_init(Olaf_Sven_Network * sven_network, const float * weights){
	sven_network->weights = weights;
}

//Rows are short, down to two values. Loops handle a multiple of eight values, which
//compilers turn into SIMD, and let the last ones run over into space that is overwritten later.
enum { CHUNK = 8 };

static void copy_row(const float * restrict in, float * restrict out, int columns){
	for(int i = 0 ; i < columns ; i += CHUNK) memcpy(out + i, in + i, CHUNK * sizeof(float));
}

//Copy a channel and surround it with zeros.
static void add_border(const float * restrict in, float * restrict out, int rows, int columns){
	const int width = columns + 2;
	memset(out, 0, (width + 1) * sizeof(float));
	for(int row = 1 ; row <= rows ; row++){
		copy_row(in + (row - 1) * columns, out + row * width + 1, columns);
		//The end of this row and the start of the next one
		out[row * width + columns + 1] = 0;
		out[row * width + columns + 2] = 0;
	}
	memset(out + (rows + 1) * width, 0, (width + 2 * CHUNK) * sizeof(float));
}

static void filter_row(const float * restrict kernel, float bias, const float * restrict above, int width, float * restrict out, int count){
	const float * middle = above + width;
	const float * below = middle + width;
	count = (count + 2 * CHUNK - 1) / (2 * CHUNK) * (2 * CHUNK);
	for(int i = 0 ; i < count ; i++){
		out[i] = bias + kernel[0] * above[i] + kernel[1] * above[i + 1] + kernel[2] * above[i + 2]
		       + kernel[3] * middle[i] + kernel[4] * middle[i + 1] + kernel[5] * middle[i + 2]
		       + kernel[6] * below[i] + kernel[7] * below[i + 1] + kernel[8] * below[i + 2];
	}
}

//Keep every value or every second one, and replace negative values by zero.
static void keep_positive(const float * restrict in, float * restrict out, int count, int stride){
	count = (count + CHUNK - 1) / CHUNK * CHUNK;
	for(int i = 0 ; stride == 1 && i < count ; i++) out[i] = in[i] > 0 ? in[i] : 0;
	for(int i = 0 ; stride == 2 && i < count ; i++) out[i] = in[2 * i] > 0 ? in[2 * i] : 0;
}

//Filter one channel with a 3x3 kernel. Values outside the channel are zero and negative
//results are replaced by zero. Without a stride all rows are filtered as one long row, and
//with a stride only the needed ones.
static void filter_channel(const float * kernel, float bias, const float * in, float * out, int rows, int columns, int row_stride, int column_stride){
	float bordered[(OLAF_SVEN_ROWS + 2) * (OLAF_SVEN_FRAMES + 2) + 2 * CHUNK];
	float filtered[OLAF_SVEN_ROWS * (OLAF_SVEN_FRAMES + 2) + 2 * CHUNK];
	const int width = columns + 2;
	const int out_columns = shrink(columns, column_stride);

	//The last row can run over into these values
	memset(filtered + rows * width - 2, 0, (CHUNK + 2) * sizeof(float));
	add_border(in, bordered, rows, columns);
	if(row_stride == 1) filter_row(kernel, bias, bordered, width, filtered, rows * width - 2);
	for(int row = 0 ; row < rows ; row += row_stride){
		if(row_stride > 1) filter_row(kernel, bias, bordered + row * width, width, filtered + row * width, columns);
		keep_positive(filtered + row * width, out, out_columns, column_stride);
		out += out_columns;
	}
}

//Add the input of a block to its output when asked, and replace negative values by zero.
static void finish_block(const float * restrict in, float * restrict out, int count, bool add){
	for(int i = 0 ; add && i < count ; i++) out[i] += in[i];
	for(int i = 0 ; i < count ; i++) out[i] = out[i] > 0 ? out[i] : 0;
}

//Separate sums for every lane let compilers use SIMD, a single sum has a fixed order.
//The number of values is a multiple of LANES.
static float sum_products(const float * a, const float * b, int count){
	enum { LANES = 16 };
	float lanes[LANES] = {0};
	float total = 0;
	for(int i = 0 ; i < count ; i += LANES){
		for(int lane = 0 ; lane < LANES ; lane++) lanes[lane] += a[i + lane] * b[i + lane];
	}
	for(int lane = 0 ; lane < LANES ; lane++) total += lanes[lane];
	return total;
}

//Select the bands for this pitch and scale the loudest 80 dB to the range from -1 to 1.
static void prepare_input(Olaf_Sven_Network * sven_network, const float * levels, int shift){
	const float * bands = levels + OLAF_SVEN_SHIFTS + shift;
	float loudest = bands[0];
	for(int frame = 0 ; frame < OLAF_SVEN_FRAMES ; frame++){
		for(int row = 0 ; row < OLAF_SVEN_ROWS ; row++){
			const float level = bands[frame * OLAF_SVEN_BANDS + OLAF_SVEN_BANDS_PER_ROW * row];
			if(level > loudest) loudest = level;
		}
	}
	for(int frame = 0 ; frame < OLAF_SVEN_FRAMES ; frame++){
		for(int row = 0 ; row < OLAF_SVEN_ROWS ; row++){
			const float level = bands[frame * OLAF_SVEN_BANDS + OLAF_SVEN_BANDS_PER_ROW * row] - loudest;
			sven_network->input[row * OLAF_SVEN_FRAMES + frame] = 1 + (level > -80 ? level : -80) / 40;
		}
	}
}

void olaf_sven_network_run(Olaf_Sven_Network * sven_network, const float * levels, int shift, float * vector){
	const float * weights = sven_network->weights;
	float * in = sven_network->first;
	float * out = sven_network->second;
	float * filtered = sven_network->filtered;
	int channels = OLAF_SVEN_STEM;
	int rows = OLAF_SVEN_ROWS / 2;
	int columns = OLAF_SVEN_FRAMES;

	prepare_input(sven_network, levels, shift);
	for(int c = 0 ; c < channels ; c++){
		filter_channel(weights + 9 * c, weights[9 * channels + c], sven_network->input, in + c * channel_size(rows, columns), OLAF_SVEN_ROWS, columns, 2, 1);
	}
	weights += 10 * channels;

	for(int i = 0 ; i < BLOCK_COUNT ; i++){
		const int stride = blocks[i].stride;
		const int out_channels = blocks[i].channels;
		const int out_rows = shrink(rows, stride);
		const int out_columns = shrink(columns, stride);
		const int in_size = channel_size(rows, columns);
		const int out_size = channel_size(out_rows, out_columns);

		//First filter every channel by itself, then mix the channels.
		memset(filtered, 0, channels * out_size * sizeof(float));
		for(int c = 0 ; c < channels ; c++){
			filter_channel(weights + 9 * c, weights[9 * channels + c], in + c * in_size, filtered + c * out_size, rows, columns, stride, stride);
		}
		weights += 10 * channels;
		olaf_sven_mix(weights, weights + out_channels * channels, filtered, out, channels, out_channels, out_size);
		weights += out_channels * (channels + 1);

		//A block that keeps the shape adjusts its input instead of replacing it.
		finish_block(in, out, out_channels * out_size, stride == 1 && out_channels == channels);

		float * swap = in;
		in = out;
		out = swap;
		channels = out_channels;
		rows = out_rows;
		columns = out_columns;
	}

	//Remove the space between channels for the last layer.
	const int values = rows * columns;
	for(int c = 1 ; c < channels ; c++){
		memmove(in + c * values, in + c * channel_size(rows, columns), values * sizeof(float));
	}
	const float * bias = weights + OLAF_SVEN_DIMENSIONS * channels * values;
	float squared_length = 0;
	for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d++){
		vector[d] = bias[d] + sum_products(weights + d * channels * values, in, channels * values);
		squared_length += vector[d] * vector[d];
	}
	const float scale = squared_length > 0 ? 1 / sqrtf(squared_length) : 0;
	for(int d = 0 ; d < OLAF_SVEN_DIMENSIONS ; d++){
		vector[d] *= scale;
	}
}

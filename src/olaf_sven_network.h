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
 * @file olaf_sven_network.h
 *
 * @brief The small neural network that turns band levels into a vector.
 *
 * It has a 3x3 convolution, thirteen separable blocks and a full layer. The vectors of
 * the same moment in a recording stay close together after noise, echoes and filtering.
 *
 * Mixing channels takes nearly all the time. It has a portable version in olaf_sven_mix.c
 * and one for Apple silicon in olaf_sven_mix_neon.c. Link exactly one of them.
 */

#ifndef OLAF_SVEN_NETWORK_H
#define OLAF_SVEN_NETWORK_H

	#include "olaf_sven_code.h"
	#include "olaf_sven_spectrum.h"

	enum {
		OLAF_SVEN_FRAMES = 32, /**< Spectral frames behind one vector, about 1.1 seconds. */
		OLAF_SVEN_SHIFTS = 16, /**< Pitch variants on both sides of the original, up to 12%. */
		OLAF_SVEN_PITCHES = 2 * OLAF_SVEN_SHIFTS + 1, /**< Number of pitch variants. */
		OLAF_SVEN_ROWS = (OLAF_SVEN_BANDS - 2 * OLAF_SVEN_SHIFTS) / OLAF_SVEN_BANDS_PER_ROW, /**< Bands seen by the network. */
		OLAF_SVEN_STEM = 32, /**< Channels after the first convolution. */
		OLAF_SVEN_STEM_VALUES = OLAF_SVEN_STEM * OLAF_SVEN_ROWS / 2 * OLAF_SVEN_FRAMES, /**< Values after the first convolution. */
		OLAF_SVEN_BLOCK_VALUES = OLAF_SVEN_STEM_VALUES / 2 /**< Most values inside and after a block. */
	};

	/** Working memory, owned by the caller. */
	typedef struct Olaf_Sven_Network {
		const float * weights; /**< Borrowed weights. */
		float input[OLAF_SVEN_ROWS * OLAF_SVEN_FRAMES]; /**< Scaled band levels. */
		float first[OLAF_SVEN_STEM_VALUES]; /**< Activations. */
		float second[OLAF_SVEN_BLOCK_VALUES]; /**< Activations. */
		float filtered[OLAF_SVEN_BLOCK_VALUES]; /**< Activations halfway a block. */
	} Olaf_Sven_Network;

	/** @return Number of weights in the network. */
	size_t olaf_sven_network_weight_count(void);

	/**
	 * Prepare a network.
	 * @param sven_network The working memory to initialize.
	 * @param weights olaf_sven_network_weight_count() values that outlive the network.
	 */
	void olaf_sven_network_init(Olaf_Sven_Network * sven_network, const float * weights);

	/**
	 * Calculate one vector.
	 * @param sven_network The network.
	 * @param levels OLAF_SVEN_FRAMES consecutive frames of OLAF_SVEN_BANDS levels in dB.
	 * @param shift Bands to shift, from -OLAF_SVEN_SHIFTS to OLAF_SVEN_SHIFTS. A positive
	 *              shift gives the vector of audio with a pitch that is that much lower.
	 * @param vector Receives OLAF_SVEN_DIMENSIONS values of unit length.
	 */
	void olaf_sven_network_run(Olaf_Sven_Network * sven_network, const float * levels, int shift, float * vector);

	/**
	 * Mix channels: every output channel is a weighted sum of all input channels.
	 * @param weights A row of in_channels values per output channel.
	 * @param bias A value per output channel.
	 * @param in Input channels, one after another.
	 * @param out Receives the output channels, one after another.
	 * @param in_channels Number of input channels.
	 * @param out_channels Number of output channels, a multiple of 4.
	 * @param size Values per channel, a multiple of 16.
	 */
	void olaf_sven_mix(const float * weights, const float * bias, const float * in, float * out, int in_channels, int out_channels, int size);

#endif // OLAF_SVEN_NETWORK_H

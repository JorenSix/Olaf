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
 * @file olaf_sven_spectrum.h
 *
 * @brief Turn audio into the band levels that the Sven network listens to.
 *
 * There are 96 bands per octave, so a pitch change of 0.75% moves the music by one band.
 * The network is precise about pitch when a recording is noisy, larger steps lose matches.
 */

#ifndef OLAF_SVEN_SPECTRUM_H
#define OLAF_SVEN_SPECTRUM_H

	#include <stdalign.h>
	#include <stdbool.h>
	#include <stddef.h>

	struct PFFFT_Setup;

	enum {
		OLAF_SVEN_SAMPLE_RATE = 8000, /**< Expected sample rate in Hz. */
		OLAF_SVEN_BLOCK_SIZE = 1024, /**< Samples per spectral frame. */
		OLAF_SVEN_STEP_SIZE = 250, /**< Samples between frames, for 32 frames per second. */
		OLAF_SVEN_BANDS_PER_OCTAVE = 96, /**< Resolution of the frequency axis. */
		OLAF_SVEN_BANDS = 480, /**< Bands from 125 Hz to 3.9 kHz. */
		OLAF_SVEN_BANDS_PER_ROW = 4, /**< The network sees every fourth band. */
		OLAF_SVEN_BAND_BINS = 32 /**< Most FFT bins in a band. */
	};

	/** State for one audio stream. Owned by the caller. */
	typedef struct Olaf_Sven_Spectrum {
		alignas(16) float audio[OLAF_SVEN_BLOCK_SIZE]; /**< The most recent samples. */
		alignas(16) float fft_in[OLAF_SVEN_BLOCK_SIZE]; /**< Windowed samples. */
		alignas(16) float fft_out[OLAF_SVEN_BLOCK_SIZE]; /**< Interleaved spectrum. */
		alignas(16) float fft_work[OLAF_SVEN_BLOCK_SIZE]; /**< Scratch space for the FFT. */
		float window[OLAF_SVEN_BLOCK_SIZE]; /**< Hann window. */
		float weights[OLAF_SVEN_BANDS][OLAF_SVEN_BAND_BINS]; /**< Contribution of each bin to a band. */
		int first_bin[OLAF_SVEN_BANDS]; /**< FFT bin of the first weight. */
		int bin_count[OLAF_SVEN_BANDS]; /**< Number of weights. */
		size_t filled; /**< Samples present in audio. */
		struct PFFFT_Setup * fft; /**< Borrowed FFT setup. */
	} Olaf_Sven_Spectrum;

	/**
	 * Prepare for a new stream.
	 * @param sven_spectrum The state to initialize.
	 * @param fft A real PFFFT setup for OLAF_SVEN_BLOCK_SIZE samples that outlives the state.
	 */
	void olaf_sven_spectrum_init(Olaf_Sven_Spectrum * sven_spectrum, struct PFFFT_Setup * fft);

	/** @return The center of a band in Hz. */
	double olaf_sven_spectrum_frequency(int band);

	/** Forget earlier audio, to start with another stream. */
	void olaf_sven_spectrum_reset(Olaf_Sven_Spectrum * sven_spectrum);

	/**
	 * Add audio until a frame is complete.
	 * @param sven_spectrum The state of this stream.
	 * @param audio Pointer to mono samples. Advances past the samples that were used.
	 * @param count Number of samples. Decreases by the samples that were used.
	 * @param levels Receives OLAF_SVEN_BANDS levels in dB for a complete frame.
	 * @return True for a complete frame, false when more audio is needed.
	 */
	bool olaf_sven_spectrum_next(Olaf_Sven_Spectrum * sven_spectrum, const float ** audio, size_t * count, float * levels);

	/**
	 * Reduce the sound that stays the same during a query, such as hum and the hiss of a
	 * phone. Meant for queries only, recordings are stored as they are.
	 * @param levels The levels of consecutive frames, changed in place.
	 * @param frame_count The number of frames.
	 */
	void olaf_sven_spectrum_soften(float (* levels)[OLAF_SVEN_BANDS], int frame_count);

#endif // OLAF_SVEN_SPECTRUM_H

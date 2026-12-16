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
 * @file olaf_ep_extractor.h
 * @brief Detect spectral peaks on the linear FFT grid.
 */

#ifndef OLAF_EP_EXTRACTOR_H
#define OLAF_EP_EXTRACTOR_H

	#include "olaf_config.h"

	/** One spectral peak and its fingerprint reuse count. */
	typedef struct Olaf_Event_Point {
		int frequencyBin; /**< FFT bin index. */
		int timeIndex; /**< Peak time in hops, corrected for temporal lookahead. */
		float magnitude; /**< Power or amplitude according to sqrtMagnitude. */
		int usages; /**< Fingerprint use count, or -1 for an inactive slot. */
	} Olaf_Event_Point;

	/** Rolling set of peaks shared with the fingerprint extractor. */
	typedef struct Olaf_Event_Points {
		Olaf_Event_Point * eventPoints; /**< Buffer owned by the event point extractor. */
		int eventPointIndex; /**< Number of active entries. */
	} Olaf_Event_Points;

	/** @struct Olaf_EP_Extractor
 * @brief Per-stream peak detector and spectral history.
 * @see olaf_ep_extractor_new, olaf_ep_extractor_destroy
 */
/** @typedef Olaf_EP_Extractor
 *  Handle returned by @ref olaf_ep_extractor_new.
 */
typedef struct Olaf_EP_Extractor Olaf_EP_Extractor;

	/**
	 * @param config Borrowed settings that must outlive the extractor.
	 * @return A new extractor, or NULL with errno set to EINVAL or ENOMEM.
	 */
	Olaf_EP_Extractor * olaf_ep_extractor_new(Olaf_Config * config);

	/** Print one event point to standard error. */
	void olaf_ep_extractor_print_ep(Olaf_Event_Point);

	/**
	 * @param olaf_ep_extractor Peak detector for this stream.
	 * @param fft_magnitudes Ordered real PFFFT output of audioBlockSize floats.
	 * @param audioBlockIndex Current frame index in hops.
	 * @return The extractor's updated event point buffer.
	 */
	Olaf_Event_Points * olaf_ep_extractor_extract(Olaf_EP_Extractor * olaf_ep_extractor, float* fft_magnitudes, int audioBlockIndex);

	/**
	 * Copy audioBlockSize / 2 power values, or amplitudes when sqrtMagnitude is set.
	 * @return The same rolling buffer as olaf_ep_extractor_extract().
	 */
	Olaf_Event_Points * olaf_ep_extractor_extract_power(Olaf_EP_Extractor *ep_extractor, const float *power, int audioBlockIndex);

	/** @return The latest borrowed spectrum. Call only after processing a frame. */
	float * olaf_ep_extractor_mags(Olaf_EP_Extractor * olaf_ep_extractor);

	/** Free the detector, spectra and event point buffer. */
	void olaf_ep_extractor_destroy(Olaf_EP_Extractor * olaf_ep_extractor );


#endif // OLAF_EP_EXTRACTOR_H

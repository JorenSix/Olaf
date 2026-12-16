/**
 * @file olaf_fft.h
 *
 * @brief Windowed forward FFT on audio blocks, backed by PFFFT.
 */

#ifndef OLAF_FFT_H
#define OLAF_FFT_H

#include "olaf_config.h"

	/** @struct Olaf_FFT
 * @brief Opaque state for a windowed forward FFT.
 * @see olaf_fft_new, olaf_fft_destroy
 */
/** @typedef Olaf_FFT
 *  Handle returned by @ref olaf_fft_new.
 */
typedef struct Olaf_FFT Olaf_FFT;

	/**
	 * Create a windowed FFT using the configured block size.
	 * @param config Borrowed configuration that must outlive the FFT.
	 * @return An initialized FFT or NULL on invalid configuration or allocation failure.
	 */
	Olaf_FFT * olaf_fft_new(Olaf_Config * config);

	/**
	 * Calculate a forwards FFT for an audio block, a window is applied automatically.
	 * @param olaf_fft The fft struct with state info
	 * @param audio_data The audio data, it also serves as fft output. Once done the audio_data is replaced by interleaved complex numbers representing the fft.
	 */
	void olaf_fft_forward(Olaf_FFT * olaf_fft, float * audio_data);

	/**
	 * Free memory or other resources.
	 * @param  olaf_fft The FFT object to destroy.
	 */ 
	void olaf_fft_destroy(Olaf_FFT * olaf_fft );

#endif // OLAF_FFT_H

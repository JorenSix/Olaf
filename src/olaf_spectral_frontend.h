// SPDX-License-Identifier: AGPL-3.0-or-later
/**
 * @file olaf_spectral_frontend.h
 * @brief Stream mono PCM into timestamped FFT or Gabor frames.
 */
#ifndef OLAF_SPECTRAL_FRONTEND_H
#define OLAF_SPECTRAL_FRONTEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @struct Olaf_Spectral_Frontend
 * @brief Per-stream analysis state.
 * @see olaf_spectral_frontend_new, olaf_spectral_frontend_destroy
 */
/** @typedef Olaf_Spectral_Frontend
 *  Handle returned by @ref olaf_spectral_frontend_new.
 */
typedef struct Olaf_Spectral_Frontend Olaf_Spectral_Frontend;

/** Analysis settings shared by indexing and querying. */
typedef struct {
    bool gabor;             /**< Select the constant-Q grid instead of FFT. */
    bool sqrt_magnitude;    /**< Emit amplitude when true, power when false. */
    int sample_rate;        /**< Input samples per second. */
    int hop;                /**< Input samples between frame positions. */
    double bands_per_octave;    /**< Gabor frequency resolution. */
    double minimum_frequency;   /**< Inclusive lower band limit in Hz. */
    double maximum_frequency;   /**< Inclusive upper band limit in Hz. */
    double reference_frequency; /**< Gabor tuning reference in Hz. */
} Olaf_Spectral_Config;

/** One spectrum in ascending frequency order. Positions refer to the input
 * timeline, regardless of analysis delay or when the frame becomes available. */
typedef struct Olaf_Spectral_Frame {
    const float *power;  /**< Borrowed until the next frame request or destruction. */
    size_t bin_count;    /**< Number of elements in power. */
    int64_t frame_index; /**< Frame position in hops. */
    int64_t sample_time; /**< Input position in samples (frame_index times hop). */
} Olaf_Spectral_Frame;

/** Immutable band centers owned by the frontend. */
typedef struct {
    enum { OLAF_AXIS_LINEAR, OLAF_AXIS_LOGARITHMIC } type; /**< Bin spacing. */
    size_t bin_count;           /**< Number of band centers. */
    const double *frequency_hz; /**< Frequency in Hz for each bin. */
    double bands_per_octave;    /**< Zero for linear FFT bins. */
} Olaf_Frequency_Axis;

/** @return A new frontend, or NULL for invalid settings or unavailable resources. */
Olaf_Spectral_Frontend *olaf_spectral_frontend_new(const Olaf_Spectral_Config *config);

/** Release the frontend and its frame and frequency buffers. */
void olaf_spectral_frontend_destroy(Olaf_Spectral_Frontend *frontend);

/**
 * Copy fresh samples without overlap. Drain frames after each bounded chunk.
 * @param frontend The receiving stream.
 * @param samples Mono PCM owned by the caller.
 * @param count Number of valid samples.
 * @return False on error or nonempty input after flushing.
 */
bool olaf_spectral_frontend_feed(Olaf_Spectral_Frontend *frontend, const float *samples, size_t count);

/** @return True for a ready frame. On false, check olaf_spectral_frontend_failed(). */
bool olaf_spectral_frontend_next(Olaf_Spectral_Frontend *frontend, Olaf_Spectral_Frame *frame);

/**
 * Signal end of input. Drain remaining frames with olaf_spectral_frontend_next().
 * @return True on success, including repeated flushes.
 */
bool olaf_spectral_frontend_flush(Olaf_Spectral_Frontend *frontend);

/** @return True if processing failed or the frontend is NULL. */
bool olaf_spectral_frontend_failed(const Olaf_Spectral_Frontend *frontend);

/** @return The borrowed frequency axis, valid until destruction. */
const Olaf_Frequency_Axis *olaf_spectral_frontend_axis(const Olaf_Spectral_Frontend *frontend);

/** @return The number of bins in each output frame. */
size_t olaf_spectral_frontend_bin_count(const Olaf_Spectral_Frontend *frontend);

/** @return Bin center in Hz, or zero for an invalid index. */
double olaf_spectral_frontend_bin_frequency(const Olaf_Spectral_Frontend *frontend, size_t bin);

/** @return Analysis lookahead in samples, excluding block buffering. */
int64_t olaf_spectral_frontend_latency_samples(const Olaf_Spectral_Frontend *frontend);

/** @return Block size in samples. Add lookahead for the first full output. */
int64_t olaf_spectral_frontend_block_samples(const Olaf_Spectral_Frontend *frontend);

#endif

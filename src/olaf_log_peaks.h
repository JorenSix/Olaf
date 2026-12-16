// SPDX-License-Identifier: AGPL-3.0-or-later
/**
 * @file olaf_log_peaks.h
 * @brief Detect local power maxima on a logarithmic frequency axis.
 */
#ifndef OLAF_LOG_PEAKS_H
#define OLAF_LOG_PEAKS_H

#include "olaf_spectral_frontend.h"

/** @struct Olaf_Log_Peaks
 * @brief Rolling frequency maxima and temporal neighborhood for one stream.
 * @see olaf_log_peaks_new, olaf_log_peaks_destroy
 */
/** @typedef Olaf_Log_Peaks
 *  Handle returned by @ref olaf_log_peaks_new.
 */
typedef struct Olaf_Log_Peaks Olaf_Log_Peaks;

/** Receives peaks in frame and bin order. The frame is the original hop index
 * and the bin indexes the ascending frequency axis. Return false to stop. */
typedef bool (*Olaf_Peak_Callback)(void *ctx, int64_t frame, int bin, float power);

/**
 * @param bins Number of bands per frame.
 * @param width Positive odd neighborhood width, at most bins.
 * @param time Temporal neighborhood length in frames, at least two.
 * @param threshold Nonnegative threshold. Only peaks strictly above it qualify.
 * @return A new detector, or NULL for invalid settings or allocation failure.
 */
Olaf_Log_Peaks *olaf_log_peaks_new(size_t bins, int width, int time, float threshold);

/** Free a detector and its frame buffers. */
void olaf_log_peaks_destroy(Olaf_Log_Peaks *peaks);

/**
 * Copy one frame and report ready peaks at their original hop indices.
 * @return False for invalid input, a closed detector or a callback that stops processing.
 */
bool olaf_log_peaks_feed(Olaf_Log_Peaks *peaks, const Olaf_Spectral_Frame *frame,
                         Olaf_Peak_Callback callback, void *ctx);

/** Emit remaining peaks at EOF. Returns false if the callback stops processing. */
bool olaf_log_peaks_flush(Olaf_Log_Peaks *peaks, Olaf_Peak_Callback callback, void *ctx);

#endif

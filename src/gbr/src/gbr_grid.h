// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// gbr_grid — streaming evenly-spaced (grid) magnitude output: a drop-in
// replacement for a simple FFT spectrogram, built on the constant-Q analyzer.
//
// Downstream apps often just want: push samples in, get a stream of
// evenly-spaced time x frequency MAGNITUDE frames out after a fixed algorithmic
// delay — exactly the shape an STFT/FFT spectrogram provides, but here on a
// logarithmic, constant-Q frequency scale.
//
// The raw Gbr_Coefs store is awkward for that: bands have different native time
// resolutions (each downsampled by its own 2^step_log2), coefficients are
// complex and sparse, and the caller must drive chunked-with-overlap analysis
// to get artifact-free streaming. This module lifts that machinery (proven in
// the spec_peak fingerprinting front-end) into a small PULL API:
//
//   Gbr_Grid_Config cfg = { .sample_rate = 44100, .bands_per_octave = 48,
//                           .f_min = 20.0, .f_ref = 440.0, .hop_samples = 256 };
//   Gbr_Grid *g = gbr_grid_new(&cfg);
//   while ((n = read_pcm(buf, N)) > 0) {
//       gbr_grid_feed(g, buf, n);
//       const Gbr_Grid_Frame *fr;
//       while ((fr = gbr_grid_next(g)) != NULL)        // drain ready frames
//           consume(fr->mags, fr->n_bands, fr->time_seconds);
//   }
//   gbr_grid_flush(g);                                 // release the tail
//   const Gbr_Grid_Frame *fr;
//   while ((fr = gbr_grid_next(g)) != NULL) consume(...);
//   gbr_grid_destroy(g);
//
// Frame `m` covers input sample time `t = m * hop_samples`. Each frame carries
// n_bands magnitudes in band order, which (following the Gaborator convention)
// runs from HIGHEST frequency at index 0 down to the lowest at index n_bands-1;
// each bin IS a constant-Q band (evenly spaced per octave). Bin center
// frequencies in Hz are available via gbr_grid_band_frequency().
//
// Latency: a frame centered at sample c becomes emittable once roughly
// `c + gbr_grid_latency_samples()` input samples have been fed (the analyzer's
// worst-case filter look-ahead), or immediately on flush (clipping support at
// the true signal end, matching whole-file analysis of the final samples).

#ifndef GBR_GRID_H
#define GBR_GRID_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Configuration for a grid. Filled by the caller before gbr_grid_new(). */
typedef struct {
    double sample_rate;       /**< input sample rate, Hz */
    double bands_per_octave;  /**< constant-Q resolution, e.g. 48.0 */
    double f_min;             /**< lowest analyzed frequency, Hz */
    double f_ref;             /**< reference frequency, Hz (e.g. 440.0) */
    int    hop_samples;       /**< grid time step in input samples; frame m
                                   covers t = m * hop_samples. Power of two
                                   recommended (e.g. 256). */
} Gbr_Grid_Config;

/** One grid frame: n_bands magnitudes at a fixed grid time. The mags pointer is
 *  owned by the Gbr_Grid and valid only until the next gbr_grid_next call:
 *  consume (or copy) a frame before fetching the next one. */
typedef struct {
    int64_t      frame_index;   /**< m */
    int64_t      sample_time;   /**< m * hop_samples (frame time, input samples) */
    double       time_seconds;  /**< sample_time / sample_rate */
    int          n_bands;       /**< number of magnitude bins (== gbr_grid_n_bands) */
    const float *mags;          /**< n_bands magnitudes in band order (index 0 =
                                     highest frequency, n_bands-1 = lowest) */
} Gbr_Grid_Frame;

typedef struct Gbr_Grid Gbr_Grid;

/** Create a grid from cfg. Sample rate and hop must be positive. The scale
 *  must satisfy gbr_log_fq_scale_init() after converting Hz to cycles/sample,
 *  including f_min strictly below Nyquist.
 *  Returns NULL on bad config or allocation failure. */
Gbr_Grid *gbr_grid_new(const Gbr_Grid_Config *cfg);

/** Destroy a grid and release all its resources. */
void gbr_grid_destroy(Gbr_Grid *g);

/** Number of frequency bins (constant-Q bandpass bands). Fixed after _new. */
int gbr_grid_n_bands(const Gbr_Grid *g);

/** Center frequency (Hz) of bin b, for b in [0, gbr_grid_n_bands). */
double gbr_grid_band_frequency(const Gbr_Grid *g, int b);

/** Fixed algorithmic delay in input samples: the analyzer's worst-case filter
 *  look-ahead (overlap margin M). A frame centered at sample c becomes
 *  available once roughly c + M samples have been fed (internally frames are
 *  released a block at a time, so the actual point can be slightly later — up
 *  to one internal block — but never more than that beyond c + M), or
 *  immediately on gbr_grid_flush. Lets callers bound end-to-end latency. */
int64_t gbr_grid_latency_samples(const Gbr_Grid *g);

/** Internal core-block length in input samples. Frames whose center falls in a
 *  block [blk0, blk1) become final once fed_end >= blk1 + latency_samples (or on
 *  flush). Exposing it lets a caller compute the worst-case startup delay
 *  exactly: the first frame (center 0) is ready after one block + the look-ahead
 *  margin, i.e. gbr_grid_block_samples + gbr_grid_latency_samples input samples. */
int64_t gbr_grid_block_samples(const Gbr_Grid *g);

/** Append n mono input samples. Cheap: just buffers; analysis happens lazily in
 *  gbr_grid_next. Returns 1 on success. A nonempty feed after flush,
 *  invalid input or allocation failure returns 0 and stops the stream. */
int gbr_grid_feed(Gbr_Grid *g, const float *samples, int64_t n);

/** Returns 1 after a feed or analysis failure. Check after draining to
 *  distinguish failure from normal exhaustion. Destroy a failed grid. */
int gbr_grid_failed(const Gbr_Grid *g);

/** Return the next ready frame, or NULL if none are ready yet (feed more
 *  samples, or flush). Call repeatedly to drain. The returned pointer and its
 *  mags buffer are owned by g and valid only until the next gbr_grid_next call;
 *  consume (or copy) the frame before fetching the next one. */
const Gbr_Grid_Frame *gbr_grid_next(Gbr_Grid *g);

/** Signal end-of-stream: makes all remaining buffered frames emittable, with
 *  filter support clipped at the true signal end. After flush, drain with
 *  gbr_grid_next. */
void gbr_grid_flush(Gbr_Grid *g);

#ifdef __cplusplus
}
#endif

#endif

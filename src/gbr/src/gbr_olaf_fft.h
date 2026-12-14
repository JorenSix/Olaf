// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// gbr_olaf_fft — an Olaf-FFT-shaped adapter over the gbr_grid constant-Q grid.
//
// Olaf (github.com/JorenSix/olaf) is a fingerprinter whose front end runs a
// linear FFT per audio block, forms a power spectrum, and feeds magnitude
// columns to a 2-D max-filter peak picker. This module lets gbr's constant-Q
// transform stand in for that FFT, giving evenly spaced LOG bins (much finer
// low-frequency resolution) while preserving Olaf's "one magnitude column per
// hop" drive model. Olaf's peak picker and hashing treat the frequency bin as
// an opaque index, so a log axis drops in without touching them.
//
// Drive model (matches Olaf's stream processor):
//   - Olaf advances by one HOP (audioStepSize, e.g. 128 samples) per step and
//     wants one magnitude column back per step.
//   - This adapter takes the FRESH hop only (it owns analysis overlap
//     internally via gbr_grid) — do NOT pre-window or pass a full overlapping
//     analysis block.
//
//   Gbr_Olaf_FFT *f = gbr_olaf_fft_new(16000, 128, 48.0, 20.0, 440.0);
//   int n = gbr_olaf_fft_n_bins(f);
//   float *mags = malloc(n * sizeof(float));
//   int hop_index = 0;
//   while (read_hop(buf, 128)) {            // 128 fresh samples
//       if (gbr_olaf_fft_forward(f, buf, mags))   // 1 => column produced
//           consume(mags, n, hop_index - gbr_olaf_fft_delay_hops(f));
//       hop_index++;
//   }
//   while (gbr_olaf_fft_flush(f, mags))     // drain the tail
//       consume(mags, n, ...);
//   gbr_olaf_fft_destroy(f);
//
// IMPORTANT contract differences from Olaf's native FFT (the caller adapts):
//   * MAGNITUDE: this writes gbr-native AMPLITUDE |coef|, NOT power. Olaf's EP
//     extractor uses power (re^2+im^2). To match, square each value on the Olaf
//     side: m = mags[k]; power = m * m.
//   * BIN ORDER: bins are in gbr-native order — index 0 = HIGHEST frequency,
//     n_bins-1 = lowest (the Gaborator convention). Olaf indexes ascending; the
//     hash treats the bin as opaque so order is cosmetic, but reverse if you
//     want frequencyBin to increase with pitch.
//   * BIN COUNT: n_bins == gbr_olaf_fft_n_bins (constant-Q band count), NOT
//     audioBlockSize/2. Re-tune Olaf's vertical (frequency) max-filter width
//     accordingly (a one-third-octave window ~= bands_per_octave/3, made odd).
//   * STARTUP DELAY: constant-Q low-frequency filters are long, so the first
//     column appears after a fixed delay (gbr_olaf_fft_delay_hops hops) — far
//     larger than Olaf's own filter latency. The delay is fixed and known up
//     front. Subtract it from the input hop index or count output columns
//     from zero, including during flush.

#ifndef GBR_OLAF_FFT_H
#define GBR_OLAF_FFT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Gbr_Olaf_FFT Gbr_Olaf_FFT;

/** Create an adapter. hop_samples = Olaf audioStepSize (e.g. 128); sample_rate
 *  = Olaf audioSampleRate (e.g. 16000); bands_per_octave / f_min / f_ref pick
 *  the constant-Q resolution (these REPLACE blockSize as the resolution knob).
 *  Returns NULL on bad config or allocation failure. */
Gbr_Olaf_FFT *gbr_olaf_fft_new(double sample_rate, int hop_samples,
                               double bands_per_octave, double f_min,
                               double f_ref);

/** Destroy an adapter and release all its resources. */
void gbr_olaf_fft_destroy(Gbr_Olaf_FFT *f);

/** Number of constant-Q magnitude bins (== gbr_grid_n_bands). Fixed after _new.
 *  This is the analogue of Olaf's audioBlockSize/2. */
int gbr_olaf_fft_n_bins(const Gbr_Olaf_FFT *f);

/** Center frequency (Hz) of bin b, for b in [0, gbr_olaf_fft_n_bins). Bins are
 *  gbr-native order: b=0 highest frequency, n_bins-1 lowest. */
double gbr_olaf_fft_bin_frequency(const Gbr_Olaf_FFT *f, int b);

/** Fixed startup delay in HOPS: the column produced by the forward call at hop
 *  index k corresponds to input hop (k - delay). Lets the caller form a correct
 *  time index. Fixed for the lifetime of the adapter. */
int gbr_olaf_fft_delay_hops(const Gbr_Olaf_FFT *f);

/** Returns 1 after a grid failure. Check when forward or flush returns 0
 *  to distinguish failure from startup or normal exhaustion. */
int gbr_olaf_fft_failed(const Gbr_Olaf_FFT *f);

/** Feed exactly hop_samples NEW input samples (the freshest hop). If a
 *  magnitude column is ready, write n_bins floats of |coef| into mags_out and
 *  return 1; otherwise return 0 (still inside the startup delay). mags_out must
 *  hold at least gbr_olaf_fft_n_bins floats. */
int gbr_olaf_fft_forward(Gbr_Olaf_FFT *f, const float *hop_in, float *mags_out);

/** End-of-stream drain: flush the underlying grid (on first call) and emit one
 *  remaining column per call into mags_out, returning 1 while a column is
 *  produced and 0 once fully drained. */
int gbr_olaf_fft_flush(Gbr_Olaf_FFT *f, float *mags_out);

#ifdef __cplusplus
}
#endif

#endif

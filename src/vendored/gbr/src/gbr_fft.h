// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// FFT primitives for the ANSI C port of Gaborator (PFFFT backend).
//
// Two flavors, matching the C++ library's gaborator/fft_pffft.h:
//   - Gbr_FFT : complex -> complex, transform size n (multiple of 16)
//   - Gbr_RFFT: real    -> complex, transform size n (multiple of 32)
//
// Only prime factors 2, 3 and 5 are supported. The maximum size is 2^26.
//
// Both directions are UNNORMALIZED (PFFFT convention): a forward followed by
// an inverse multiplies the data by n. Buffers passed in/out must be 16-byte
// aligned (use gbr_fft_aligned_malloc / _free for caller buffers).
//
// Complex data is stored as interleaved float pairs: re,im,re,im,...
//
// Phase 2 of the port: this is the only numeric primitive; no Gabor math here.

#ifndef GBR_FFT_H
#define GBR_FFT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Aligned allocator for FFT buffers. Returns NULL on overflow or failure. */
void *gbr_fft_aligned_malloc(size_t nb_bytes);
void  gbr_fft_aligned_free(void *p);

/* ---- Complex <-> complex FFT ------------------------------------------ */

/** @brief Opaque complex FFT state of a fixed size n. */
typedef struct Gbr_FFT Gbr_FFT;

/** @brief Create a complex FFT of size n (n must be a multiple of 16).
 *  @return NULL for unsupported sizes or on detected allocation failure. */
Gbr_FFT *gbr_fft_new(unsigned int n);

/** @brief Forward transform. in/out: n interleaved complex floats, aligned. */
void gbr_fft_forward(Gbr_FFT *f, const float *in, float *out);

/** @brief Inverse (unnormalized) transform. Same layout as forward. */
void gbr_fft_inverse(Gbr_FFT *f, const float *in, float *out);

void gbr_fft_destroy(Gbr_FFT *f);

/* ---- Real <-> complex FFT --------------------------------------------- */

/** @brief Opaque real FFT state of a fixed size n. */
typedef struct Gbr_RFFT Gbr_RFFT;

/** @brief Create a real FFT of size n (n must be a multiple of 32).
 *  @return NULL for unsupported sizes or on detected allocation failure. */
Gbr_RFFT *gbr_rfft_new(unsigned int n);

/**
 * @brief Forward real transform.
 * @param f   real FFT created by gbr_rfft_new().
 * @param in  n real floats.
 * @param out n interleaved complex floats. Only bins [0, n/2] are written;
 *            out[0].im and out[n/2].im are forced to 0, with the DC and
 *            Nyquist real values placed in out[0].re and out[n/2].re
 *            respectively (matching gaborator/fft_pffft.h).
 */
void gbr_rfft_forward(Gbr_RFFT *f, const float *in, float *out);

/**
 * @brief Inverse (unnormalized) real transform.
 * @param f   real FFT created by gbr_rfft_new().
 * @param in  read-only complex spectrum as produced by the forward transform.
 * @param out n real floats.
 */
void gbr_rfft_inverse(Gbr_RFFT *f, const float *in, float *out);

void gbr_rfft_destroy(Gbr_RFFT *f);

#ifdef __cplusplus
}
#endif

#endif

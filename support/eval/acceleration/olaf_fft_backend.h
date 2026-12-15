// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct Backend Backend;
/** One workspace per recording. PCM includes 768 leading and 128 trailing zeros. */
Backend *backend_new(int capacity, const float *window, const float *pcm, size_t samples);
/** Produce count consecutive 512-bin power spectra, including packed DC/Nyquist. */
void backend_power(Backend *b, int first, int count, float *out);
void backend_destroy(Backend *b);
#ifdef __cplusplus
}
#endif

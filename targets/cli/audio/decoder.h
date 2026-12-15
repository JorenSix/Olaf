// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct Decoder Decoder;
/** Limit process-wide FFmpeg logging to errors before starting workers. */
void audio_init(void);
/** Borrow data until destroy, or read a file when data is NULL. A NULL path selects stdin. */
Decoder *audio_open(const char *path, const uint8_t *data, size_t size, int rate, int raw);
/** Read up to count mono samples. Negative means failure, zero means EOF. */
int audio_read(void *decoder, float *out, int count);
/** Start the next window, returning 1, EOF (0), or a negative error. */
int audio_next(Decoder *d, int64_t duration, int overlap);
/** Release the decoder and all internal buffers. */
void audio_destroy(Decoder *d);
/** Iterate container metadata. Returned strings are borrowed until destroy. */
const void *audio_tag(Decoder *, const void *previous, const char **key, const char **value);
/** Write mono f32le or PCM16 WAV to a caller-selected export path. */
int audio_export(Decoder *, const char *path, int wav);
/** Produce stereo preview bytes. Release with audio_free. */
int audio_preview(Decoder *, double start, double seconds, int wav, uint8_t **bytes);
void audio_free(void *bytes);

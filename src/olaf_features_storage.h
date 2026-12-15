// SPDX-License-Identifier: AGPL-3.0-or-later
/** @file olaf_features_storage.h
 * @brief Storage layout for static FFT streams. Members are implementation details.
 */
#ifndef OLAF_FEATURES_STORAGE_H
#define OLAF_FEATURES_STORAGE_H
#include "olaf_features.h"

/** @cond INTERNAL */
enum { OLAF_BINS = 512, OLAF_MASK_BYTES = OLAF_BINS / 8 };

struct Olaf_EP_Extractor {
    const Olaf_Config *config;
    float *maxes, *time_slice;
    unsigned char *masks;
    float latest[OLAF_BINS];
    struct extracted_event_points eventPoints;
    int head, filled;
    size_t overflows;
};

struct Olaf_FP_Extractor {
    int triplet_limit;
    struct extracted_fingerprints fingerprints;
    const Olaf_Config *config;
    size_t total_fp_extracted, overflows;
    bool verbose, warn;
};

struct Olaf_Features {
    Olaf_EP_Extractor ep;
    Olaf_FP_Extractor fp;
    Olaf_Feature_Reader *reader;
    struct eventpoint *snapshot;
    Olaf_Feature_Totals totals;
    Olaf_Status status;
};

/** Fixed capacities shared with olaf_config_esp_32(). Desktop configurations
 * can instead bind one allocation sized at runtime with olaf_features_bytes. */
#ifdef ARDUINO_ARCH_ESP32
enum { OLAF_ROWS = 12 };
#else
enum { OLAF_ROWS = 24 };
#endif
enum { OLAF_POINTS = 50, OLAF_PRINTS = 30 };
/** @endcond */

/** Static FFT workspace. Declare one instance per stream outside the task stack.
 * Pass its address to olaf_features_init and leave the fields untouched. */
struct Olaf_Feature_Stream {
    /** @cond INTERNAL */
    Olaf_Features state;
    float maxima[OLAF_ROWS * OLAF_BINS], slice[OLAF_ROWS];
    unsigned char masks[OLAF_ROWS * OLAF_MASK_BYTES];
    struct eventpoint points[OLAF_POINTS], snapshot[OLAF_POINTS];
    struct fingerprint prints[OLAF_PRINTS];
    /** @endcond */
};
#endif

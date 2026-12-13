// SPDX-License-Identifier: AGPL-3.0-or-later
/**
 * @file olaf_diagnostics.h
 * @brief Inspect the indexing pipeline without opening a database.
 */
#ifndef OLAF_DIAGNOSTICS_H
#define OLAF_DIAGNOSTICS_H

#include "olaf_config.h"

/**
 * Write JSON Lines for one raw PCM file to stdout. Frequencies are in Hz.
 * Supply a 64-digit hexadecimal profile and set spectra for full frame data.
 * @return False on invalid input, extraction failure or output error.
 */
bool olaf_diagnostics_print(Olaf_Config *config, const char *path, const char *preset, const char *profile,
                            int bands, int low, int high, int reference, bool spectra);

/** Print the same diagnostics using the configured invariant index limit. */
bool olaf_diagnostics_print_index(Olaf_Config *config, const char *path, const char *preset, const char *profile,
                            int bands, int low, int high, int reference, int index_triplets, bool spectra);

#endif

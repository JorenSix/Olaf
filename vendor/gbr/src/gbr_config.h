// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Compile-time configuration for the ANSI C port of Gaborator.
//
// Analogue of olaf's olaf_config.h: central place for the float type, FFT
// size constraints, alignment, and version. Kept dependency-free so every
// module can include it.

#ifndef GBR_CONFIG_H
#define GBR_CONFIG_H

#include <stddef.h>

#define GBR_VERSION_MAJOR 0
#define GBR_VERSION_MINOR 1
#define GBR_VERSION_PATCH 1

// The port targets single precision only (the float path of the C++ library,
// which is the one backed by PFFFT). The double path is intentionally absent.
typedef float gbr_real;

// PFFFT requires the ordered real transform length to be a multiple of 32 and
// the complex transform length a multiple of 16. The C++ library encodes the
// stricter bound as GABORATOR_MIN_FFT_SIZE (see gaborator/fft.h); mirror it.
#define GBR_MIN_FFT_SIZE 32

// PFFFT requires 16-byte aligned input/output/work buffers.
#define GBR_FFT_ALIGN 16

#endif

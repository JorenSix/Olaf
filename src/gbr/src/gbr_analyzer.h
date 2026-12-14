// This file is part of cgaborator (gbr), an ANSI C port of the Gaborator
// library. Gaborator is Copyright (C) 1992-2023 Andreas Gustafsson
// (https://gaborator.com/). Port portions Copyright (C) 2026 Joren Six.
// Licensed under the GNU Affero General Public License, version 3 only.
// See the files LICENSE and NOTICE.
//
// Analyzer construction for the ANSI C port of Gaborator (analysis path only).
//
// Ports the setup performed by the gaborator::analyzer<float> constructor
// (gaborator.h:1854-2000 and the make_* helpers it calls), restricted to the
// analysis direction (dir[0] in the C++ code). Synthesis kernels, dual
// kernels, equalization, and mock bands are intentionally dropped: they affect
// only synthesis output and do not change analysis coefficients.
//
// The structs are exposed (not opaque) so the analyze loop in gbr_analyze.c
// can read the band/zone/plan tables and kernels directly, mirroring how the
// C++ analyze_sliced() reaches into the analyzer.

#ifndef GBR_ANALYZER_H
#define GBR_ANALYZER_H

#include "gbr_fft.h"
#include "gbr_scale.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Per-band, per-plan data (analysis direction of gaborator::band_plan). */
typedef struct {
    unsigned int sftsize;       /* size of the short FFT spanning the band */
    unsigned int sftsize_log2;
    Gbr_FFT *sft;               /* complex FFT of size sftsize (shared/cached) */
    float *kernel;              /* sftsize real frequency-domain kernel values */
    float *shift_kernel;        /* sftsize interleaved complex shift values */
    int fq_offset_int;          /* big-FFT bin of the left window edge */
    double center;              /* center frequency in FFT bins */
    int icenter;                /* center rounded to nearest bin */
} Gbr_Band_Plan;

/* Frequency band parameters shared between octaves in a zone (analysis only). */
typedef struct {
    int dc;                     /* nonzero for the lowpass (DC) band */
    double ff;                  /* center (bp) or corner (lp) frequency */
    double ffsd;                /* bandpass Gaussian standard deviation */
    int step_log2;              /* log2(octave subsamples per coefficient) */
    double ff_support;          /* one-sided frequency-domain support */
    double time_support;        /* time-domain support, octave subsamples */
    Gbr_Band_Plan *plans;       /* one per analysis plan */
    int n_plans;
} Gbr_Band_Params;

/* A set of octaves with identical parameters (analysis only). */
typedef struct {
    Gbr_Band_Params **bandparams; /* by decreasing freq; DC band last */
    int n_bandparams;
    int max_step_log2;
    int oct_support;            /* widest time-domain support, octave subsamples */
    int fat_size;               /* FFT padding incl. alignment, octave subsamples */
} Gbr_Zone;

/* Per-band data never shared between octaves. */
typedef struct {
    int oct;
    int obno;
} Gbr_Band_Info;

/* Per-octave parameters. */
typedef struct {
    Gbr_Zone *z;
    int n_bands;
    int n_bands_above;          /* total bands in higher-frequency octaves */
} Gbr_Octave;

/* Downsampling (decimation) filter, shared by all plans. */
typedef struct {
    double f0;                  /* passband edge, downsampled rate */
    double ff;                  /* -6 dB transition frequency */
    double ff_sd;               /* frequency-domain standard deviation */
    double time_support;        /* one-sided support, lower (downsampled) rate */
} Gbr_Ds_Filter;

/* Per-plan downsampling parameters. */
typedef struct {
    unsigned int sftsize;       /* size of the post-decimation real IFFT */
    float *kernel;              /* sftsize real frequency-domain kernel */
    Gbr_RFFT *rsft;             /* real FFT of size sftsize (shared/cached) */
} Gbr_Ds_Plan;

/* An analysis plan keyed on FFT size. */
typedef struct {
    unsigned int fftsize;       /* main FFT size, a power of two */
    unsigned int fftsize_log2;
    double inv_fftsize_double;
    float inv_fftsize_t;
    unsigned int sftsize_max;   /* largest band sftsize in this plan */
    Gbr_Ds_Plan dsplan;
    Gbr_RFFT *rft;              /* real FFT of size fftsize (shared/cached) */
} Gbr_Plan;

/* Per-octave coefficient metadata (groups of bands with equal step). */
typedef struct {
    int step_log2;
    int n_bands;
    int n_bands_above;
} Gbr_Oct_Coefs_Meta;

/* The analyzer (analysis path of gaborator::analyzer<float>). */
typedef struct Gbr_Analyzer {
    Gbr_Parameters params;
    Gbr_Log_Fq_Scale scale;
    Gbr_Ds_Filter ds;

    int n_bandpass_bands_total;
    int n_bands_total;          /* includes the lowpass band */
    int n_octaves;
    int max_step_log2;

    Gbr_Band_Info *bands;       /* n_bands_total entries */
    Gbr_Octave *octaves;        /* n_octaves entries */
    Gbr_Zone **zones;           /* n_zones entries */
    int n_zones;

    Gbr_Plan *plans;            /* n_plans entries */
    int n_plans;

    unsigned int fftsize_max;
    unsigned int sftsize_max;

    /* Coefficient metadata: contiguous band groups with equal step_log2.
     * Mirrors gaborator::coefs_meta (analysis fields only). cmeta_oct[gbno]
     * gives the group index for band gbno; group step_log2 follows. */
    int cmeta_slice_len_log2;   /* 8, matching C++ */
    int cmeta_n_octaves;
    int *cmeta_band_oct;        /* n_bands_total entries: group per band */
    int *cmeta_band_obno;       /* n_bands_total entries: index within group */
    Gbr_Oct_Coefs_Meta *cmeta_octaves; /* cmeta_n_octaves entries */

    /* Owned FFT engine caches (size -> engine), so destroy frees each once. */
    Gbr_FFT **fft_cache;
    unsigned int *fft_cache_size;
    int n_fft_cache;
    Gbr_RFFT **rfft_cache;
    unsigned int *rfft_cache_size;
    int n_rfft_cache;
} Gbr_Analyzer;

/** Build an analyzer for the given parameters and scale. Returns NULL on
 *  invalid parameters or allocation failure. */
Gbr_Analyzer *gbr_analyzer_new(const Gbr_Parameters *params,
                               const Gbr_Log_Fq_Scale *scale);

void gbr_analyzer_destroy(Gbr_Analyzer *a);

/* --- Accessors used by the analyze loop (mirror the C++ inline helpers) --- */

/** log2 of the time step of band gbno: bp->step_log2 + oct. */
int gbr_analyzer_band_step_log2(const Gbr_Analyzer *a, int gbno);

/** FFT padding for octave oct (zone fat_size). */
unsigned int gbr_analyzer_fat_size(const Gbr_Analyzer *a, int oct);

/** Minimum time alignment for octave oct: 1 << zone max_step_log2. */
int gbr_analyzer_align(const Gbr_Analyzer *a, int oct);

/** gbno of band obno in octave oct: obno + octaves[oct].n_bands_above. */
int gbr_analyzer_bno_merge(const Gbr_Analyzer *a, int oct, int obno);

#ifdef __cplusplus
}
#endif

#endif

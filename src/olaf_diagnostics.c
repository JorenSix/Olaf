// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_diagnostics.c
 *
 * @brief Print spectra, peaks and fingerprints of a file without opening a database.
 */

#include "olaf_diagnostics.h"
#include "olaf_spectral_frontend.h"
#include "olaf_features.h"
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#ifdef OLAF_GABOR
#include "olaf_log_peaks.h"
#include "olaf_geometry.h"
#include "gbr_analyzer.h"

/* gbr_grid exposes a uniform grid but not the native sampling intervals.
 * Recreate its analysis plan for diagnostics only. No PCM is analyzed twice. */
static bool band_steps(const Olaf_Spectral_Config *cfg, const Olaf_Frequency_Axis *axis,
                       uint64_t *steps) {
    Gbr_Log_Fq_Scale scale;
    if (!gbr_log_fq_scale_init(&scale,cfg->bands_per_octave,
                               cfg->minimum_frequency/cfg->sample_rate,
                               cfg->reference_frequency/cfg->sample_rate)) return false;
    Gbr_Parameters params;
    gbr_parameters_init(&params);
    Gbr_Analyzer *a=gbr_analyzer_new(&params,&scale);
    if (!a) return false;
    size_t i=0;
    for (int band=a->n_bandpass_bands_total-1; band>=0; --band) {
        double hz=gbr_scale_bandpass_band_ff(&scale,band)*cfg->sample_rate;
        if (hz<cfg->minimum_frequency || hz>cfg->maximum_frequency) continue;
        int shift=gbr_analyzer_band_step_log2(a,band);
        if (i>=axis->bin_count || hz!=axis->frequency_hz[i] || shift<0 || shift>=63) {
            gbr_analyzer_destroy(a);
            return false;
        }
        steps[i++]=UINT64_C(1)<<shift;
    }
    gbr_analyzer_destroy(a);
    return i==axis->bin_count;
}
#endif

static bool fingerprint(void *ctx, uint64_t key, uint32_t frame) {
    (void)ctx;
    return printf("{\"type\":\"fingerprint\",\"frame\":%" PRIu32 ",\"hash\":%" PRIu64 "}\n",
                  frame, key) > 0;
}

static bool peak(void *ctx, int64_t frame, int bin, float value) {
    if (!isfinite(value) ||
        printf("{\"type\":\"peak\",\"frame\":%" PRId64 ",\"bin\":%d,\"value\":%.9g}\n",
               frame, bin, value) < 0) return false;
#ifdef OLAF_GABOR
    if (ctx) return olaf_geometry_peak(ctx, frame, bin, value);
#else
    (void)ctx;
#endif
    return true;
}

static bool print_features(Olaf_Features *stream, Olaf_Feature_Reader *input, const float *power) {
    input->frames = power;
    input->count = power != NULL;
    input->closed = !power;
    Olaf_Feature_Batch batch;
    Olaf_Status status;
    while ((status = olaf_features_next(stream, &batch)) == OLAF_READY) {
        for (size_t i = 0; i < batch.peak_count; ++i) {
            struct eventpoint p = batch.peaks[i];
            if (!peak(NULL, p.timeIndex, p.frequencyBin, p.magnitude)) return false;
        }
        for (size_t i = 0; i < batch.fingerprint_count; ++i) {
            struct fingerprint f = batch.fingerprints[i];
            if (!fingerprint(NULL, olaf_fp_extractor_hash(f), f.timeIndex1)) return false;
        }
    }
    return status == (power ? OLAF_NEED_INPUT : OLAF_EOF);
}

static bool spectrum(const Olaf_Spectral_Frame *f) {
    for (size_t i = 0; i < f->bin_count; ++i)
        if (!isfinite(f->power[i])) return false;
    printf("{\"type\":\"spectrum\",\"frame\":%" PRId64 ",\"sample\":%" PRId64 ",\"values\":[",
           f->frame_index, f->sample_time);
    for (size_t i = 0; i < f->bin_count; ++i) printf("%s%.9g", i ? "," : "", f->power[i]);
    return puts("]}") >= 0 && !ferror(stdout);
}

bool olaf_diagnostics_print_index(Olaf_Config *config, const char *path, const char *preset, const char *profile,
                            int bands, int low, int high, int reference, int index_triplets, bool spectra) {
    (void)index_triplets;
    if (!config || !path || !preset || !profile) return false;
    for (size_t i = 0; i < 64; ++i)
        if (!profile[i] || !strchr("0123456789abcdefABCDEF", profile[i])) return false;
    bool gabor = strcmp(preset, "olaf") && strcmp(preset, "olaf-lite");
    if (gabor && strcmp(preset, "gabor-pair") && strcmp(preset, "gabor-triplet") &&
        strcmp(preset, "robust")) return false;
    const Olaf_Spectral_Config settings = {
        .gabor = gabor, .sqrt_magnitude = !gabor && config->sqrtMagnitude,
        .sample_rate = config->audioSampleRate, .hop = config->audioStepSize,
        .bands_per_octave = bands, .minimum_frequency = low,
        .maximum_frequency = high, .reference_frequency = reference
    };
    bool ok = false;
    FILE *input = config->pcmRead ? NULL : fopen(path, "rb");
    if (!input && !config->pcmRead) return false;
    Olaf_Spectral_Frontend *s = olaf_spectral_frontend_new(&settings);
    const Olaf_Frequency_Axis *axis = olaf_spectral_frontend_axis(s);
    Olaf_Feature_Reader reader = {.power = true};
    void *workspace = NULL;
    Olaf_Features *features = NULL;
#ifdef OLAF_GABOR
    uint64_t steps[512];
    Olaf_Log_Peaks *peaks = NULL;
    Olaf_Geometry *geometry = NULL;
#endif
    if (!s) goto cleanup;
    if (gabor) {
#ifdef OLAF_GABOR
        if (axis->bin_count>512 || !band_steps(&settings,axis,steps)) goto cleanup;
        int strategy = !strcmp(preset, "robust") ? OLAF_GEOMETRY_INVARIANT :
                       !strcmp(preset, "gabor-pair") ? OLAF_GEOMETRY_PAIR : OLAF_GEOMETRY_TRIPLET;
        peaks = olaf_log_peaks_new(axis->bin_count, config->filterSizeFrequency,
                                   config->filterSizeTime, config->minEventPointMagnitude);
        geometry = strategy == OLAF_GEOMETRY_INVARIANT
            ? olaf_geometry_invariant_new(bands, index_triplets, fingerprint, NULL)
            : olaf_geometry_new(strategy, bands, fingerprint, NULL);
        if (!peaks || !geometry) goto cleanup;
#else
        goto cleanup;
#endif
    } else {
        size_t bytes = olaf_features_bytes(config);
        workspace = malloc(bytes);
        features = olaf_features_bind(workspace, bytes, config, &reader);
        if (!features) goto cleanup;
    }
    printf("{\"type\":\"axis\",\"preset\":\"%s\",\"profile\":\"%.64s\",\"sample_rate\":%d,\"hop\":%d,"
           "\"bands_per_octave\":%.9g,\"unit\":\"%s\",\"latency_samples\":%" PRId64
           ",\"block_samples\":%" PRId64 ",\"hz\":[", preset, profile, settings.sample_rate, settings.hop,
           axis->bands_per_octave, settings.sqrt_magnitude ? "amplitude" : "power",
           olaf_spectral_frontend_latency_samples(s), olaf_spectral_frontend_block_samples(s));
    for (size_t i = 0; i < axis->bin_count; ++i)
        printf("%s%.17g", i ? "," : "", axis->frequency_hz[i]);
#ifdef OLAF_GABOR
    if (gabor) {
        printf("],\"native_step_samples\":[");
        for (size_t i=0; i<axis->bin_count; ++i)
            printf("%s%" PRIu64, i ? "," : "", steps[i]);
    }
#endif
    puts("]}");
    uint64_t sample_count = 0;
    float samples[1024];
    for (;;) {
        int n = config->pcmRead ? config->pcmRead(config->pcmContext,samples,1024) : (int)fread(samples, sizeof(float), 1024, input);
        if (n < 0 || n > 1024 || (input && ferror(input)) || !olaf_spectral_frontend_feed(s, samples, n)) goto cleanup;
        sample_count += n;
        bool done = n < 1024;
        if (done && !olaf_spectral_frontend_flush(s)) goto cleanup;
        Olaf_Spectral_Frame f;
        while (olaf_spectral_frontend_next(s, &f)) {
            if (spectra && !spectrum(&f)) goto cleanup;
#ifdef OLAF_GABOR
            if (gabor) {
                if (!olaf_log_peaks_feed(peaks, &f, peak, geometry)) goto cleanup;
                continue;
            }
#endif
            if (!print_features(features, &reader, f.power)) goto cleanup;
        }
        if (olaf_spectral_frontend_failed(s)) goto cleanup;
        if (done) break;
    }
#ifdef OLAF_GABOR
    if (gabor && (!olaf_log_peaks_flush(peaks, peak, geometry) ||
                  !olaf_geometry_flush(geometry))) goto cleanup;
#endif
    if (features && !print_features(features, &reader, NULL)) goto cleanup;
    printf("{\"type\":\"end\",\"samples\":%" PRIu64 "}\n", sample_count);
    ok = fflush(stdout) == 0 && !ferror(stdout);
cleanup:
#ifdef OLAF_GABOR
    olaf_geometry_destroy(geometry);
    olaf_log_peaks_destroy(peaks);
#endif
    free(workspace);
    olaf_spectral_frontend_destroy(s);
    if (input) fclose(input);
    return ok;
}

bool olaf_diagnostics_print(Olaf_Config *config, const char *path, const char *preset, const char *profile,
                            int bands, int low, int high, int reference, bool spectra) {
    return olaf_diagnostics_print_index(config,path,preset,profile,bands,low,high,reference,5,spectra);
}

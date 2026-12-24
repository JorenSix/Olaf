// SPDX-License-Identifier: AGPL-3.0-or-later
/** @file olaf_wasm_inspector.c
 *  @brief Offline PCM inspection and file-to-file matching for the browser.
 */
#include "olaf_config.h"
#include "olaf_db.h"
#include "olaf_features.h"
#include "olaf_fp_matcher_internal.h"
#include "olaf_geometry.h"
#include "olaf_log_peaks.h"
#include "olaf_spectral_frontend.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/** @cond INTERNAL */
#define IMPORT(name) __attribute__((import_module("env"), import_name(#name)))
#define EXPORT(name) __attribute__((export_name(#name)))

IMPORT(olaf_inspect_axis)
void olaf_inspect_axis(const double *hz, size_t bins, int sample_rate, int hop, int power_exponent);
IMPORT(olaf_inspect_frame)
void olaf_inspect_frame(uint32_t frame, const float *power, size_t bins);
IMPORT(olaf_inspect_peak)
void olaf_inspect_peak(uint32_t frame, int bin, float power);
IMPORT(olaf_inspect_fingerprint)
void olaf_inspect_fingerprint(uint32_t key_lo, uint32_t key_hi,
                               int t1, int f1, int t2, int f2, int t3, int f3);
IMPORT(olaf_inspect_result)
void olaf_inspect_result(double offset, double time_factor, double pitch_factor,
                          double start, double stop, uint32_t count, double score, int ambiguous);
IMPORT(olaf_inspect_evidence)
void olaf_inspect_evidence(uint32_t query_fingerprint, uint32_t reference_fingerprint);

enum Strategy { FFT_TRIPLET, FFT_PAIR, GABOR_PAIR, GABOR_TRIPLET, ROBUST };
enum { GABOR_WINDOW = 3750, GABOR_BANDS = 24, ROBUST_BANDS = 36 };

/** @endcond */

/** Analysis state of one inspected file for the selected strategy. */
struct Olaf_Inspector {
    Olaf_Config *config;
    Olaf_Spectral_Frontend *frontend;
    Olaf_Feature_Reader input;
    Olaf_Features *features;
    void *workspace;
    Olaf_Log_Peaks *log_peaks;
    Olaf_Geometry *geometry;
    int strategy;
    bool closed;
};

/* The browser inspector uses the desktop preset defaults. */
static Olaf_Config *preset(int strategy) {
    Olaf_Config *c = olaf_config_default();
    if (!c) return NULL;
    if (strategy != FFT_TRIPLET) c->searchRange = 5;
    if (strategy == FFT_PAIR || strategy == GABOR_PAIR) c->numberOfEPsPerFP = 2;
    if (strategy >= GABOR_PAIR) {
        c->filterSizeFrequency = strategy == ROBUST ? 13 : 9;
        c->halfFilterSizeFrequency = c->filterSizeFrequency/2;
        c->minEventPointMagnitude = strategy == ROBUST ? 0.00001f : 0.0001f;
        c->minFrequencyBin = 0;
        if (strategy == ROBUST) {
            c->filterSizeTime = 32;
            c->halfFilterSizeTime = 16;
        } else {
            c->minMatchCount = 32;
        }
    }
    return c;
}

static int bands_for(int strategy) {
    return strategy == ROBUST ? ROBUST_BANDS : GABOR_BANDS;
}

static int geometry_for(int strategy) {
    if (strategy == ROBUST) return OLAF_GEOMETRY_INVARIANT;
    return strategy == GABOR_PAIR ? OLAF_GEOMETRY_PAIR : OLAF_GEOMETRY_TRIPLET;
}

static bool ignore_key(void *ctx, uint64_t key, uint32_t frame) {
    (void)ctx;
    (void)key;
    (void)frame;
    return true;
}

static void fingerprint_points(void *ctx, uint64_t key,
                               const struct Olaf_Geometry_Point *p, size_t n) {
    (void)ctx;
    olaf_inspect_fingerprint((uint32_t)key,(uint32_t)(key >> 32),
        (int)p[0].frame,p[0].bin,(int)p[1].frame,p[1].bin,
        n == 3 ? (int)p[2].frame : -1,n == 3 ? p[2].bin : -1);
}

static bool log_peak(void *ctx, int64_t frame, int bin, float power) {
    struct Olaf_Inspector *inspector = ctx;
    if (frame < 0 || frame >= INT_MAX) return false;
    olaf_inspect_peak((uint32_t)frame,bin,power);
    return olaf_geometry_peak(inspector->geometry,frame,bin,power);
}

static bool classic_features(struct Olaf_Inspector *inspector, const float *power) {
    inspector->input.frames = power;
    inspector->input.count = power != NULL;
    inspector->input.closed = !power;
    Olaf_Feature_Batch batch;
    Olaf_Status status;
    const bool triple = inspector->strategy == FFT_TRIPLET;
    while ((status = olaf_features_next(inspector->features, &batch)) == OLAF_READY) {
        for (size_t i = 0; i < batch.peak_count; ++i) {
            Olaf_Event_Point p = batch.peaks[i];
            olaf_inspect_peak((uint32_t)p.timeIndex,p.frequencyBin,p.magnitude);
        }
        for (size_t i = 0; i < batch.fingerprint_count; ++i) {
            Olaf_Fingerprint f = batch.fingerprints[i];
            uint64_t key = olaf_fp_extractor_hash(f);
            olaf_inspect_fingerprint((uint32_t)key,(uint32_t)(key >> 32),
                f.timeIndex1,f.frequencyBin1,f.timeIndex2,f.frequencyBin2,
                triple ? f.timeIndex3 : -1,triple ? f.frequencyBin3 : -1);
        }
    }
    return status == (power ? OLAF_NEED_INPUT : OLAF_EOF);
}

static bool drain(struct Olaf_Inspector *inspector) {
    Olaf_Spectral_Frame f;
    while (olaf_spectral_frontend_next(inspector->frontend,&f)) {
        if (f.frame_index < 0 || f.frame_index >= INT_MAX) return false;
        int frame = (int)f.frame_index;
        olaf_inspect_frame((uint32_t)frame,f.power,f.bin_count);
        if (inspector->log_peaks) {
            if (!olaf_log_peaks_feed(inspector->log_peaks,&f,log_peak,inspector)) return false;
            continue;
        }
        if (!classic_features(inspector, f.power)) return false;
    }
    return !olaf_spectral_frontend_failed(inspector->frontend);
}

/** Release a file analysis and its workspace. */
EXPORT(olaf_inspect_destroy)
void olaf_inspect_destroy(struct Olaf_Inspector *inspector) {
    if (!inspector) return;
    olaf_geometry_destroy(inspector->geometry);
    olaf_log_peaks_destroy(inspector->log_peaks);
    free(inspector->workspace);
    olaf_spectral_frontend_destroy(inspector->frontend);
    olaf_config_destroy(inspector->config);
    free(inspector);
}

/** Start an analysis for a reference (role 0) or query (role 1). Returns NULL on failure. */
EXPORT(olaf_inspect_create)
struct Olaf_Inspector *olaf_inspect_create(int strategy, int role) {
    if ((unsigned)strategy > ROBUST || (unsigned)role > 1) return NULL;
    struct Olaf_Inspector *inspector = calloc(1,sizeof(*inspector));
    if (!inspector) return NULL;
    Olaf_Config *c = inspector->config = preset(strategy);
    if (!c) goto fail;
    inspector->strategy = strategy;
    const Olaf_Spectral_Config sc = {
        .gabor = strategy >= GABOR_PAIR, .sqrt_magnitude = false,
        .sample_rate = c->audioSampleRate, .hop = c->audioStepSize,
        .bands_per_octave = bands_for(strategy), .minimum_frequency = 100,
        .maximum_frequency = 4000, .reference_frequency = 440
    };
    inspector->frontend = olaf_spectral_frontend_new(&sc);
    const Olaf_Frequency_Axis *axis = olaf_spectral_frontend_axis(inspector->frontend);
    if (!axis) goto fail;
    if (sc.gabor) {
        inspector->log_peaks = olaf_log_peaks_new(axis->bin_count,
            c->filterSizeFrequency,c->filterSizeTime,c->minEventPointMagnitude);
        inspector->geometry = strategy == ROBUST
            ? olaf_geometry_invariant_new(bands_for(strategy),role ? 5 : 2,ignore_key,inspector)
            : olaf_geometry_new(geometry_for(strategy),bands_for(strategy),ignore_key,inspector);
        if (!inspector->log_peaks || !inspector->geometry) goto fail;
        olaf_geometry_observe(inspector->geometry,fingerprint_points);
    } else {
        size_t bytes = olaf_features_bytes(c);
        inspector->input = (Olaf_Feature_Reader){.power = true, .query = role != 0};
        inspector->workspace = malloc(bytes);
        inspector->features = olaf_features_bind(inspector->workspace, bytes, c, &inspector->input);
        if (!inspector->features) goto fail;
    }
    olaf_inspect_axis(axis->frequency_hz,axis->bin_count,sc.sample_rate,sc.hop,10);
    return inspector;
fail:
    olaf_inspect_destroy(inspector);
    return NULL;
}

/** Consume a span of mono samples. Returns zero on error or after finish. */
EXPORT(olaf_inspect_feed)
int olaf_inspect_feed(struct Olaf_Inspector *inspector, const float *samples, size_t count) {
    if (!inspector || inspector->closed) return 0;
    bool ok = olaf_spectral_frontend_feed(inspector->frontend,samples,count) && drain(inspector);
    if (!ok) inspector->closed = true;
    return ok;
}

/** Flush delayed frames and pending fingerprints once. Returns zero on failure. */
EXPORT(olaf_inspect_finish)
int olaf_inspect_finish(struct Olaf_Inspector *inspector) {
    if (!inspector || inspector->closed) return 0;
    inspector->closed = true;
    if (!olaf_spectral_frontend_flush(inspector->frontend) || !drain(inspector)) return 0;
    if (inspector->log_peaks) {
        return olaf_log_peaks_flush(inspector->log_peaks,log_peak,inspector) &&
            olaf_geometry_flush(inspector->geometry);
    }
    return classic_features(inspector, NULL);
}

/** One reference fingerprint: key halves, frame and recording identifier.
 * The worker passes four u32s per fingerprint. Only this reactor links the
 * temporary in-memory reference table. Its values match the desktop packing. */
struct Olaf_Inspector_Record { uint32_t low, high, frame, id; };
/** @cond INTERNAL */
struct Olaf_DB { struct Olaf_Inspector_Record *records; size_t length; };
/** @endcond */
enum { REFERENCE_ID = 1 };

static uint64_t record_key(struct Olaf_Inspector_Record r) {
    return ((uint64_t)r.high << 32) | r.low;
}

static int by_frame(const void *left, const void *right) {
    const struct Olaf_Inspector_Record *l = left, *r = right;
    if (l->frame != r->frame) return l->frame < r->frame ? -1 : 1;
    return (l->id > r->id) - (l->id < r->id);
}

static int by_key(const void *left, const void *right) {
    uint64_t l = record_key(*(const struct Olaf_Inspector_Record *)left);
    uint64_t r = record_key(*(const struct Olaf_Inspector_Record *)right);
    return l == r ? by_frame(left,right) : l < r ? -1 : 1;
}

static size_t lower_bound(const Olaf_DB *db, uint64_t key, uint32_t frame) {
    size_t i = 0, end = db->length;
    while (i < end) {
        size_t mid = i+(end-i)/2;
        struct Olaf_Inspector_Record r = db->records[mid];
        uint64_t k = record_key(r);
        if (k < key || (k == key && r.frame < frame)) i = mid+1;
        else end = mid;
    }
    return i;
}

static uint64_t occurrence(uint32_t frame) {
    return ((uint64_t)frame << 32) | REFERENCE_ID;
}

size_t olaf_db_range(Olaf_DB *db, uint64_t lo, uint64_t hi, struct Olaf_DB_Hit *out, size_t cap) {
    size_t i = lower_bound(db,lo,0), n = 0;
    for (; i < db->length && record_key(db->records[i]) <= hi; ++i) {
        if (n == cap) return cap+1;
        out[n++] = (struct Olaf_DB_Hit){record_key(db->records[i]),occurrence(db->records[i].frame)};
    }
    return n;
}

size_t olaf_db_find(Olaf_DB *db, uint64_t lo, uint64_t hi, uint64_t *out, size_t cap) {
    size_t i = lower_bound(db,lo,0), n = 0;
    for (; i < db->length && n < cap && record_key(db->records[i]) <= hi; ++i)
        out[n++] = occurrence(db->records[i].frame);
    return n;
}

void olaf_db_find_meta_data(Olaf_DB *db, uint32_t *key, Olaf_Resource_Metadata *meta) {
    (void)db;
    (void)key;
    *meta = (Olaf_Resource_Metadata){0};
}

/** Best fixed-offset match of the classic FFT strategies. */
struct Olaf_Inspector_FFT_Result { int count; double offset, start, stop; int first_hop; };
static struct Olaf_Inspector_FFT_Result *classic_result;
static const Olaf_FP_Matcher *classic_matcher;

static void receive_classic(int count, float qs, float qe, const char *path, uint32_t id,
                            float rs, float re) {
    (void)path;
    (void)id;
    (void)re;
    if (classic_result && count > classic_result->count)
        *classic_result = (struct Olaf_Inspector_FFT_Result){count,rs-qs,qs,qe,classic_matcher->reported_first_hop};
}

static int match_classic(Olaf_Config *c, Olaf_DB *db, const struct Olaf_Inspector_Record *query, size_t n) {
    Olaf_FP_Matcher *matcher = olaf_fp_matcher_new(c,db,receive_classic);
    if (!matcher) return -1;
    for (size_t i = 0; i < n; ++i)
        olaf_fp_matcher_match_single_fingerprint(matcher,query[i].frame,record_key(query[i]));
    struct Olaf_Inspector_FFT_Result result = {0};
    classic_result = &result;
    classic_matcher = matcher;
    olaf_fp_matcher_print_results(matcher);
    classic_result = NULL;
    classic_matcher = NULL;
    olaf_fp_matcher_destroy(matcher);
    if (!result.count) return 0;
    olaf_inspect_result(result.offset,1,1,result.start,result.stop,(uint32_t)result.count,result.count,0);
    /* Recover only the votes in the winning four-hop window, with the
     * lookup and occurrence limit used by the classic matcher. */
    for (size_t i = 0; i < n; ++i) {
        uint64_t key = record_key(query[i]);
        uint64_t range = (uint64_t)olaf_fp_matcher_radius(c,key);
        size_t first = lower_bound(db,key-range,0);
        for (size_t j = first; j < db->length && j-first < c->maxDBCollisions; ++j) {
            struct Olaf_Inspector_Record r = db->records[j];
            if (record_key(r) > key+range) break;
            int64_t hop = (int64_t)query[i].frame-r.frame-result.first_hop;
            if (hop >= 0 && hop < 4)
                olaf_inspect_evidence(query[i].id,r.id);
        }
    }
    return 1;
}

/** A matched pair of query and reference fingerprint indices. */
struct Olaf_Inspector_Link { uint32_t query, reference; };
/** Best Gabor alignment with the fingerprint links that support it. */
struct Olaf_Inspector_Gabor_Result {
    Olaf_DB *db;
    struct Olaf_Alignment_Result fit;
    struct Olaf_Inspector_Link *links;
    size_t length, capacity;
};

static void remember_link(void *ctx, uint32_t query, uint64_t key, uint32_t frame) {
    struct Olaf_Inspector_Gabor_Result *result = ctx;
    size_t i = lower_bound(result->db,key,frame);
    if (i < result->db->length && result->length < result->capacity) {
        struct Olaf_Inspector_Record r = result->db->records[i];
        if (record_key(r) == key && r.frame == frame)
            result->links[result->length++] = (struct Olaf_Inspector_Link){query,r.id};
    }
}

static bool gabor_snapshot(Olaf_Alignment *alignment, struct Olaf_Inspector_Gabor_Result *best,
                           double step, uint32_t minimum, bool affine) {
    struct Olaf_Alignment_Result r;
    size_t n = olaf_alignment_results_timed(alignment,&r,1,step,minimum);
    if (n == SIZE_MAX) return false;
    if (!n || r.count < minimum || (affine && r.score < 0.05) ||
        r.score < best->fit.score || (r.score == best->fit.score && r.count <= best->fit.count))
        return true;
    if (best->capacity < r.count) {
        struct Olaf_Inspector_Link *links = realloc(best->links,r.count*sizeof(*links));
        if (!links) return false;
        best->links = links;
        best->capacity = r.count;
    }
    best->fit = r;
    best->length = 0;
    return olaf_alignment_evidence(alignment,&r,remember_link,best);
}

static int match_gabor(const Olaf_Config *c, int strategy, Olaf_DB *db,
                       struct Olaf_Inspector_Record *query, size_t n) {
    const bool affine = strategy == ROBUST;
    const double step = (double)c->audioStepSize/c->audioSampleRate;
    const uint32_t minimum = (uint32_t)c->minMatchCount;
    struct Olaf_Inspector_Gabor_Result best = {.db = db};
    Olaf_Alignment *alignment = olaf_alignment_new(db,geometry_for(strategy),bands_for(strategy),c->searchRange);
    int matched = -1;
    if (!alignment) return -1;
    if (affine && !olaf_alignment_set_lookup(alignment,OLAF_LOOKUP_ADAPTIVE)) goto done;
    qsort(query,n,sizeof(*query),by_frame);
    uint32_t window = GABOR_WINDOW;
    for (size_t i = 0; i < n; ++i) {
        struct Olaf_Inspector_Record q = query[i];
        if (q.frame >= window) {
            if (!gabor_snapshot(alignment,&best,step,minimum,affine)) goto done;
            window = (q.frame/(GABOR_WINDOW/2)+1)*(GABOR_WINDOW/2);
        }
        if (!olaf_alignment_add_traced(alignment,record_key(q),q.frame,q.id)) goto done;
    }
    if (!gabor_snapshot(alignment,&best,step,minimum,affine)) goto done;
    matched = best.fit.count != 0;
    if (matched) {
        struct Olaf_Alignment_Result r = best.fit;
        olaf_inspect_result(r.offset*step,r.time_factor,r.pitch_factor,
            r.query_start*step,r.query_stop*step,r.count,r.score,r.ambiguous);
        for (size_t i = 0; i < best.length; ++i)
            olaf_inspect_evidence(best.links[i].query,best.links[i].reference);
    }
done:
    olaf_alignment_destroy(alignment);
    free(best.links);
    return matched;
}

/** Match a reference and query. Arrays are writable until the call returns. */
EXPORT(olaf_inspect_match)
int olaf_inspect_match(int strategy, struct Olaf_Inspector_Record *reference, size_t nref,
                       struct Olaf_Inspector_Record *query, size_t nquery) {
    if ((unsigned)strategy > ROBUST || !reference || !query) return -1;
    if (!nref || !nquery) return 0;
    Olaf_Config *c = preset(strategy);
    if (!c) return -1;
    qsort(reference,nref,sizeof(*reference),by_key);
    size_t unique = 1;
    for (size_t i = 1; i < nref; ++i) {
        struct Olaf_Inspector_Record prev = reference[unique-1], next = reference[i];
        if (prev.frame != next.frame || record_key(prev) != record_key(next))
            reference[unique++] = next;
    }
    Olaf_DB db = {reference,unique};
    int result = strategy < GABOR_PAIR ? match_classic(c,&db,query,nquery)
        : match_gabor(c,strategy,&db,query,nquery);
    olaf_config_destroy(c);
    return result;
}

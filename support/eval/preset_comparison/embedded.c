// SPDX-License-Identifier: AGPL-3.0-or-later
// Host replay only. Substitute a freshly packed song for the firmware header.
#include "olaf_db_mem.c"
#include "olaf_features_storage.h"
#include "olaf_fp_matcher.h"
#include "olaf_window.h"
#include "pffft.h"
#include <math.h>
#include <time.h>

typedef struct {
    Olaf_Config config;
    Olaf_FP_Matcher *matcher;
    double first, offset, localized, serial;
    clock_t ticks;
} Trial;

// The callback API has no context argument. Run one capture per process.
static Trial trials[36], *active;
static int count;
static double now, expected;
static Olaf_Feature_Stream storage;
static uint64_t packed[200000];
static Olaf_DB db = {packed, 0};

static void report(int votes, float start, float stop, const char *path,
                   uint32_t id, float ref, float end) {
    (void)stop; (void)path; (void)id; (void)end;
    if (votes > 0 && !active->serial) active->serial = now;
    if (votes < 5) return; // LED threshold, even when serial reports four.
    double offset = (double)ref - start;
    if (!active->first) {
        active->first = now;
        active->offset = offset;
    }
    if (!active->localized && fabs(offset - expected) <= .064001)
        active->localized = now;
}

static int compare(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void consume(Olaf_Feature_Batch *batch, bool reference) {
    if (!batch->fingerprint_count) return;
    struct extracted_fingerprints view = olaf_features_view(batch);
    if (reference) {
        for (size_t j = 0; j < view.fingerprintIndex; j++) {
            struct fingerprint f = view.fingerprints[j];
            if (db.ref_fp_length >= sizeof(packed)/sizeof(*packed) ||
                !olaf_db_mem_try_pack(olaf_fp_extractor_hash(f), f.timeIndex1,
                                      &packed[db.ref_fp_length++])) abort();
        }
    } else {
        for (int j = 0; j < count; j++) {
            active = &trials[j];
            // Each matcher consumes and clears its own view.
            view = olaf_features_view(batch);
            clock_t start = clock();
            olaf_fp_matcher_match(active->matcher, &view);
            active->ticks += clock() - start;
        }
    }
}

static Olaf_Feature_Totals replay(Olaf_Config *c, float *pcm, int n, bool reference) {
    Olaf_Feature_Reader reader = {0};
    Olaf_Features *stream = olaf_features_init(&storage, c, &reader);
    PFFFT_Setup *fft = pffft_new_setup(1024, PFFFT_REAL);
    _Alignas(64) float in[1024], out[1024];
    const float *window = olaf_fft_window(1024);
    int hop = c->audioStepSize;
    if (!stream || !fft || c->audioBlockSize != 1024 || n < 2*hop) abort();
    // Desktop header generation primes one hop and flushes at EOF.
    // The microphone starts on the first hop and never receives EOF.
    for (int t = reference ? 2*hop : hop; reference || t <= n; t += hop) {
        for (int j = 0; j < 1024; j++) {
            int k = t - 1024 + j;
            in[j] = k >= 0 && k < n ? pcm[k]*window[j] : 0;
        }
        pffft_transform_ordered(fft, in, out, NULL, PFFFT_FORWARD);
        now = t/16000.;
        reader.frames = out;
        reader.count = 1;
        reader.closed = t > n;
        Olaf_Feature_Batch batch;
        Olaf_Status status;
        while ((status = olaf_features_next(stream, &batch)) == OLAF_READY)
            consume(&batch, reference);
        if (status == OLAF_ERROR) abort();
        if (reader.closed) break;
    }
    pffft_destroy_setup(fft);
    return *olaf_features_totals(stream);
}

int main(int argc, char **argv) {
    if (argc != 5) return 2;
    int nr = atoi(argv[1]), nq = atoi(argv[2]), sweep = atoi(argv[4]);
    expected = atof(argv[3]);
    if (nr <= 0 || nq <= 0) return 2;
    size_t size = (size_t)nr + nq;
    float *pcm = malloc(size*sizeof(float));
    if (!pcm || fread(pcm, sizeof(float), size, stdin) != size) return 2;
    Olaf_Config *c = olaf_config_esp_32();
    if (!c || c->numberOfEPsPerFP != 2) abort();
    const int profiles[][4] = {
        {c->audioStepSize,c->maxFrequencyBin,c->maxEventPointUsages,c->eventPointThreshold},
        {128,470,20,30}, {256,350,20,30}, {256,470,10,30}, {256,350,10,30},
        {256,470,20,15}, {256,350,20,15}
    };
    // Mode 2 keeps the matcher fixed and changes only the frame geometry.
    const int geometry[][4] = {
        {256,24,2,33}, {128,24,2,33}, {256,13,1,17}, {256,12,1,17}
    };
    const int runs = sweep == 2 ? 4 : sweep ? 7 : 1;
    for (int p = 0; p < runs; p++) {
        if (sweep == 2) {
            c->audioStepSize = geometry[p][0];
            c->filterSizeTime = geometry[p][1];
            c->halfFilterSizeTime = c->filterSizeTime / 2;
            c->minTimeDistance = geometry[p][2];
            c->maxTimeDistance = geometry[p][3];
        } else {
            c->audioStepSize = profiles[p][0];
            c->maxFrequencyBin = profiles[p][1];
            c->maxEventPointUsages = profiles[p][2];
            c->eventPointThreshold = profiles[p][3];
        }
        db.ref_fp_length = 0;
        Olaf_Feature_Totals ref = replay(c, pcm, nr, true);
        qsort(packed, db.ref_fp_length, sizeof(*packed), compare);
        count = 0;
        for (int min = 4; min <= 6; min++)
            for (int cap = 25; cap <= 100; cap *= 2)
                for (int radius = 2; radius <= 5; radius++) {
                    if ((sweep != 1 || p >= 3) && (min != c->minMatchCount ||
                        cap != c->maxDBCollisions || radius != c->searchRange)) continue;
                    Trial *t = &trials[count++];
                    *t = (Trial){.config = *c};
                    t->config.minMatchCount = min;
                    t->config.maxDBCollisions = cap;
                    t->config.searchRange = radius;
                    t->matcher = olaf_fp_matcher_new(&t->config, &db, report);
                    if (!t->matcher) abort();
                }
        clock_t start = clock();
        Olaf_Feature_Totals q = replay(c, pcm+nr, nq, false);
        clock_t extraction = clock() - start;
        for (int i = 0; i < count; i++) extraction -= trials[i].ticks;
        for (int i = 0; i < count; i++) {
            Trial *t = &trials[i];
            if (sweep == 2)
                printf("%d %d %d %zu ", (int)c->filterSizeTime, (int)c->minTimeDistance,
                       (int)c->maxTimeDistance, olaf_features_bytes(c));
            printf("%d %d %d %d %d %d %d %.6f %.7f %.6f %zu %zu %zu %zu %.7f %.7f %zu %.6f\n",
                (int)c->audioStepSize, (int)c->maxFrequencyBin, (int)c->maxEventPointUsages,
                (int)c->eventPointThreshold, (int)t->config.minMatchCount,
                (int)t->config.maxDBCollisions, (int)t->config.searchRange,
                t->first, t->offset, t->localized, db.ref_fp_length, q.fingerprints,
                ref.peak_overflows + q.peak_overflows, ref.fingerprint_overflows + q.fingerprint_overflows,
                extraction/(double)CLOCKS_PER_SEC, t->ticks/(double)CLOCKS_PER_SEC, sizeof(storage), t->serial);
            olaf_fp_matcher_destroy(t->matcher);
        }
    }
    olaf_config_destroy(c);
    free(pcm);
}

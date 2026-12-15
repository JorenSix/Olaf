// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include "olaf_features_storage.h"

static Olaf_Feature_Stream storage;
static float power[80][512];

static void finite_and_live(Olaf_Config c){
    // Two temporally separated peaks. Only the EOF combination sees them.
    c.minEventPointMagnitude = 1;
    power[12][20] = power[30][50] = 1;
    Olaf_Feature_Reader r = {.power = true};
    Olaf_Features *s = olaf_features_init(&storage, &c, &r);
    Olaf_Feature_Batch b;
    assert(s && olaf_features_next(s, &b) == OLAF_NEED_INPUT);
    r.closed = true;
    assert(olaf_features_next(s, &b) == OLAF_EOF);
    r = (Olaf_Feature_Reader){.power = true, .frames = power[0], .count = 23};
    olaf_features_reset(s, &r);
    assert(olaf_features_next(s, &b) == OLAF_NEED_INPUT);
    r.count = 1;
    assert(olaf_features_next(s, &b) == OLAF_READY);
    assert(b.peak_count == 1 && !b.fingerprint_count && b.peaks[0].timeIndex == 11);
    assert(b.peaks[0].frequencyBin == 20 && b.peaks[0].magnitude == 1);
    assert(olaf_features_next(s, &b) == OLAF_NEED_INPUT);
    r.failed = true;
    assert(olaf_features_next(s, &b) == OLAF_ERROR);
    r.failed = false;
    assert(olaf_features_next(s, &b) == OLAF_ERROR);

    for (int step = 1; step <= 80; ++step) {
        r = (Olaf_Feature_Reader){.power = true};
        olaf_features_reset(s, &r);
        int peaks = 0, batches = 0;
        Olaf_Status status;
        while ((status = olaf_features_next(s, &b)) != OLAF_EOF) {
            if (status == OLAF_NEED_INPUT) {
                int offset = (int)olaf_features_totals(s)->frames;
                r.frames = power[offset];
                r.count = step < 80 - offset ? step : 80 - offset;
                r.closed = offset + step >= 80;
                continue;
            }
            assert(status == OLAF_READY);
            if (b.peak_count) {
                assert(b.peak_count == 1 && !b.fingerprint_count);
                assert(b.peaks[0].timeIndex == (peaks ? 29 : 11));
                ++peaks;
            } else {
                assert(!r.count && r.closed && b.fingerprint_count == 1);
                const struct fingerprint *f = b.fingerprints;
                assert(f->timeIndex1 == 11 && f->timeIndex2 == 29 && f->timeIndex3 == 29);
                assert(f->frequencyBin1 == 20 && f->frequencyBin2 == 50 && f->frequencyBin3 == 50);
                ++batches;
            }
        }
        assert(peaks == 2 && batches == 1 && olaf_features_totals(s)->frames == 80);
        assert(olaf_features_next(s, &b) == OLAF_EOF && !b.fingerprint_count);
    }
    // Stop with unread data, reset to a short recording. No tail from either.
    r = (Olaf_Feature_Reader){.power = true, .frames = power[0], .count = 80, .closed = true};
    olaf_features_reset(s, &r);
    assert(olaf_features_next(s, &b) == OLAF_READY && r.count);
    r.count = 2;
    olaf_features_reset(s, &r);
    assert(olaf_features_next(s, &b) == OLAF_EOF && !olaf_features_totals(s)->peaks);
}

static void dense(Olaf_Config c){
    // Exactly 30 tied peaks must not trigger. Then overflow both buffers.
    memset(power, 0, sizeof(power));
    for (int i = 0; i < 30; ++i) power[12][20+i] = 2;
    for (int i = 0; i < 40; ++i) power[32][60+i] = 2;
    c.maxTimeDistance = 25;
    Olaf_Feature_Reader r = {.power = true, .frames = power[0], .count = 80, .closed = true};
    Olaf_Features *s = olaf_features_init(&storage, &c, &r);
    Olaf_Feature_Batch b;
    assert(olaf_features_next(s, &b) == OLAF_READY);
    assert(b.peak_count == 30 && !b.combination_count && !b.fingerprint_count);
    for (int i = 0; i < 30; ++i) assert(b.peaks[i].frequencyBin == 20+i);
    assert(olaf_features_next(s, &b) == OLAF_READY);
    assert(b.peak_count == 20 && b.combination_count == 50 && b.fingerprint_count == 30);
    assert(b.fingerprints[0].frequencyBin1 == 20 && b.fingerprints[0].frequencyBin2 == 60);
    assert(b.fingerprints[29].frequencyBin1 == 21 && b.fingerprints[29].frequencyBin2 == 69);
    assert(olaf_features_totals(s)->peak_overflows == 20);
    assert(olaf_features_totals(s)->fingerprint_overflows == 570);
}

// Distances apply to adjacent points. The last target is two complete
// distances from its anchor. An odd window has no display correction.
static void triplets(Olaf_Config c){
    memset(power, 0, sizeof(power));
    c.filterSizeTime = 3;
    c.halfFilterSizeTime = 1;
    c.numberOfEPsPerFP = 3;
    c.maxTimeDistance = 10;
    c.minEventPointMagnitude = 1;
    power[1][10] = power[11][50] = 1;
    power[6][200] = NAN;
    power[21][100] = 1;
    power[21][101] = 1;
    power[21][102] = 1;
    power[21][103] = 1;
    power[21][471] = INFINITY;
    for (int query = 0; query <= 1; ++query) {
        Olaf_Feature_Reader r = {.frames = power[0], .count = 23, .closed = true,
                                 .power = true, .query = query};
        Olaf_Features *s = olaf_features_init(&storage, &c, &r);
        Olaf_Feature_Batch b;
        assert(olaf_features_next(s, &b) == OLAF_READY && b.peak_count == 1);
        assert(b.peaks[0].timeIndex == 1 && b.peaks[0].frequencyBin == 10);
        assert(olaf_features_next(s, &b) == OLAF_READY && b.peak_count == 1);
        assert(b.peaks[0].timeIndex == 11 && b.peaks[0].frequencyBin == 50);
        assert(olaf_features_next(s, &b) == OLAF_READY && b.peak_count == 4);
        assert(olaf_features_next(s, &b) == OLAF_READY && !b.peak_count);
        assert(b.fingerprint_count == (query ? 4 : 2));
        for (size_t i = 0; i < b.fingerprint_count; ++i) {
            struct fingerprint f = b.fingerprints[i];
            assert(f.timeIndex1 == 1 && f.timeIndex2 == 11 && f.timeIndex3 == 21);
            assert(f.frequencyBin1 == 10 && f.frequencyBin2 == 50 && f.frequencyBin3 == 100+(int)i);
        }
        assert(olaf_features_next(s, &b) == OLAF_EOF);
    }
}

int main(void){
    Olaf_Config *c = olaf_config_esp_32();
    assert(c);
    // The following fixture uses two anchors 18 hops apart in a 24-row window.
    c->filterSizeTime = 24;
    c->halfFilterSizeTime = 12;
    c->maxTimeDistance = 33;
    finite_and_live(*c);
    dense(*c);
    triplets(*c);
    olaf_config_destroy(c);
}

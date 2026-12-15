// SPDX-License-Identifier: AGPL-3.0-or-later
// Drive the classic matcher with bounded synthetic ranges and no disk index.
#include "olaf_fp_matcher_internal.h"
#include <assert.h>

static const uint32_t recording = 0xff123456;
static int reported;
static size_t hits;
static uint32_t frame;

size_t olaf_db_find(Olaf_DB *db, uint64_t lo, uint64_t hi, uint64_t *out, size_t cap) {
    (void)db;
    (void)lo;
    (void)hi;
    assert(hits < cap);
    for (size_t i = 0; i < hits; ++i)
        out[i] = ((uint64_t)(frame + 80) << 32) | (recording + i);
    return hits;
}

void olaf_db_find_meta_data(Olaf_DB *db, uint32_t *id, Olaf_Resource_Meta_data *meta) {
    (void)db;
    assert(*id == recording);
    meta->path[0] = 0;
}

uint64_t olaf_fp_extractor_hash(struct fingerprint f) {
    (void)f;
    return 0;
}

static void result(int count, float a, float b, const char *path, uint32_t id, float c, float d) {
    (void)a; (void)b; (void)path; (void)c; (void)d;
    assert(id == (count ? recording : 0));
    reported = count;
}

static void probe(Olaf_FP_Matcher *m, uint32_t t, size_t n) {
    hits = n;
    frame = t;
    olaf_fp_matcher_match_single_fingerprint(m, t, 100);
}

static void expect(Olaf_FP_Matcher *m, int count) {
    reported = -1;
    olaf_fp_matcher_print_results(m);
    assert(reported == count);
}

int main(void) {
    Olaf_Config c = {.numberOfEPsPerFP = 3, .audioSampleRate = 16000,
        .audioStepSize = 128, .maxResults = 1, .maxDBCollisions = 2500, .minMatchCount = 4};
    uint64_t equal = (UINT64_C(32) << 28) | (UINT64_C(32) << 22) | 1024;
    assert(olaf_fp_matcher_radius(&c, equal) == 0);
    // Anchor bins 14–15, AB gap 28–31 and BC gap 24–27.
    uint64_t low = (UINT64_C(7) << 14) | (UINT64_C(7) << 22) | (UINT64_C(6) << 28);
    assert(olaf_fp_matcher_radius(&c, low) == 0);
    c.searchRange = 4;
    assert(olaf_fp_matcher_radius(&c, low) == 1);
    assert(olaf_fp_matcher_radius(&c, low + (1u << 28)) == 1);
    assert(olaf_fp_matcher_radius(&c, low + (1u << 14)) == 4);
    assert(olaf_fp_matcher_radius(&c, low + (1u << 22)) == 4);
    assert(olaf_fp_matcher_radius(&c, low + (2u << 28)) == 4);
    assert(olaf_fp_matcher_radius(&c, equal) == 2);
    assert(olaf_fp_matcher_radius(&c, equal ^ (UINT64_C(1) << 28)) == 4);
    Olaf_FP_Matcher *m = olaf_fp_matcher_new(&c, NULL, result);
    assert(m);
    probe(m, 1, 2499);
    assert(hash_table_num_entries(m->result_hash_table) == 0);
    probe(m, 1, 1025);
    assert(hash_table_num_entries(m->result_hash_table) == 0);
    probe(m, 2, 1024);
    assert(hash_table_num_entries(m->result_hash_table) == 1024);
    for (int i = 0; i < 3; ++i) probe(m, 2, 1);
    expect(m, 0);
    probe(m, 3, 1);
    expect(m, 0);
    probe(m, 4, 1025);
    assert(hash_table_num_entries(m->result_hash_table) == 1024);
    expect(m, 6);
    olaf_fp_matcher_destroy(m);

    c.minMatchCount = 2;
    m = olaf_fp_matcher_new(&c, NULL, result);
    probe(m, 1, 1);
    probe(m, 2, 1);
    expect(m, 2);
    olaf_fp_matcher_destroy(m);

    c.numberOfEPsPerFP = 2;
    c.minPairFrameRuns = 1;
    assert(olaf_fp_matcher_radius(&c, low) == 4);
    assert(olaf_fp_matcher_radius(&c, equal) == 4);
    m = olaf_fp_matcher_new(&c, NULL, result);
    probe(m, 1, 1025);
    probe(m, 1, 1);
    expect(m, 2);
    olaf_fp_matcher_destroy(m);
    // Five hits spanning over a second can come from only two anchors.
    c.minPairFrameRuns = 5;
    c.minMatchTimeDiff = 1;
    c.audioStepSize = 256;
    m = olaf_fp_matcher_new(&c, NULL, result);
    for (int i = 0; i < 4; ++i) probe(m, 1, 1);
    probe(m, 70, 1);
    expect(m, 0);
    probe(m, 71, 1);
    probe(m, 72, 1);
    expect(m, 0);
    probe(m, 73, 1);
    expect(m, 8);
    olaf_fp_matcher_destroy(m);
    return 0;
}

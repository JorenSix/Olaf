// SPDX-License-Identifier: AGPL-3.0-or-later
// Drive the classic matcher with bounded synthetic ranges and no disk index.
#include "olaf_fp_matcher_internal.h"
#include <assert.h>

static const uint32_t recording = 0xff123456;
static int reported, rows;
static float query_start, query_stop, reference_start;
static size_t hits;
static uint32_t frame;
static uint32_t gap = 80; // Reference minus query time.
static uint64_t lowest, highest;

size_t olaf_db_find(Olaf_DB *db, uint64_t lo, uint64_t hi, uint64_t *out, size_t cap) {
    (void)db;
    lowest = lo;
    highest = hi;
    assert(hits < cap);
    for (size_t i = 0; i < hits; ++i)
        out[i] = ((uint64_t)(frame + gap) << 32) | (recording + i);
    return hits;
}

void olaf_db_find_meta_data(Olaf_DB *db, uint32_t *id, Olaf_Resource_Metadata *meta) {
    (void)db;
    assert(*id == recording);
    meta->path[0] = 0;
}

uint64_t olaf_fp_extractor_hash(Olaf_Fingerprint f) {
    (void)f;
    return 0;
}

static void result(int count, float a, float b, const char *path, uint32_t id, float c, float d) {
    (void)path; (void)d;
    assert(id == (count ? recording : 0));
    if (!rows++) {
        reported = count;
        query_start = a;
        query_stop = b;
        reference_start = c;
    }
}

static void probe(Olaf_FP_Matcher *m, uint32_t t, size_t n) {
    hits = n;
    frame = t;
    olaf_fp_matcher_match_single_fingerprint(m, t, 100);
}

static void expect(Olaf_FP_Matcher *m, int count) {
    reported = -1;
    rows = 0;
    olaf_fp_matcher_print_results(m);
    assert(reported == count && rows == 1);
}

// Add one vote at each of n alternate query frames.
static void votes(Olaf_FP_Matcher *m, uint32_t start, int n, uint32_t offset) {
    gap = offset;
    for (int i = 0; i < n; ++i) probe(m, start + 2 * i, 1);
    gap = 80;
}

static Olaf_FP_Matcher *restart(Olaf_FP_Matcher *m, Olaf_Config *c) {
    olaf_fp_matcher_destroy(m);
    m = olaf_fp_matcher_new(c, NULL, result);
    assert(m);
    return m;
}

// Offsets -80 and -81 are adjacent hops in different four-hop cells.
static void split_alignments(void) {
    Olaf_Config c = {.numberOfEPsPerFP = 3, .audioSampleRate = 16000, .searchRange = 4,
        .audioStepSize = 128, .maxResults = 4, .maxDBCollisions = 2500, .minMatchCount = 6};
    Olaf_FP_Matcher *m = restart(NULL, &c);

    // Interleaved halves of one alignment. Report a single joined row.
    votes(m, 100, 8, 80);
    votes(m, 101, 7, 81);
    expect(m, 15);
    assert(query_start > .799f && query_start < .801f);
    assert(query_stop > .911f && query_stop < .921f);
    assert(reference_start > 1.439f && reference_start < 1.441f);

    // Weak halves never combine into a new match, whatever their total.
    m = restart(m, &c);
    votes(m, 100, 5, 80);
    votes(m, 101, 5, 81);
    expect(m, 0);
    // One additional vote lets the first cell pass and use its neighbor.
    votes(m, 110, 1, 80);
    expect(m, 11);

    // Five hops apart exceeds the tolerance of a single cell.
    m = restart(m, &c);
    votes(m, 100, 6, 77);
    votes(m, 101, 4, 82);
    expect(m, 6);
    // Adjacent cells only join within one four-hop window.
    m = restart(m, &c);
    votes(m, 100, 6, 78);
    votes(m, 101, 5, 82);
    expect(m, 6);

    // The same offset more than a second later is another passage.
    m = restart(m, &c);
    votes(m, 100, 6, 80);
    votes(m, 400, 4, 81);
    expect(m, 6);

    // The offset at the start of the passage is reported for drifting tempo.
    m = restart(m, &c);
    votes(m, 100, 6, 81);
    votes(m, 114, 9, 80);
    expect(m, 15);
    assert(reference_start - query_start > .647f && reference_start - query_start < .649f);

    // Votes from two anchors do not supply three runs of coverage.
    m = restart(m, &c);
    for (int i = 0; i < 6; ++i) votes(m, 100, 1, 80);
    for (int i = 0; i < 6; ++i) votes(m, 102, 1, 81);
    expect(m, 0);

    // Joining cannot supply a minimum duration that neither half reaches.
    c.minMatchTimeDiff = .15f;
    m = restart(m, &c);
    votes(m, 100, 8, 80);
    votes(m, 114, 7, 81);
    rows = 0;
    olaf_fp_matcher_print_results(m);
    assert(rows == 0);
    c.minMatchTimeDiff = 0;
    expect(m, 15);

    // Expired halves do not contribute during a live query.
    c.keepMatchesFor = 1;
    m = restart(m, &c);
    votes(m, 100, 6, 80);
    votes(m, 101, 4, 81);
    expect(m, 10);
    Olaf_Fingerprint late = {.timeIndex1 = 1000, .timeIndex3 = 1010};
    Olaf_Fingerprints batch = {&late, 1};
    hits = 0;
    olaf_fp_matcher_match(m, &batch);
    expect(m, 0);
    c.keepMatchesFor = 0;

    // Pairs keep separate cells.
    c.numberOfEPsPerFP = 2;
    c.minPairFrameRuns = 1;
    m = restart(m, &c);
    votes(m, 100, 6, 80);
    votes(m, 101, 5, 81);
    expect(m, 6);
    olaf_fp_matcher_destroy(m);
}

// Away from the ends of the six-bit duration field, the lookup only spans
// duration. Anchor frequency, both gaps and the direction flags must agree.
static void frequency_agreement(void) {
    Olaf_Config c = {.numberOfEPsPerFP = 3, .audioSampleRate = 16000, .searchRange = 4,
        .audioStepSize = 128, .maxResults = 1, .maxDBCollisions = 2500, .minMatchCount = 6};
    Olaf_FP_Matcher *m = restart(NULL, &c);
    hits = 0;
    for (uint64_t span = 4; span < 60; ++span) {
        uint64_t key = (UINT64_C(9) << 28) | (UINT64_C(12) << 22) | (UINT64_C(40) << 14) | span;
        olaf_fp_matcher_match_single_fingerprint(m, 1, key);
        assert(lowest >> 6 == key >> 6 && highest >> 6 == key >> 6);
        assert(highest - lowest <= 8);
    }
    olaf_fp_matcher_destroy(m);
}

int main(void) {
    split_alignments();
    frequency_agreement();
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

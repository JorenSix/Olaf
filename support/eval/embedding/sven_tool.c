// SPDX-License-Identifier: AGPL-3.0-or-later
// Drive the Sven C code from Python with prepared vectors on standard input.
// sven_tool store FOLDER CENTERS: per track three uint32 (id, count, cells known), then
//   count * 128 floats and, when known, count uint16 cells. Prints a time per step.
// sven_tool query FOLDER CENTERS: per query two uint32 (pitches, steps), then the floats.
//   Prints the milliseconds and up to 25 matches per query on one line.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "olaf_sven_search.h"

enum { LONGEST = 100000 };
static int8_t centers[OLAF_SVEN_CELLS * OLAF_SVEN_DIMENSIONS];
static Olaf_Sven_Search search;
static Olaf_Sven_Code codes[LONGEST];
static uint16_t cells[LONGEST];
static float vectors[OLAF_SVEN_MAX_PITCHES * OLAF_SVEN_MAX_STEPS][OLAF_SVEN_DIMENSIONS];

static uint32_t steps;

static void prepared(void *ctx, int pitch, int step, float *vector) {
    (void)ctx;
    memcpy(vector, vectors[pitch * steps + step], sizeof(vectors[0]));
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void need(bool ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "%s failed\n", what);
    exit(1);
}

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    FILE *f = fopen(argv[3], "rb");
    need(f && fread(centers, sizeof(centers), 1, f) == 1, "reading centers");
    fclose(f);
    olaf_sven_search_init(&search, centers);
    const bool query = !strcmp(argv[1], "query");
    static Olaf_Sven_Index index;
    need(olaf_sven_index_open(&index, argv[2], query) && olaf_sven_index_profile(&index, "eval"), "open");
    uint32_t head[3];
    double assign = 0, store = 0;
    while (!query && fread(head, sizeof(head), 1, stdin) == 1) {
        need(head[1] <= LONGEST, "track length");
        double t = now();
        for (uint32_t i = 0; i < head[1]; ++i) {
            need(fread(vectors[0], sizeof(vectors[0]), 1, stdin) == 1, "vector");
            olaf_sven_code_pack(vectors[0], &codes[i]);
            if (!head[2]) cells[i] = olaf_sven_search_cell(&search, vectors[0]);
        }
        need(!head[2] || fread(cells, sizeof(*cells), head[1], stdin) == head[1], "cells");
        assign += now() - t;
        t = now();
        const Olaf_Resource_Metadata metadata = {head[1] / 2.0f, 0, ""};
        need(olaf_sven_index_store(&index, head[0], &metadata, codes, cells, head[1]), "store");
        store += now() - t;
    }
    while (query && fread(head, 2 * sizeof(*head), 1, stdin) == 1) {
        const size_t n = (size_t)head[0] * head[1];
        need(n <= OLAF_SVEN_MAX_PITCHES * OLAF_SVEN_MAX_STEPS && fread(vectors, sizeof(*vectors), n, stdin) == n, "query");
        double t = now();
        steps = head[1];
        size_t count = olaf_sven_search_run(&search, &index, prepared, NULL, (int)head[0], (int)head[1]);
        const Olaf_Sven_Match *m = search.matches;
        if (count > 25) count = 25;
        printf("%.2f", (now() - t) * 1000);
        for (size_t i = 0; i < count; ++i)
            printf(" %u,%.5f,%.5f,%.4f,%.2f,%d", m[i].audio_id, m[i].similarity, m[i].score, m[i].offset, m[i].time_factor, m[i].pitch);
        printf("\n");
        fflush(stdout); // The caller waits for answers while sending queries.
        need(count || !olaf_sven_index_error(&index), "search");
    }
    const double t = now();
    const size_t size = olaf_sven_index_size(&index);
    need(olaf_sven_index_close(&index), "close");
    if (!query) printf("%zu recordings, packing %.1f s, storing %.1f s, commit %.1f s\n", size, assign, store, now() - t);
    return 0;
}

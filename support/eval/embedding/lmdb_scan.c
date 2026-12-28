// SPDX-License-Identifier: AGPL-3.0-or-later
// Compare one LMDB record per track with a flat file of the same 32-byte codes.
// Usage: lmdb_scan DIR TRACKS THREADS. Codes are random, so only speed and size count.
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "lmdb.h"

enum { CODES = 479, BYTES = 32, QUERIES = 19, BLOB = CODES * BYTES };
#define CHECK(x) do { int rc_ = (x); if (rc_) { fprintf(stderr, "%s: %s\n", #x, mdb_strerror(rc_)); exit(1); } } while (0)

static uint64_t query[QUERIES][4];
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static uint64_t rng(uint64_t *s) { *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17; return *s; }
static void fill(uint64_t *blob, uint32_t id) { uint64_t s = 0x9e3779b97f4a7c15ull * (id + 1); for (int i = 0; i < BLOB / 8; i++) blob[i] = rng(&s); }

struct Job { MDB_env *env; MDB_dbi dbi; const char *flat; uint32_t from, to; unsigned best[QUERIES]; };

static void scan(const char *blob, unsigned *best) {
    for (int c = 0; c < CODES; c++) {
        uint64_t v[4];
        memcpy(v, blob + c * BYTES, BYTES);
        for (int q = 0; q < QUERIES; q++) {
            unsigned d = 0;
            for (int k = 0; k < 4; k++) d += __builtin_popcountll(v[k] ^ query[q][k]);
            if (d < best[q]) best[q] = d;
        }
    }
}

static void *work(void *arg) {
    struct Job *j = arg;
    for (int q = 0; q < QUERIES; q++) j->best[q] = 999;
    if (j->flat) {
        for (uint32_t t = j->from; t < j->to; t++) scan(j->flat + (size_t)t * BLOB, j->best);
        return NULL;
    }
    MDB_txn *txn; MDB_cursor *cur; MDB_val k = {4, &j->from}, v;
    CHECK(mdb_txn_begin(j->env, NULL, MDB_RDONLY, &txn));
    CHECK(mdb_cursor_open(txn, j->dbi, &cur));
    int rc = mdb_cursor_get(cur, &k, &v, MDB_SET_RANGE);
    for (; !rc && *(uint32_t *)k.mv_data < j->to; rc = mdb_cursor_get(cur, &k, &v, MDB_NEXT)) scan(v.mv_data, j->best);
    mdb_cursor_close(cur); mdb_txn_abort(txn);
    return NULL;
}

static void run(const char *name, struct Job base, uint32_t tracks, int threads) {
    pthread_t id[64]; struct Job job[64]; double best = 1e9; unsigned sum = 0;
    for (int rep = 0; rep < 3; rep++) {
        double t = now();
        for (int i = 0; i < threads; i++) {
            job[i] = base; job[i].from = (uint64_t)tracks * i / threads; job[i].to = (uint64_t)tracks * (i + 1) / threads;
            pthread_create(&id[i], NULL, work, &job[i]);
        }
        for (int i = 0; i < threads; i++) pthread_join(id[i], NULL);
        t = now() - t; if (t < best) best = t;
    }
    for (int q = 0; q < QUERIES; q++) { unsigned m = 999; for (int i = 0; i < threads; i++) if (job[i].best[q] < m) m = job[i].best[q]; sum += m; }
    printf("%s scan, %2d threads: %.3f s (checksum %u)\n", name, threads, best, sum);
}

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    uint32_t tracks = strtoul(argv[2], NULL, 10); int threads = atoi(argv[3]);
    char path[1024]; static uint64_t blob[BLOB / 8]; struct stat st;
    uint64_t s = 42; for (int q = 0; q < QUERIES; q++) for (int k = 0; k < 4; k++) query[q][k] = rng(&s);
    MDB_env *env; MDB_txn *txn; MDB_dbi dbi; MDB_val k, v = {BLOB, blob};
    CHECK(mdb_env_create(&env)); CHECK(mdb_env_set_mapsize(env, (size_t)16 << 30));
    CHECK(mdb_env_open(env, argv[1], 0, 0644));
    uint32_t id = 0; double t = now(), part = 0;
    CHECK(mdb_txn_begin(env, NULL, 0, &txn)); CHECK(mdb_dbi_open(txn, NULL, MDB_INTEGERKEY, &dbi)); CHECK(mdb_txn_commit(txn));
    for (; id < 200; id++) { // One durable commit per track, the worst case for indexing.
        fill(blob, id); k = (MDB_val){4, &id};
        CHECK(mdb_txn_begin(env, NULL, 0, &txn)); CHECK(mdb_put(txn, dbi, &k, &v, MDB_APPEND)); CHECK(mdb_txn_commit(txn));
    }
    part = now() - t; printf("LMDB write, one commit per track: %.0f tracks/s\n", 200 / part);
    t = now();
    while (id < tracks) {
        CHECK(mdb_txn_begin(env, NULL, 0, &txn));
        for (int i = 0; i < 256 && id < tracks; i++, id++) { fill(blob, id); k = (MDB_val){4, &id}; CHECK(mdb_put(txn, dbi, &k, &v, MDB_APPEND)); }
        CHECK(mdb_txn_commit(txn));
    }
    printf("LMDB write, 256 tracks per commit: %.0f tracks/s\n", (tracks - 200) / (now() - t));
    snprintf(path, sizeof path, "%s/data.mdb", argv[1]); stat(path, &st); printf("LMDB size: %.3f GB\n", st.st_size / 1e9);
    snprintf(path, sizeof path, "%s/flat.bin", argv[1]); int fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
    for (id = 0; id < tracks; id++) { fill(blob, id); if (write(fd, blob, BLOB) != BLOB) return 1; }
    fstat(fd, &st); printf("Flat size: %.3f GB\n", st.st_size / 1e9);
    const char *flat = mmap(NULL, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    if (flat == MAP_FAILED) return 1;
    struct Job a = {.env = env, .dbi = dbi}, b = {.flat = flat};
    run("LMDB", a, tracks, threads); run("Flat", b, tracks, threads);
    CHECK(mdb_txn_begin(env, NULL, MDB_RDONLY, &txn)); t = now(); unsigned acc = 0;
    for (int i = 0; i < 10000; i++) { id = rng(&s) % tracks; k = (MDB_val){4, &id}; CHECK(mdb_get(txn, dbi, &k, &v)); acc += *(unsigned char *)v.mv_data; }
    printf("LMDB fetch of 100 random tracks: %.3f ms (%u)\n", (now() - t) * 10, acc);
    mdb_txn_abort(txn); mdb_env_close(env); return 0;
}

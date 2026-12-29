// SPDX-License-Identifier: AGPL-3.0-or-later
// Supply a model file and an empty temporary directory. Link with all Sven files, pffft,
// mdb and midl. Stores synthetic music and finds excerpts of it.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "olaf_sven.h"
#include "pffft.h"

enum { RATE = OLAF_SVEN_SAMPLE_RATE, RECORDINGS = 4, SECONDS = 30, SAMPLES = SECONDS * RATE };

static _Alignas(16) unsigned char model_data[1 << 24];
static float music[RECORDINGS + 1][SAMPLES];
static float query[SAMPLES];
static Olaf_Sven sven;
static Olaf_Sven_Recording recording, again;
static Olaf_Sven_Index sven_index;

static uint32_t state;

static float uniform(void) {
    state = state * 1664525u + 1013904223u;
    return (state >> 8) / 16777216.0f;
}

/* Random notes with overtones and a decay, from a scale over four octaves. */
static void compose(float *out, uint32_t seed) {
    state = seed * 7919u + 1;
    memset(out, 0, SAMPLES * sizeof(float));
    for (int note = 0; note < SECONDS * 7; ++note) {
        const int start = (int)(uniform() * SAMPLES);
        const double pitch = 130 * pow(2, (int)(uniform() * 48) / 12.0);
        const float decay = 2 + 8 * uniform(), volume = 0.05f + 0.1f * uniform();
        for (int i = 0; i < RATE && start + i < SAMPLES; ++i) {
            const double t = (double)i / RATE;
            for (int k = 1; k <= 4; ++k)
                if (pitch * k < 3900) out[start + i] += (float)(volume / k * exp(-decay * t) * sin(6.283185307 * pitch * k * t));
        }
    }
}

struct Source {
    const float *samples;
    size_t left;
    int most;   /* Largest number of samples to return at once. */
    int broken; /* Fail instead of ending. */
};

static int read_source(void *context, float *samples, int count) {
    struct Source *s = context;
    if (!s->left) return s->broken ? -1 : 0;
    if (count > s->most) count = s->most;
    if ((size_t)count > s->left) count = (int)s->left;
    memcpy(samples, s->samples, (size_t)count * sizeof(float));
    s->samples += count;
    s->left -= (size_t)count;
    return count;
}

static bool extract(const float *samples, size_t count, int most, int broken, Olaf_Sven_Recording *out) {
    struct Source source = {samples, count, most, broken};
    olaf_sven_open(&sven, read_source, &source);
    return olaf_sven_extract(&sven, out);
}

/* Best match for all parts of a query together. */
static Olaf_Sven_Match find(const float *samples, size_t count, int *parts) {
    struct Source source = {samples, count, 1 << 20, 0};
    Olaf_Sven_Match best = {0};
    float start = 0, stop = 0;
    olaf_sven_open(&sven, read_source, &source);
    *parts = 0;
    for (;;) {
        const size_t found = olaf_sven_match(&sven, &sven_index, &start, &stop);
        if (stop == start) return best;
        assert(!olaf_sven_index_error(&sven_index));
        for (size_t i = 0; i < found; ++i) {
            const Olaf_Sven_Match *m = &sven.search.matches[i];
            assert(isfinite(m->score) && isfinite(m->offset) && m->time_factor > 0.8f && m->time_factor < 1.2f);
            assert(m->pitch >= 0 && m->pitch < OLAF_SVEN_PITCHES);
        }
        if (found && (!*parts || sven.search.matches[0].score > best.score)) best = sven.search.matches[0];
        ++*parts;
    }
}

int main(int argc, char **argv) {
    assert(argc == 3);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    const size_t size = fread(model_data, 1, sizeof(model_data), f);
    fclose(f);
    Olaf_Sven_Model model;
    assert(!olaf_sven_model_init(&model, model_data, size - 1));
    assert(olaf_sven_model_init(&model, model_data, size));
    PFFFT_Setup *fft = pffft_new_setup(OLAF_SVEN_BLOCK_SIZE, PFFFT_REAL);
    // Results may not depend on what was in memory before.
    memset(&sven, 0xff, sizeof(sven));
    olaf_sven_init(&sven, &model, fft);

    // The way audio arrives does not matter. Broken and empty streams give nothing.
    for (int i = 0; i <= RECORDINGS; ++i) compose(music[i], (uint32_t)i);
    assert(extract(music[0], SAMPLES, 1 << 20, 0, &recording) && extract(music[0], SAMPLES, 77, 0, &again));
    assert(recording.count == 2 * SECONDS - 2 && recording.duration == SECONDS && recording.count == again.count);
    assert(!memcmp(recording.codes, again.codes, recording.count * sizeof(recording.codes[0])));
    assert(!memcmp(recording.cells, again.cells, recording.count * sizeof(recording.cells[0])));
    assert(!extract(music[0], SAMPLES, 1000, 1, &again) && !extract(music[0], 0, 1000, 0, &again));
    assert(extract(music[0], RATE / 2, 1000, 0, &again) && again.count == 1);
    assert(again.duration == 0.5f && sven.sample_count == RATE / 2);

    // Explicit silence must produce the same code, but only real samples count towards duration.
    const size_t shortest = (OLAF_SVEN_FRAMES - 1) * OLAF_SVEN_STEP_SIZE + OLAF_SVEN_BLOCK_SIZE;
    memcpy(query, music[0], RATE / 2 * sizeof(float));
    memset(query + RATE / 2, 0, (shortest - RATE / 2) * sizeof(float));
    assert(extract(query, shortest, 77, 0, &recording) && recording.count == 1);
    assert(recording.duration == (float)shortest / RATE && sven.sample_count == shortest);
    assert(!memcmp(recording.codes, again.codes, sizeof(recording.codes[0])) && recording.cells[0] == again.cells[0]);

    assert(olaf_sven_index_open(&sven_index, argv[2], false));
    for (int i = 0; i < RECORDINGS; ++i) {
        Olaf_Resource_Metadata metadata = {SECONDS, 0, "music"};
        assert(extract(music[i], SAMPLES, 4096, 0, &recording));
        assert(olaf_sven_index_store(&sven_index, (uint32_t)i + 1, &metadata, recording.codes, recording.cells, recording.count));
    }
    assert(olaf_sven_index_close(&sven_index) && olaf_sven_index_open(&sven_index, argv[2], true));

    float lowest = 9, worst = 0;
    int parts;
    for (int i = 0; i < RECORDINGS; ++i) {
        // Five seconds that start between two codes, with some noise.
        const float start = 10.3f + 3.1f * i;
        for (int n = 0; n < 5 * RATE; ++n) query[n] = music[i][(int)(start * RATE) + n] + 0.02f * (uniform() - 0.5f);
        const Olaf_Sven_Match match = find(query, 5 * RATE, &parts);
        assert(parts == 1 && match.audio_id == (uint32_t)i + 1 && match.pitch == OLAF_SVEN_SHIFTS);
        // The speed of such a short query is a rough estimate, the position is not.
        assert(fabsf(match.time_factor - 1) < 0.07f && olaf_sven_pitch_factor(&match) == 1);
        if (fabsf(match.offset - start) > worst) worst = fabsf(match.offset - start);
        if (match.score < lowest) lowest = match.score;
    }
    assert(worst < 0.1f);

    // Played 6% faster, which also raises the pitch by two bands.
    for (int n = 0; n < 10 * RATE; ++n) {
        const double at = 12.0 * RATE + n * 1.0595;
        const int i = (int)at;
        query[n] = (float)(music[2][i] + (at - i) * (music[2][i + 1] - music[2][i]));
    }
    Olaf_Sven_Match match = find(query, 10 * RATE, &parts);
    assert(match.audio_id == 3 && fabsf(match.time_factor - 1.0595f) < 0.02f);
    assert(fabsf(olaf_sven_pitch_factor(&match) - 1.0595f) < 0.01f && fabsf(match.offset - 12) < 0.15f);

    // A long query is searched in parts of 20 seconds.
    match = find(music[3], SAMPLES, &parts);
    assert(parts == 2 && match.audio_id == 4);

    match = find(music[RECORDINGS], 10 * RATE, &parts);
    assert(match.score < lowest);
    memset(query, 0, sizeof(query));
    assert(find(query, 5 * RATE, &parts).score < lowest);
    assert(olaf_sven_index_close(&sven_index));

    // Move the last recording to the end of an 18-hour track without synthesizing hours of audio.
    const uint32_t first = OLAF_SVEN_MAX_CODES - recording.count;
    memset(&again, 0, sizeof(again));
    memcpy(again.codes + first, recording.codes, recording.count * sizeof(recording.codes[0]));
    memcpy(again.cells + first, recording.cells, recording.count * sizeof(recording.cells[0]));
    Olaf_Resource_Metadata metadata = {first / 2.0f + SECONDS, 0, "long"};
    assert(olaf_sven_index_open(&sven_index, argv[2], false));
    assert(olaf_sven_index_store(&sven_index, RECORDINGS, &metadata, again.codes, again.cells, OLAF_SVEN_MAX_CODES));
    assert(olaf_sven_index_close(&sven_index) && olaf_sven_index_open(&sven_index, argv[2], true));
    const Olaf_Sven_Match late = find(music[RECORDINGS - 1] + 10 * RATE, 5 * RATE, &parts);
    assert(late.audio_id == RECORDINGS && fabsf(late.offset - (first / 2.0f + 10)) < 0.1f);
    assert(olaf_sven_index_close(&sven_index));
    pffft_destroy_setup(fft);
    printf("olaf_sven: lowest right score %.2f, unknown music %.2f, positions within %.0f ms\n", lowest, match.score, worst * 1000);
    return 0;
}

// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_sven_search.c
 *
 * @brief Looks up single Sven codes, votes on candidates and aligns the best ones.
 */

#include "olaf_sven_search.h"
#include <math.h>
#include <string.h>

enum {
    MARGIN = 3, /* Half seconds to search on both sides of a voted offset. */
    SPEEDS = 13, /* Playback speeds from 0.94 to 1.06. */
    PERIOD = 2 * OLAF_SVEN_STRIDE, /* Query steps per second. */
    /* Codes that a query of the largest size can cover, with margins. */
    WINDOW = (OLAF_SVEN_STEPS * 107 / 100) / OLAF_SVEN_STRIDE + 2 * MARGIN + 3,
    RIVALS = 20 /* Other recordings that set the level of unrelated audio. */
};

void olaf_sven_search_init(Olaf_Sven_Search *search, const int8_t *centers) {
    search->centers = centers;
}

void olaf_sven_search_set(Olaf_Sven_Search *search, int pitch, int step, const float *vector) {
    olaf_sven_query_init(&search->queries[pitch][step], vector);
}

uint16_t olaf_sven_search_cell(Olaf_Sven_Search *search, const float *vector) {
    Olaf_Sven_Query query;
    olaf_sven_query_init(&query, vector);
    olaf_sven_center_sums(&query, search->centers, OLAF_SVEN_CENTERS, search->sums);
    uint32_t best = 0;
    for (uint32_t i = 1; i < OLAF_SVEN_CENTERS; ++i)
        if (search->sums[i] > search->sums[best]) best = i;
    return (uint16_t)best;
}

/* Move the item at the top down until no child ranks lower. */
static void sink(Olaf_Sven_Ranked *heap, size_t count, Olaf_Sven_Ranked item) {
    size_t at = 0;
    for (size_t child = 1; child < count; child = 2 * at + 1) {
        if (child + 1 < count && heap[child + 1].rank < heap[child].rank) ++child;
        if (heap[child].rank >= item.rank) break;
        heap[at] = heap[child];
        at = child;
    }
    heap[at] = item;
}

/* Keep the best items seen so far, with the worst of them on top. */
static void keep(Olaf_Sven_Ranked *heap, size_t *count, size_t capacity, int32_t rank, uint32_t item) {
    if (*count == capacity) {
        if (rank > heap[0].rank) sink(heap, capacity, (Olaf_Sven_Ranked){rank, item});
        return;
    }
    size_t at = (*count)++;
    for (; at && heap[(at - 1) / 2].rank > rank; at = (at - 1) / 2) heap[at] = heap[(at - 1) / 2];
    heap[at] = (Olaf_Sven_Ranked){rank, item};
}

static bool compare_entries(void *ctx, const Olaf_Sven_Entry *entries, size_t count) {
    Olaf_Sven_Search *s = ctx;
    while (count) {
        const size_t part = count < OLAF_SVEN_CENTERS ? count : OLAF_SVEN_CENTERS;
        olaf_sven_sketch_sums(s->query, entries->sign, sizeof(*entries), part, s->sums);
        for (size_t i = 0; i < part; ++i)
            if (s->entry_count < OLAF_SVEN_NEIGHBORS || s->sums[i] > s->entries[0].rank)
                keep(s->entries, &s->entry_count, OLAF_SVEN_NEIGHBORS, s->sums[i],
                     olaf_sven_entry_number(&entries[i]));
        entries += part;
        count -= part;
    }
    return true;
}

static void vote(Olaf_Sven_Search *s, uint32_t first, int second, int pitch, float score) {
    uint32_t slot = (first * 2654435761u) ^ ((uint32_t)second * 40503u) ^ ((uint32_t)pitch << 13);
    slot ^= slot >> 15;
    for (int tries = 0; tries < 64; ++tries, ++slot) {
        Olaf_Sven_Vote *v = &s->votes[slot & (OLAF_SVEN_VOTES - 1)];
        if (!v->pitch) *v = (Olaf_Sven_Vote){first, (int16_t)second, (int16_t)(pitch + 1), 0};
        if (v->first == first && v->second == second && v->pitch == pitch + 1) {
            v->score += score;
            return;
        }
    }
}

/* Look up one query code and let its closest entries vote. */
static bool look_up(Olaf_Sven_Search *s, Olaf_Sven_Index *index, int pitch, int step) {
    s->query = &s->queries[pitch][step];
    olaf_sven_center_sums(s->query, s->centers, OLAF_SVEN_CENTERS, s->sums);
    s->cell_count = s->entry_count = 0;
    for (uint32_t i = 0; i < OLAF_SVEN_CENTERS; ++i)
        if (s->cell_count < OLAF_SVEN_PROBES || s->sums[i] > s->cells[0].rank)
            keep(s->cells, &s->cell_count, OLAF_SVEN_PROBES, s->sums[i], i);
    for (size_t i = 0; i < s->cell_count; ++i)
        if (!olaf_sven_index_cell(index, (uint16_t)s->cells[i].item, compare_entries, s)) return false;

    const float scale = olaf_sven_sketch_scale(s->query);
    for (size_t i = 0; i < s->entry_count; ++i) {
        Olaf_Sven_Track track;
        if (!olaf_sven_index_track(index, s->entries[i].item, &track)) return false;
        // Offset of the recording in half seconds. Two overlapping cells absorb drift.
        const int half = (int)(s->entries[i].item - track.first) - step / OLAF_SVEN_STRIDE;
        const float score = scale * s->entries[i].rank;
        const int second = (half + 2 * OLAF_SVEN_STEPS) / 2 - OLAF_SVEN_STEPS;
        const int next = (half + 1 + 2 * OLAF_SVEN_STEPS) / 2 - OLAF_SVEN_STEPS;
        if (score <= 0 || next > INT16_MAX) continue;
        vote(s, track.first, second, pitch, score);
        vote(s, track.first, next, pitch, score);
    }
    return true;
}

/* Keep the best vote of every recording, for the best recordings. */
static void shorten(Olaf_Sven_Search *s) {
    s->candidates = 0;
    for (size_t i = 0; i < OLAF_SVEN_VOTES; ++i) {
        const Olaf_Sven_Vote v = s->votes[i];
        size_t at = s->candidates;
        if (!v.pitch || (at == OLAF_SVEN_SHORTLIST && v.score <= s->shortlist[at - 1].score)) continue;
        for (size_t j = 0; j < s->candidates; ++j)
            if (s->shortlist[j].first == v.first) at = j;
        if (at < s->candidates && s->shortlist[at].score >= v.score) continue;
        if (at == s->candidates && at < OLAF_SVEN_SHORTLIST) ++s->candidates;
        if (at == OLAF_SVEN_SHORTLIST) --at;
        for (; at && s->shortlist[at - 1].score < v.score; --at) s->shortlist[at] = s->shortlist[at - 1];
        s->shortlist[at] = v;
    }
}

/* Slide one pitch variant of the query around a voted offset. */
static void align(const Olaf_Sven_Query *query, int steps, int pitch, int second,
                  const Olaf_Sven_Track *track, Olaf_Sven_Match *best) {
    float similarity[WINDOW][OLAF_SVEN_STEPS];
    const int start = 2 * second - MARGIN; // First code in the window, may be negative.
    const float span = (float)(steps - 1) / PERIOD;
    const int width = (int)(span * 1.06f * 2) + 2 * MARGIN + 2;
    for (int c = 0; c < width; ++c) {
        const int64_t code = (int64_t)start + c;
        // Only steps near the diagonal can meet this code at any speed or offset.
        const int from = (int)((c - 2 * MARGIN - 1) * OLAF_SVEN_STRIDE / 1.06f) - 2;
        const int to = (int)((c + 1) * OLAF_SVEN_STRIDE / 0.94f) + 2;
        for (int s = from < 0 ? 0 : from; s < steps && s <= to; ++s)
            similarity[c][s] = code < 0 || code >= track->count ? 0 :
                olaf_sven_similarity(&query[s], &track->codes[code]);
    }
    for (int speed = 0; speed < SPEEDS; ++speed) {
        const float ratio = 0.94f + 0.01f * speed;
        for (int phase = 0; phase < OLAF_SVEN_STRIDE; ++phase) {
            // The first covered code lies this many seconds after the start of the query.
            const float lead = (float)phase / PERIOD;
            const int count = (int)((span * ratio - lead) * 2 + 1e-4f) + 1;
            if (span * ratio < lead) continue;
            int meet[WINDOW];
            for (int k = 0; k < count; ++k) {
                const int step = (int)lrintf((lead + 0.5f * k) / ratio * PERIOD);
                meet[k] = step < steps ? step : steps - 1;
            }
            for (int shift = 0; shift <= 2 * MARGIN; ++shift) {
                float total = 0;
                for (int k = 0; k < count; ++k) total += similarity[shift + k][meet[k]];
                if (total / count > best->similarity) {
                    best->similarity = total / count;
                    best->offset = 0.5f * (start + shift) - lead;
                    best->time_factor = ratio;
                    best->pitch = pitch;
                }
            }
        }
    }
}

size_t olaf_sven_search_run(Olaf_Sven_Search *s, Olaf_Sven_Index *index, int pitches, int steps,
                            Olaf_Sven_Match *matches, size_t capacity) {
    if (pitches < 1 || pitches > OLAF_SVEN_PITCHES || steps < 1 || steps > OLAF_SVEN_STEPS) return 0;
    memset(s->votes, 0, sizeof(s->votes));
    for (int pitch = 0; pitch < pitches; ++pitch)
        for (int step = 0; step < steps; step += OLAF_SVEN_STRIDE)
            if (!look_up(s, index, pitch, step)) return 0;
    shorten(s);

    size_t found = 0;
    for (size_t i = 0; i < s->candidates; ++i) {
        const Olaf_Sven_Vote *v = &s->shortlist[i];
        Olaf_Sven_Track track;
        if (!olaf_sven_index_track(index, v->first, &track)) return 0;
        Olaf_Sven_Match match = {track.id, -1, 0, 0, 1, 0};
        // The neighboring pitch variants may fit slightly better than the voted one.
        for (int pitch = v->pitch - 2; pitch <= v->pitch; ++pitch)
            if (pitch >= 0 && pitch < pitches)
                align(s->queries[pitch], steps, pitch, v->second, &track, &match);
        size_t at = found++;
        for (; at && s->matches[at - 1].similarity < match.similarity; --at) s->matches[at] = s->matches[at - 1];
        s->matches[at] = match;
    }
    float level = 0;
    const size_t rivals = found > RIVALS ? RIVALS : found ? found - 1 : 0;
    for (size_t i = 1; i <= rivals; ++i) level += s->matches[i].similarity / rivals;
    const float length = sqrtf(1 + (float)(steps - 1) / PERIOD);
    for (size_t i = 0; i < found && i < capacity; ++i) {
        matches[i] = s->matches[i];
        matches[i].score = (matches[i].similarity - level) * length;
    }
    return found < capacity ? found : capacity;
}

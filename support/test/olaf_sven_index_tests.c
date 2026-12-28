// SPDX-License-Identifier: AGPL-3.0-or-later
// Supply an empty temporary directory. Link with olaf_sven_index, mdb and midl.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "olaf_sven_index.h"

enum { LONGEST = 3000, CELLS = 7 };

static Olaf_Sven_Code codes[LONGEST];
static uint16_t cells[LONGEST];

/* Every recording gets its own repeatable codes and cells. */
static void fill(uint32_t id, uint32_t count) {
    uint32_t state = id * 2654435761u + 1;
    uint8_t *bytes = (uint8_t *)codes;
    for (size_t i = 0; i < count * sizeof(*codes); ++i) {
        state = state * 1664525u + 1013904223u;
        bytes[i] = (uint8_t)(state >> 24);
    }
    for (uint32_t i = 0; i < count; ++i) cells[i] = (uint16_t)(65535 - (id + i * i) % CELLS);
}

struct Seen {
    Olaf_Sven_Index *index;
    size_t entries, pages;
    uint16_t cell;
};

static bool visit(void *ctx, const Olaf_Sven_Entry *entries, size_t count) {
    struct Seen *seen = ctx;
    Olaf_Sven_Track track;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t at = olaf_sven_entry_position(&entries[i]);
        assert(olaf_sven_index_find_track(seen->index, olaf_sven_entry_track(&entries[i]) + at, &track));
        assert(track.first == olaf_sven_entry_track(&entries[i]) && at < track.count);
        assert(!memcmp(entries[i].sketch, track.codes[at].sign, sizeof(entries[i].sketch)));
        assert((track.cells[2*at] | track.cells[2*at + 1] << 8) == seen->cell);
    }
    seen->entries += count;
    ++seen->pages;
    return true;
}

/* Recordings are visited in the order of their identifiers. */
static bool list(void *ctx, uint32_t id, const Olaf_Resource_Metadata *metadata) {
    uint32_t *last = ctx;
    assert(id > *last && metadata->fingerprints > 0);
    *last = id;
    return true;
}

static bool stop(void *ctx, const Olaf_Sven_Entry *entries, size_t count) {
    (void)entries;
    (void)count;
    ++*(int *)ctx;
    return false;
}

/* All codes must be listed once under the right cell. */
static struct Seen scan(Olaf_Sven_Index *index) {
    struct Seen seen = {index, 0, 0, 0};
    for (int i = 0; i < CELLS; ++i) {
        seen.cell = (uint16_t)(65535 - i);
        assert(olaf_sven_index_visit_cell(index, seen.cell, visit, &seen));
    }
    return seen;
}

static void expect(Olaf_Sven_Index *index, uint32_t id, uint32_t first, uint32_t count) {
    Olaf_Resource_Metadata metadata;
    Olaf_Sven_Track track;
    char path[32];
    snprintf(path, sizeof(path), "music/%u.flac", (unsigned)id);
    fill(id, count);
    assert(olaf_sven_index_find_meta_data(index, id, &metadata));
    assert(!strcmp(metadata.path, path) && metadata.duration == count / 2.0f);
    assert(metadata.fingerprints == (long)count);
    assert(olaf_sven_index_find_track(index, first + count - 1, &track));
    assert(track.audio_id == id && track.first == first && track.count == count);
    assert(!memcmp(track.codes, codes, count * sizeof(*codes)));
}

static bool store(Olaf_Sven_Index *index, uint32_t id, uint32_t count) {
    Olaf_Resource_Metadata metadata = {count / 2.0f, 0, ""};
    snprintf(metadata.path, sizeof(metadata.path), "music/%u.flac", (unsigned)id);
    fill(id, count);
    return olaf_sven_index_store(index, id, &metadata, codes, cells, count);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    static Olaf_Sven_Index index;
    Olaf_Resource_Metadata metadata;
    Olaf_Sven_Track track;
    assert(sizeof(Olaf_Sven_Entry) == 24);

    // Reading must not create an index.
    assert(!olaf_sven_index_open(&index, argv[1], true) && olaf_sven_index_error(&index));
    assert(!olaf_sven_index_close(&index));

    assert(olaf_sven_index_open(&index, argv[1], false));
    assert(!olaf_sven_index_find_track(&index, 0, &track) && !olaf_sven_index_delete(&index, 1));
    assert(olaf_sven_index_profile(&index, "sven.1") && olaf_sven_index_size(&index) == 0);
    assert(store(&index, 7, 479) && store(&index, 4000000000u, 1) && store(&index, 3, LONGEST));
    assert(!store(&index, 9, 0));
    assert(scan(&index).entries == 479 + 1 + LONGEST);
    assert(olaf_sven_index_close(&index));

    assert(olaf_sven_index_open(&index, argv[1], true));
    assert(olaf_sven_index_profile(&index, "sven.1") && !olaf_sven_index_profile(&index, "sven.2"));
    assert(olaf_sven_index_size(&index) == 3);
    expect(&index, 7, 0, 479);
    expect(&index, 4000000000u, 479, 1);
    expect(&index, 3, 480, LONGEST);
    assert(!olaf_sven_index_find_track(&index, 480 + LONGEST, &track));
    assert(!olaf_sven_index_find_meta_data(&index, 8, &metadata));
    const struct Seen seen = scan(&index);
    assert(seen.entries == 480 + LONGEST && seen.pages > CELLS);
    assert(olaf_sven_index_visit_cell(&index, 12, visit, NULL)); // An empty cell is no error.
    uint32_t last = 0;
    assert(olaf_sven_index_visit_meta_data(&index, list, &last) && last == 4000000000u);
    int calls = 0;
    assert(!olaf_sven_index_visit_cell(&index, 65535, stop, &calls) && calls == 1);
    assert(!olaf_sven_index_error(&index));

    // A second reader on the same folder, also after it closes again.
    static Olaf_Sven_Index other;
    assert(olaf_sven_index_share(&other, &index));
    assert(olaf_sven_index_size(&other) == 3 && scan(&other).entries == 480 + LONGEST);
    assert(olaf_sven_index_close(&other) && scan(&index).entries == 480 + LONGEST);

    assert(!store(&index, 5, 10) && olaf_sven_index_error(&index));
    assert(!olaf_sven_index_close(&index));

    // Replace the first recording and delete the last. Their entries must disappear.
    assert(olaf_sven_index_open(&index, argv[1], false));
    assert(store(&index, 7, 20) && olaf_sven_index_delete(&index, 3) && !olaf_sven_index_delete(&index, 3));
    assert(olaf_sven_index_size(&index) == 2 && scan(&index).entries == 21);
    assert(!olaf_sven_index_find_track(&index, 5, &track)); // The gap left by the old version.
    expect(&index, 7, 480 + LONGEST, 20);
    assert(olaf_sven_index_close(&index));

    assert(olaf_sven_index_open(&index, argv[1], true));
    assert(olaf_sven_index_size(&index) == 2 && scan(&index).entries == 21);
    assert(olaf_sven_index_close(&index));
    printf("olaf_sven_index: store, find, replace, delete and scan agree\n");
    return 0;
}

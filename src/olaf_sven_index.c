// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_sven_index.c
 *
 * @brief Stores Sven codes in LMDB, by recording and by cell.
 */

#include "olaf_sven_index.h"
#include <string.h>
#include "lmdb.h"

/* A track record holds a header, the codes and two bytes per code for its cell. LMDB
 * aligns values to two bytes only, so headers are copied instead of cast. */
struct Olaf_Sven_Track_Header {
    uint32_t id, count;
};

/* Followed by the path, without a terminating zero. */
struct Olaf_Sven_Recording_Header {
    uint32_t first;
    float duration;
};

enum { CODE_STRIDE = sizeof(Olaf_Sven_Code) + 2 };

/* Keep the first real error. An absent key is a normal answer. */
static bool check(Olaf_Sven_Index *index, int status) {
    if (status && status != MDB_NOTFOUND && !index->status) index->status = status;
    return status == MDB_SUCCESS;
}

static bool writable(Olaf_Sven_Index *index) {
    if (index->readonly) check(index, MDB_BAD_TXN);
    return !index->status;
}

static MDB_val value(const void *data, size_t size) {
    return (MDB_val){size, (void *)data};
}

bool olaf_sven_index_open(Olaf_Sven_Index *index, const char *folder, bool readonly) {
    memset(index, 0, sizeof(*index));
    index->readonly = readonly;
    const unsigned int create = readonly ? 0 : MDB_CREATE;
    return check(index, mdb_env_create(&index->env)) &&
           check(index, mdb_env_set_mapsize(index->env, (size_t)1 << 40)) &&
           check(index, mdb_env_set_maxdbs(index->env, 4)) &&
           check(index, mdb_env_open(index->env, folder, readonly ? MDB_RDONLY : 0, 0664)) &&
           check(index, mdb_txn_begin(index->env, NULL, readonly ? MDB_RDONLY : 0, &index->txn)) &&
           check(index, mdb_dbi_open(index->txn, "sven_tracks", MDB_INTEGERKEY | create, &index->tracks)) &&
           check(index, mdb_dbi_open(index->txn, "sven_cells",
                                     MDB_INTEGERKEY | MDB_DUPSORT | MDB_DUPFIXED | create, &index->cells)) &&
           check(index, mdb_dbi_open(index->txn, "sven_recordings", MDB_INTEGERKEY | create, &index->recordings)) &&
           check(index, mdb_dbi_open(index->txn, "sven_profile", create, &index->profiles)) &&
           check(index, mdb_cursor_open(index->txn, index->cells, &index->cursor));
}

bool olaf_sven_index_close(Olaf_Sven_Index *index) {
    if (index->cursor) mdb_cursor_close(index->cursor);
    if (index->txn && !index->readonly && !index->status) check(index, mdb_txn_commit(index->txn));
    else if (index->txn) mdb_txn_abort(index->txn);
    if (index->env) mdb_env_close(index->env);
    index->cursor = NULL;
    index->txn = NULL;
    index->env = NULL;
    return !index->status;
}

const char *olaf_sven_index_error(const Olaf_Sven_Index *index) {
    return index->status ? mdb_strerror(index->status) : NULL;
}

size_t olaf_sven_index_size(Olaf_Sven_Index *index) {
    MDB_stat stat = {0};
    return check(index, mdb_stat(index->txn, index->recordings, &stat)) ? stat.ms_entries : 0;
}

bool olaf_sven_index_profile(Olaf_Sven_Index *index, const char *profile) {
    MDB_val key = value("codes", 5), data;
    if (check(index, mdb_get(index->txn, index->profiles, &key, &data)))
        return data.mv_size == strlen(profile) && !memcmp(data.mv_data, profile, data.mv_size);
    if (index->readonly || index->status || olaf_sven_index_size(index)) return false;
    data = value(profile, strlen(profile));
    return check(index, mdb_put(index->txn, index->profiles, &key, &data, 0));
}

/* Read a track record that starts exactly at the given code number. */
static bool read_track(uint32_t first, const MDB_val *data, Olaf_Sven_Track *track) {
    struct Olaf_Sven_Track_Header header;
    if (data->mv_size < sizeof(header)) return false;
    memcpy(&header, data->mv_data, sizeof(header));
    if (data->mv_size != sizeof(header) + (size_t)header.count * CODE_STRIDE) return false;
    track->id = header.id;
    track->first = first;
    track->count = header.count;
    track->codes = (const Olaf_Sven_Code *)((const uint8_t *)data->mv_data + sizeof(header));
    track->cells = (const uint8_t *)(track->codes + header.count);
    return true;
}

/* Find the last track that starts at or before a code number. */
static bool track_before(Olaf_Sven_Index *index, uint32_t number, Olaf_Sven_Track *track) {
    MDB_cursor *cursor;
    if (!check(index, mdb_cursor_open(index->txn, index->tracks, &cursor))) return false;
    uint32_t first = number;
    MDB_val key = value(&first, sizeof(first)), data;
    int status = mdb_cursor_get(cursor, &key, &data, MDB_SET_RANGE);
    if (!status) memcpy(&first, key.mv_data, sizeof(first));
    if (status == MDB_NOTFOUND) status = mdb_cursor_get(cursor, &key, &data, MDB_LAST);
    else if (!status && first > number) status = mdb_cursor_get(cursor, &key, &data, MDB_PREV);
    bool found = check(index, status);
    if (found) {
        memcpy(&first, key.mv_data, sizeof(first));
        found = read_track(first, &data, track) || check(index, MDB_CORRUPTED);
    }
    mdb_cursor_close(cursor);
    return found;
}

bool olaf_sven_index_track(Olaf_Sven_Index *index, uint32_t number, Olaf_Sven_Track *track) {
    return track_before(index, number, track) && number - track->first < track->count;
}

bool olaf_sven_index_find(Olaf_Sven_Index *index, uint32_t id, Olaf_Resource_Metadata *metadata) {
    struct Olaf_Sven_Recording_Header header;
    Olaf_Sven_Track track;
    MDB_val key = value(&id, sizeof(id)), data;
    if (!check(index, mdb_get(index->txn, index->recordings, &key, &data))) return false;
    if (data.mv_size < sizeof(header)) return check(index, MDB_CORRUPTED);
    memcpy(&header, data.mv_data, sizeof(header));
    if (!olaf_sven_index_track(index, header.first, &track)) return check(index, MDB_CORRUPTED);
    size_t length = data.mv_size - sizeof(header);
    if (length >= sizeof(metadata->path)) length = sizeof(metadata->path) - 1;
    memcpy(metadata->path, (const char *)data.mv_data + sizeof(header), length);
    metadata->path[length] = 0;
    metadata->duration = header.duration;
    metadata->fingerprints = (long)track.count;
    return true;
}

static Olaf_Sven_Entry entry_of(uint32_t number, const Olaf_Sven_Code *code) {
    Olaf_Sven_Entry entry = {
        {(uint8_t)(number >> 24), (uint8_t)(number >> 16), (uint8_t)(number >> 8), (uint8_t)number}, {0}};
    memcpy(entry.sign, code->sign, sizeof(entry.sign));
    return entry;
}

bool olaf_sven_index_delete(Olaf_Sven_Index *index, uint32_t id) {
    MDB_val key = value(&id, sizeof(id)), data;
    uint32_t first;
    Olaf_Sven_Track track;
    if (!writable(index) || !check(index, mdb_get(index->txn, index->recordings, &key, &data))) return false;
    memcpy(&first, data.mv_data, sizeof(first));
    // Only the table of cells changes in this loop, so read the track again each time.
    for (uint32_t i = 0, count = 1; i < count; ++i) {
        if (!olaf_sven_index_track(index, first, &track)) return check(index, MDB_CORRUPTED);
        count = track.count;
        const uint32_t cell = track.cells[2*i] | (uint32_t)track.cells[2*i + 1] << 8;
        const Olaf_Sven_Entry entry = entry_of(first + i, &track.codes[i]);
        MDB_val name = value(&cell, sizeof(cell)), item = value(&entry, sizeof(entry));
        if (!check(index, mdb_del(index->txn, index->cells, &name, &item)))
            return check(index, MDB_CORRUPTED);
    }
    MDB_val start = value(&first, sizeof(first));
    return check(index, mdb_del(index->txn, index->tracks, &start, NULL)) &&
           check(index, mdb_del(index->txn, index->recordings, &key, NULL));
}

bool olaf_sven_index_store(Olaf_Sven_Index *index, uint32_t id, const char *path, float duration,
                           const Olaf_Sven_Code *codes, const uint16_t *cells, uint32_t count) {
    const size_t length = strlen(path);
    if (!writable(index) || !count || length >= sizeof(((Olaf_Resource_Metadata *)0)->path)) return false;
    olaf_sven_index_delete(index, id);

    Olaf_Sven_Track last = {0};
    struct Olaf_Sven_Recording_Header recording = {0, duration};
    if (track_before(index, UINT32_MAX, &last)) recording.first = last.first + last.count;
    if (index->status || count > UINT32_MAX - recording.first) return false;

    // Reserve space in the index and write the record in place.
    const struct Olaf_Sven_Track_Header track = {id, count};
    MDB_val key = value(&recording.first, sizeof(recording.first));
    MDB_val data = value(NULL, sizeof(track) + (size_t)count * CODE_STRIDE);
    if (!check(index, mdb_put(index->txn, index->tracks, &key, &data, MDB_RESERVE | MDB_APPEND))) return false;
    uint8_t *out = data.mv_data;
    memcpy(out, &track, sizeof(track));
    memcpy(out + sizeof(track), codes, count * sizeof(*codes));
    out += sizeof(track) + count * sizeof(*codes);
    for (uint32_t i = 0; i < count; ++i) {
        out[2*i] = (uint8_t)cells[i];
        out[2*i + 1] = (uint8_t)(cells[i] >> 8);
    }

    key = value(&id, sizeof(id));
    data = value(NULL, sizeof(recording) + length);
    if (!check(index, mdb_put(index->txn, index->recordings, &key, &data, MDB_RESERVE))) return false;
    memcpy(data.mv_data, &recording, sizeof(recording));
    memcpy((char *)data.mv_data + sizeof(recording), path, length);

    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t cell = cells[i];
        const Olaf_Sven_Entry entry = entry_of(recording.first + i, &codes[i]);
        key = value(&cell, sizeof(cell));
        data = value(&entry, sizeof(entry));
        if (!check(index, mdb_put(index->txn, index->cells, &key, &data, 0))) return false;
    }
    return true;
}

bool olaf_sven_index_cell(Olaf_Sven_Index *index, uint16_t cell, Olaf_Sven_Entries visit, void *ctx) {
    const uint32_t number = cell;
    MDB_val key = value(&number, sizeof(number)), data;
    if (!check(index, mdb_cursor_get(index->cursor, &key, &data, MDB_SET))) return !index->status;
    // LMDB returns up to a page of entries at a time.
    int status = mdb_cursor_get(index->cursor, &key, &data, MDB_GET_MULTIPLE);
    while (!status) {
        if (!visit(ctx, data.mv_data, data.mv_size / sizeof(Olaf_Sven_Entry))) return false;
        status = mdb_cursor_get(index->cursor, &key, &data, MDB_NEXT_MULTIPLE);
    }
    check(index, status);
    return !index->status;
}

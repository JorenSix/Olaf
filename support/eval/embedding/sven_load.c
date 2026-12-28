// SPDX-License-Identifier: AGPL-3.0-or-later
// sven_load FOLDER MODEL: add recordings with packed codes from encode.py to an index that
// the olaf program can use. Reads per recording four uint32 (identifier, codes, length of
// the path, duration in milliseconds), the path, the codes and two bytes per cell.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "olaf_sven.h"

static Olaf_Sven_Code codes[OLAF_SVEN_MAX_CODES];
static uint16_t cells[OLAF_SVEN_MAX_CODES];
static Olaf_Sven_Index sven_index;

static void need(bool ok, const char *what) {
    if (ok) return;
    const char *error = olaf_sven_index_error(&sven_index);
    fprintf(stderr, "%s failed: %s\n", what, error ? error : "input");
    exit(1);
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    char header[OLAF_SVEN_MODEL_MAGIC_SIZE + OLAF_SVEN_MODEL_DIGEST_SIZE + 1] = {0};
    FILE *f = fopen(argv[2], "rb");
    need(f && fread(header, sizeof(header) - 1, 1, f) == 1, "reading the model");
    fclose(f);
    need(olaf_sven_index_open(&sven_index, argv[1], false), "opening");
    need(olaf_sven_index_profile(&sven_index, header + OLAF_SVEN_MODEL_MAGIC_SIZE), "comparing models");
    uint32_t head[4];
    size_t total = 0; // Everything goes in one transaction, more of them leave free pages behind.
    while (fread(head, sizeof(head), 1, stdin) == 1) {
        Olaf_Resource_Metadata metadata = {head[3] / 1000.0f, 0, ""};
        need(head[1] <= OLAF_SVEN_MAX_CODES && head[2] < sizeof(metadata.path), "header");
        need(!head[2] || fread(metadata.path, head[2], 1, stdin) == 1, "path");
        need(fread(codes, sizeof(codes[0]), head[1], stdin) == head[1], "codes");
        need(fread(cells, sizeof(cells[0]), head[1], stdin) == head[1], "cells");
        need(olaf_sven_index_store(&sven_index, head[0], &metadata, codes, cells, head[1]), "storing");
        if (++total % 20000 == 0) printf("%zu recordings\n", total), fflush(stdout);
    }
    printf("%zu recordings in the index\n", olaf_sven_index_size(&sven_index));
    need(olaf_sven_index_close(&sven_index), "closing");
    return 0;
}

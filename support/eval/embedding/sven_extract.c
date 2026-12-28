// SPDX-License-Identifier: AGPL-3.0-or-later
// sven_extract MODEL < 8 kHz mono float samples > packed codes, then two bytes per cell.
// Compares the whole C path from audio to codes with sven_net.py and encode.py.
#include <stdio.h>
#include <stdlib.h>
#include "olaf_sven.h"
#include "pffft.h"

static _Alignas(16) unsigned char data[1 << 24];
static Olaf_Sven sven;
static Olaf_Sven_Recording recording;

static int read_stdin(void *context, float *samples, int count) {
    (void)context;
    return (int)fread(samples, sizeof(float), (size_t)count, stdin);
}

int main(int argc, char **argv) {
    FILE *f = argc == 2 ? fopen(argv[1], "rb") : NULL;
    if (!f) return 2;
    const size_t size = fread(data, 1, sizeof(data), f);
    fclose(f);
    Olaf_Sven_Model model;
    if (!olaf_sven_model_init(&model, data, size)) return 3;
    PFFFT_Setup *fft = pffft_new_setup(OLAF_SVEN_BLOCK_SIZE, PFFFT_REAL);
    olaf_sven_init(&sven, &model, fft);
    olaf_sven_open(&sven, read_stdin, NULL);
    if (!olaf_sven_extract(&sven, &recording)) return 1;
    fwrite(recording.codes, sizeof(recording.codes[0]), recording.count, stdout);
    fwrite(recording.cells, sizeof(recording.cells[0]), recording.count, stdout);
    pffft_destroy_setup(fft);
    return 0;
}

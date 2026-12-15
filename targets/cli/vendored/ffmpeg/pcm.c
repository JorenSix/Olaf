// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include "../../audio/decoder.h"

int main(int argc, char **argv) {
    float samples[4096];
    for (int i = 1; i < argc; ++i) {
        Decoder *in = audio_open(argv[i], NULL, 0, 16000, 0);
        if (!in) return 1;
        int n;
        while ((n = audio_read(in, samples, 4096)) > 0)
            if (fwrite(samples, sizeof(float), n, stdout) != n) return 1;
        audio_destroy(in); if (n < 0) return 1;
    }
    return fflush(stdout) != 0;
}

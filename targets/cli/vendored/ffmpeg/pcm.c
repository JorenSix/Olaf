// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
FILE *olaf_decode_open(const char *, int);

int main(int argc, char **argv) {
    float samples[4096];
    for (int i = 1; i < argc; ++i) {
        FILE *in = olaf_decode_open(argv[i], 16000);
        if (!in) return 1;
        size_t n;
        while ((n = fread(samples, sizeof(float), 4096, in)))
            if (fwrite(samples, sizeof(float), n, stdout) != n) return 1;
        if (ferror(in) || fclose(in)) return 1;
    }
    return fflush(stdout) != 0;
}

/** Independent overlap screening for the evaluation corpus. No Olaf code or index. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { N = 1024, BANDS = 24, HISTORY = 24 };
static double cosine[N], sine[N], window[N];

/** Calculate log band energies from one 64 ms block of mono 16 kHz PCM. */
static void spectrum(const unsigned char *pcm, double *bands) {
    double real[N], imag[N] = {0};
    for (unsigned i = 0, j = 0; i < N; i++) {
        int sample = pcm[2*i] + 256*pcm[2*i+1];
        real[j] = window[i] * (sample >= 32768 ? sample - 65536 : sample);
        unsigned bit = N/2;
        while (bit && (j & bit)) { j ^= bit; bit >>= 1; }
        j ^= bit;
    }
    for (int step = 1; step < N; step *= 2) {
        for (int start = 0; start < N; start += 2*step) {
            for (int k = 0; k < step; k++) {
                int i = start+k, j = i+step, t = k*(N/(2*step));
                double r = real[j]*cosine[t] + imag[j]*sine[t];
                double s = imag[j]*cosine[t] - real[j]*sine[t];
                real[j] = real[i]-r; imag[j] = imag[i]-s;
                real[i] += r; imag[i] += s;
            }
        }
    }
    const int edges[BANDS+1] = {
        6,9,12,15,19,23,28,34,41,49,58,68,80,94,110,128,148,
        170,194,221,251,284,320,360,404
    };
    for (int b = 0; b < BANDS; b++) {
        double power = 0;
        for (int i = edges[b]; i < edges[b+1]; i++)
            power += real[i]*real[i] + imag[i]*imag[i];
        bands[b] = log(1 + power);
    }
}

/** Emit one 24-bit sign sketch every 32 ms. Removing the mean change
 * reduces the influence of a common rise or fall in recording level. */
int main(void) {
    for (int i = 0; i < N; i++) {
        cosine[i] = cos(2 * acos(-1.) * i/N);
        sine[i] = sin(2 * acos(-1.) * i/N);
        window[i] = 0.5 - 0.5*cosine[i];
    }
    unsigned char pcm[N*2];
    double frames[HISTORY][BANDS] = {{0}};
    if (fread(pcm, 1, N, stdin) != N) return ferror(stdin);
    for (unsigned f = 0; fread(pcm+N, 1, N, stdin) == N; f++) {
        spectrum(pcm, frames[f % HISTORY]);
        memmove(pcm, pcm+N, N);
        if (f+1 < HISTORY) continue;
        double delta[BANDS] = {0}, mean = 0;
        for (int b = 0; b < BANDS; b++) {
            for (int j = 0; j < HISTORY/2; j++) {
                double weight = 1 + (j < 6 ? j : 11-j);
                delta[b] += weight * (frames[(f-j)%HISTORY][b]
                                     - frames[(f-j-HISTORY/2)%HISTORY][b]);
            }
            mean += delta[b]/BANDS;
        }
        uint32_t key = 0;
        for (int b = 0; b < BANDS; b++)
            if (delta[b] > mean) key |= 1U << b;
        unsigned char bytes[4] = {key & 255, (key>>8) & 255, key>>16, 0};
        if (fwrite(bytes, 1, 4, stdout) != 4) return 1;
    }
    return ferror(stdin) || fflush(stdout);
}

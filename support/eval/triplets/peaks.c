// SPDX-License-Identifier: AGPL-3.0-or-later
// Emit the production combiner's input windows with sub-bin offsets.
// Input is mono 16 kHz float32 PCM, output is native scratch data.
#include "olaf_features_storage.h"
#include "olaf_spectral_frontend.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
  Olaf_Config *c = olaf_config_default();
  Olaf_Spectral_Config settings = {.sample_rate = 16000, .hop = 128};
  Olaf_Spectral_Frontend *s = olaf_spectral_frontend_new(&settings);
  Olaf_Feature_Reader reader = {.power = true};
  if (!c || !s || c->filterSizeTime != 24 || c->maxEventPoints != 60)
    return 1;
  void *mem = malloc(olaf_features_bytes(c));
  Olaf_Features *stream =
      olaf_features_bind(mem, olaf_features_bytes(c), c, &reader);
  if (!stream)
    return 1;
  float history[24][512], samples[1024], offsets[60];
  int frame = 0, retained = 0;
  for (;;) {
    size_t n = fread(samples, sizeof(float), 1024, stdin);
    int end = n < 1024;
    if (ferror(stdin) || !olaf_spectral_frontend_feed(s, samples, n) ||
        (end && !olaf_spectral_frontend_flush(s)))
      return 1;
    Olaf_Spectral_Frame f;
    for (;;) {
      int ready = olaf_spectral_frontend_next(s, &f);
      if (!ready && !end)
        break;
      if (ready)
        memcpy(history[frame % 24], f.power, sizeof(history[0]));
      struct extracted_event_points *p = &stream->ep.eventPoints;
      if (ready)
        olaf_ep_extractor_extract_power(&stream->ep, f.power, frame);
      for (int i = retained; i < p->eventPointIndex; i++) {
        int k = p->eventPoints[i].frequencyBin;
        float *v = history[(frame + 13) % 24] +
                   k; // physical center is one hop after timestamp
        float a = logf(v[-1]), b = logf(v[0]), d = logf(v[1]);
        float x = (a - d) / (2 * (a - 2 * b + d));
        offsets[i] =
            isfinite(x) && a - 2 * b + d < 0 ? fminf(.5f, fmaxf(-.5f, x)) : 0;
      }
      retained = p->eventPointIndex;
      if (retained && (!ready || retained > c->eventPointThreshold)) {
        fwrite(&frame, 4, 1, stdout);
        fwrite(&retained, 4, 1, stdout);
        for (int i = 0; i < retained; i++) {
          struct eventpoint *e = p->eventPoints + i;
          fwrite(&e->timeIndex, 4, 1, stdout);
          fwrite(&e->frequencyBin, 4, 1, stdout);
          fwrite(&e->magnitude, 4, 1, stdout);
          fwrite(offsets + i, 4, 1, stdout);
        }
        int cutoff =
            p->eventPoints[retained - 1].timeIndex - c->maxTimeDistance;
        int j = 0;
        for (int i = 0; i < retained; i++)
          if (p->eventPoints[i].timeIndex > cutoff) {
            p->eventPoints[j] = p->eventPoints[i];
            offsets[j++] = offsets[i];
          }
        retained = p->eventPointIndex = j;
      }
      if (!ready)
        break;
      frame++;
    }
    if (olaf_spectral_frontend_failed(s))
      return 1;
    if (end)
      break;
  }
  int failed = stream->ep.overflows || fflush(stdout) || !frame;
  free(mem);
  olaf_spectral_frontend_destroy(s);
  olaf_config_destroy(c);
  return failed;
}

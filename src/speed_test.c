/* Times the parts of the library on this machine: encoder, decoder, transmit,
 * receive, search. From the top of the repository:
 *   cc -O3 -ffast-math -std=c99 -Iinclude -o build/speed_test \
 *       src/speed_test.c src/escher.c -lm
 *   build/speed_test WEIGHTS.bin CN0_DB_HZ [SECONDS] */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "escher.h"

static double Now(void) { return (double)clock() / CLOCKS_PER_SEC; }

static float Gauss(void) {
  float u = (rand() + 1.0f) / (RAND_MAX + 2.0f),
        v = (rand() + 1.0f) / (RAND_MAX + 2.0f);
  return sqrtf(-2 * logf(u)) * cosf(6.2831853f * v);
}

int main(int argc, char** argv) {
  Escher* e = EscherOpen(argv[1]);
  float cn0 = atof(argv[2]);
  int secs = argc > 3 ? atoi(argv[3]) : 30, n = secs * 16000;
  float* x = malloc(4 * n);
  for (int i = 0; i < n; i++) {
    float t = i / 16000.0f;
    x[i] = 0.1f * sinf(6.2831853f * (120 + 30 * sinf(t)) * t) *
               (0.5f + 0.5f * sinf(3 * t)) +
           0.01f * Gauss();
  }
  float v[88], csi[44], o[480 * 4];
  for (int i = 0; i < 44; i++) csi[i] = 1;
  double t = Now();
  for (int i = 0; i + 480 <= n; i += 480) EscherEncodeFrame(e, x + i, v);
  double te = Now() - t;
  t = Now();
  for (int i = 0; i + 480 <= n; i += 480) EscherDecodeFrame(e, v, csi, o);
  double td = Now() - t;
  float* d = malloc(4 * (n * 3 / 2 + 20000));
  t = Now();
  int k = EscherTx(e, x, n, d);
  k += EscherTxEnd(e, d + k);
  double ttx = Now() - t;
  float* iq = malloc(8 * k);
  double ph = 0;
  EscherFm(d, k, &ph, iq);
  float s = sqrtf(24000.0f / powf(10, cn0 / 10) / 2);
  for (int i = 0; i < 2 * k; i++) iq[i] += s * Gauss();
  static float y[2 * 1440 + 24000];
  int tot = 0;
  EscherStatus st;
  t = Now();
  for (int i = 0; i + 1440 <= k; i += 1440)
    tot += EscherRx(e, iq + 2 * i, 1440, y);
  double trx = Now() - t;
  EscherRxStatus(e, &st);
  /* noise only: searching */
  for (int i = 0; i < 2 * k; i++) iq[i] = s * Gauss();
  EscherRxReset(e);
  t = Now();
  for (int i = 0; i + 1440 <= k; i += 1440) EscherRx(e, iq + 2 * i, 1440, y);
  double tn = Now() - t;
  printf(
      "%d s. encoder %.1fx, decoder %.1fx, tx %.1fx, rx locked %.1fx (out %d, "
      "cn0 %.1f), rx searching noise %.1fx\n",
      secs, secs / te, secs / td, secs / ttx, secs / trx, tot, st.cn0_db,
      secs / tn);
  printf(
      "ms per second of signal: encoder %.1f decoder %.1f rx %.1f (rx minus "
      "decoder %.1f) search %.1f\n",
      1000 * te / secs, 1000 * td / secs, 1000 * trx / secs,
      1000 * (trx - td) / secs, 1000 * tn / secs);
}

/* Simulated radio link and narrow FM voice (see radiosim.h). MIT license. */
#include "radiosim.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
enum { kFs = 24000 };
enum { kNosc = 32 };
enum { kNslow = 12 };
enum { kPlen = 31 }; /* a pulse, as the receiver's filter leaves it */
enum { kEvery = 8 }; /* the gain is worked out every so many samples */

struct RadioSim {
  uint32_t rng; /* noise */
  double cosa[kNosc], ph[kNosc], sf[kNslow], sp[kNslow], tune, line;
  float pulse[kPlen], tail[2 * kPlen];
  float g0[2], g1[2];
  int n;
  long t;
};

static uint32_t Next(uint32_t* r) {
  *r ^= *r << 13;
  *r ^= *r >> 17;
  *r ^= *r << 5;
  return *r;
}
static double Uni(uint32_t* r) { return (Next(r) + 0.5) / 4294967296.0; }
static void Gauss(uint32_t* r, float s, float* a, float* b) {
  double m = s * sqrt(-2 * log(Uni(r))), p = 2 * M_PI * Uni(r);
  *a = (float)(m * cos(p));
  *b = (float)(m * sin(p));
}
static double Window(int i, int n) {
  return 0.42 - 0.5 * cos(2 * M_PI * (i + 1) / (n + 1)) +
         0.08 * cos(4 * M_PI * (i + 1) / (n + 1));
}

RadioSim* RadioSimOpen(unsigned seed) {
  RadioSim* s = calloc(1, sizeof *s);
  s->rng = seed * 2654435761u + 1;
  for (int i = 0; i < kNosc; i++) {
    s->cosa[i] = cos(2 * M_PI * (i + Uni(&s->rng)) / kNosc);
    s->ph[i] = 2 * M_PI * Uni(&s->rng);
  }
  for (int i = 0; i < kNslow; i++) {
    s->sf[i] = 0.1 + 0.9 * Uni(&s->rng);
    s->sp[i] = 2 * M_PI * Uni(&s->rng);
  }
  double e = 0;
  for (int i = 0; i < kPlen; i++) {
    double x = 2.0 * 9500 / kFs * (i - kPlen / 2);
    s->pulse[i] =
        (float)(Window(i, kPlen) * (x == 0 ? 1 : sin(M_PI * x) / (M_PI * x)));
    e += s->pulse[i] * s->pulse[i];
  }
  for (int i = 0; i < kPlen; i++) s->pulse[i] /= (float)sqrt(e);
  s->g1[0] = 1;
  return s;
}

void RadioSimClose(RadioSim* s) { free(s); }

static void Level(RadioSim* s, const RadioSimSettings* c, float* g) {
  double re = 1, im = 0, a = 1, dt = (double)kEvery / kFs;
  if (c->fade_hz > 0) {
    re = im = 0;
    for (int i = 0; i < kNosc; i++) {
      re += cos(s->ph[i]);
      im += sin(s->ph[i]);
    }
    re /= sqrt(kNosc);
    im /= sqrt(kNosc);
  }
  for (int i = 0; i < kNosc; i++)
    s->ph[i] =
        fmod(s->ph[i] + 2 * M_PI * c->fade_hz * s->cosa[i] * dt, 2 * M_PI);
  double h = 0;
  for (int i = 0; i < kNslow; i++) {
    s->sp[i] = fmod(s->sp[i] + 2 * M_PI * s->sf[i] * dt, 2 * M_PI);
    h += sin(s->sp[i]);
  }
  if (c->hills)
    a = pow(10, 6 * h * sqrt(2.0 / kNslow) / 20) / 1.61; /* mean power 1 */
  if (c->gaps && s->t % kFs < kFs / 5) a = 0;
  g[0] = (float)(a * re);
  g[1] = (float)(a * im);
}

void RadioSimRun(RadioSim* s, const RadioSimSettings* c, float* iq, int n) {
  const float p = kFs / powf(10, c->cn0_db / 10), sd = sqrtf(p / 2);
  for (int i = 0; i < n; i++) {
    if (s->n == 0) {
      memcpy(s->g0, s->g1, sizeof s->g0);
      Level(s, c, s->g1);
    }
    float f = (float)(s->n + 1) / kEvery, a, b;
    float gr = s->g0[0] + f * (s->g1[0] - s->g0[0]),
          gi = s->g0[1] + f * (s->g1[1] - s->g0[1]);
    s->n = (s->n + 1) % kEvery;
    s->t++;
    s->tune += 2 * M_PI * c->tuning_hz / kFs;
    if (s->tune > M_PI)
      s->tune -= 2 * M_PI;
    else if (s->tune < -M_PI)
      s->tune += 2 * M_PI;
    float cr = (float)cos(s->tune), ci = (float)sin(s->tune),
          hr = gr * cr - gi * ci, hi = gr * ci + gi * cr;
    float x = iq[2 * i], y = iq[2 * i + 1];
    Gauss(&s->rng, sd, &a, &b);
    s->line += 120.0 / kFs;
    if (s->line >= 1) s->line -= 1;
    if (c->noise == 2 && s->line < 0.12) {
      a *= 10.05f;
      b *= 10.05f;
    } /* 1 ms of 20 dB more noise, 120 times a second */
    if (c->noise == 1 &&
        Uni(&s->rng) <
            50.0 / kFs) { /* energy 30 dB over that of 1 ms of noise */
      float u, v;
      Gauss(&s->rng, sqrtf(p / 2 * 24 * 1000), &u, &v);
      for (int k = 0; k < kPlen; k++) {
        s->tail[2 * k] += u * s->pulse[k];
        s->tail[2 * k + 1] += v * s->pulse[k];
      }
    }
    iq[2 * i] = x * hr - y * hi + a + s->tail[0];
    iq[2 * i + 1] = x * hi + y * hr + b + s->tail[1];
    memmove(s->tail, s->tail + 2, sizeof(float) * 2 * (kPlen - 1));
    s->tail[2 * kPlen - 2] = s->tail[2 * kPlen - 1] = 0;
  }
}

void RadioSimSpectrum(const float* iq, float* db) {
  enum { kN = 1024 };
  double power[kN] = {0}, e = 0;
  for (int part = 0; part < 3; part++) { /* three half-overlapping pieces */
    static float re[kN], im[kN];
    for (int i = 0; i < kN; i++) {
      unsigned r = 0;
      for (int b = 0; b < 10; b++) r |= ((unsigned)i >> b & 1) << (9 - b);
      float w = (float)(0.5 - 0.5 * cos(2 * M_PI * i / kN));
      re[r] = iq[2 * (part * 512 + i)] * w;
      im[r] = iq[2 * (part * 512 + i) + 1] * w;
      if (!part) e += w;
    }
    for (int len = 2; len <= kN; len *= 2)
      for (int k = 0; k < len / 2; k++) {
        float c = (float)cos(2 * M_PI * k / len),
              s = (float)-sin(2 * M_PI * k / len);
        for (int i = k; i < kN; i += len) {
          int j = i + len / 2;
          float x = re[j] * c - im[j] * s, y = re[j] * s + im[j] * c;
          re[j] = re[i] - x;
          im[j] = im[i] - y;
          re[i] += x;
          im[i] += y;
        }
      }
    for (int i = 0; i < kN; i++)
      power[(i + kN / 2) % kN] += re[i] * re[i] + im[i] * im[i];
  }
  for (int i = 0; i < kN / 2; i++)
    db[i] = (float)(10 * log10((power[2 * i] + power[2 * i + 1]) / 3 / (e * e) +
                               1e-12));
}

/* -------------------------------------------------------------- FM voice */
/* limiter at this many times the tracked level, which runs above the average */
static const float kDrive = 2.1f;
enum { kNa = 201 }; /* audio filter, at 16 kHz */
enum { kNr = 241 }; /* 16 -> 24 kHz, at 48 kHz */
enum { kNi = 97 };  /* receive filter, at 24 kHz */
enum { kNd = 601 }; /* de-emphasis and 24 -> 16 kHz, at 48 kHz */

struct FmVoice {
  float a[kNa], ah[kNa], r[kNr], rh[kNr], i[kNi], ih[2 * kNi], d[2][kNd],
      dh[kNd];
  double ph, dev;
  float pow, pr, pi;
  int rp, dp;
};

/* Symmetric filter with the gain g(f) at sample rate fs */
static void Design(float* h, int n, double fs, double (*g)(double)) {
  for (int i = 0; i < n; i++) {
    double s = 0;
    for (int f = 0; f < fs / 2; f += 5)
      s += 2 * g(f + 2.5) * cos(2 * M_PI * (f + 2.5) * (i - n / 2) / fs) * 5 /
           fs;
    h[i] = (float)(s * Window(i, n));
  }
}
static double GTx(double f) { return f > 300 && f < 3000 ? f / 1000 : 0; }
static double GUp(double f) { return f < 4000 ? 3 : 0; }
static double GIf(double f) { return f < 6000; }
static double GIf5(double f) { return f < 7500; }
static double GRx(double f) { return f > 300 && f < 3000 ? 2 * 1000 / f : 0; }
static double GFlat(double f) { return f > 100 && f < 4500 ? 2 : 0; }

static float Run(const float* h, float* hist, int n, float x) {
  memmove(hist, hist + 1, sizeof(float) * (size_t)(n - 1));
  hist[n - 1] = x;
  float s = 0;
  for (int i = 0; i < n; i++) s += h[i] * hist[i];
  return s;
}

FmVoice* FmVoiceOpen(float deviation) {
  FmVoice* f = calloc(1, sizeof *f);
  f->dev = deviation;
  Design(f->a, kNa, 16000, GTx);
  Design(f->r, kNr, 48000, GUp);
  Design(f->i, kNi, 24000, deviation > 3000 ? GIf5 : GIf);
  Design(f->d[0], kNd, 48000, GRx);
  Design(f->d[1], kNd, 48000, GFlat);
  f->pow = 0.002f;
  return f;
}
void FmVoiceClose(FmVoice* f) { free(f); }

void FmVoiceTx(FmVoice* f, const float* x, int n, float* iq) {
  int k = 0;
  for (int i = 0; i < n; i++) {
    float y = Run(f->a, f->ah, kNa, x[i]), p = y * y;
    f->pow += (p - f->pow) * (p > f->pow ? 1.0f / 8000 : 1.0f / 48000);
    if (f->pow < 1e-6f) f->pow = 1e-6f;
    y /= kDrive * sqrtf(f->pow);
    y = y > 1 ? 1 : y < -1 ? -1 : y;
    for (int u = 0; u < 3; u++) {
      memmove(f->rh, f->rh + 1, sizeof(float) * (kNr - 1));
      f->rh[kNr - 1] = u ? 0 : y;
      if (f->rp ^= 1) {
        float s = 0;
        for (int j = 0; j < kNr; j++) s += f->r[j] * f->rh[j];
        f->ph = fmod(f->ph + 2 * M_PI * f->dev * s / kFs, 2 * M_PI);
        iq[2 * k] = (float)cos(f->ph);
        iq[2 * k + 1] = (float)sin(f->ph);
        k++;
      }
    }
  }
}

void FmVoiceRx(FmVoice* f, const float* iq, int n, float* out, int flat) {
  int k = 0;
  for (int i = 0; i < n; i++) {
    float re = Run(f->i, f->ih, kNi, iq[2 * i]),
          im = Run(f->i, f->ih + kNi, kNi, iq[2 * i + 1]);
    float w = atan2f(im * f->pr - re * f->pi, re * f->pr + im * f->pi) *
              (float)(kFs / (2 * M_PI * f->dev));
    f->pr = re;
    f->pi = im;
    for (int u = 0; u < 2; u++) {
      memmove(f->dh, f->dh + 1, sizeof(float) * (kNd - 1));
      f->dh[kNd - 1] = u ? 0 : w;
      if (f->dp == 0) {
        float s = 0;
        for (int j = 0; j < kNd; j++) s += f->d[flat][j] * f->dh[j];
        s *= flat ? 0.15f : kDrive * sqrtf(f->pow); /* as loud as it went in */
        out[k++] = s > 1 ? 1 : s < -1 ? -1 : s;
      }
      f->dp = (f->dp + 1) % 3;
    }
  }
}

/* ------------------------------------------------- an FM radio's loudspeaker
 */
struct FmRadio {
  float i[kNi], ih[2 * kNi], pr, pi;
  double em, q[3][5], z[3][2];
};

/* Second-order section: low (or high) cut at fc with the given Q. */
static void Section(double* q, double fc, double q_factor, int high) {
  double w = 2 * M_PI * fc / kFs, al = sin(w) / (2 * q_factor), c = cos(w),
         a0 = 1 + al, b = high ? (1 + c) / 2 : (1 - c) / 2;
  q[0] = b / a0;
  q[1] = (high ? -2 : 2) * b / a0;
  q[2] = b / a0;
  q[3] = -2 * c / a0;
  q[4] = (1 - al) / a0;
}

FmRadio* FmRadioOpen(void) {
  FmRadio* f = calloc(1, sizeof *f);
  Design(f->i, kNi, 24000, GIf);
  Section(f->q[0], 300, 0.7071, 1);
  Section(f->q[1], 3000, 0.5412, 0);
  Section(f->q[2], 3000, 1.3066, 0);
  return f;
}
void FmRadioClose(FmRadio* f) { free(f); }

void FmRadioRx(FmRadio* f, const float* iq, int n, float* out) {
  const double k = 1 - exp(-2 * M_PI * 300 /
                           kFs); /* de-emphasis: 6 dB per octave above 300 Hz */
  for (int i = 0; i < n; i++) {
    float re = Run(f->i, f->ih, kNi, iq[2 * i]),
          im = Run(f->i, f->ih + kNi, kNi, iq[2 * i + 1]);
    double x = atan2f(im * f->pr - re * f->pi, re * f->pr + im * f->pi) *
               (kFs / (2 * M_PI * 2500));
    f->pr = re;
    f->pi = im;
    x = f->em += k * (x - f->em);
    for (int s = 0; s < 3; s++) {
      const double* q = f->q[s];
      double y = q[0] * x + f->z[s][0];
      f->z[s][0] = q[1] * x - q[3] * y + f->z[s][1];
      f->z[s][1] = q[2] * x - q[4] * y;
      x = y;
    }
    out[i] = (float)x;
  }
}

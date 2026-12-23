/* Receiver: finds and follows the signal by itself. Included by escher.c.
 * Search: the left-over carrier gives frequency and drift; the pilots,
 * correlated over about half a second, give frame timing and which way the
 * phase runs. Track: every 120 ms a 480 ms window is solved jointly for the
 * voice values, the carrier (level, phase, fading) and small timing and
 * frequency errors, starting from the previous window's answer. The pilots also
 * show what the transmitter's audio path did (deviation, filtering): that is
 * learned slowly and built into the signal model. */
enum { kWin = 16 }; /* frames in a tracking window */
#ifndef ESCHER_RX_STEP
/* frames it advances, and hands over at a time (2: twice the work, 60 ms less
 * delay) */
#define ESCHER_RX_STEP 4
#endif
enum { kStep = ESCHER_RX_STEP };
static const double kPart =
    (kStep / 4.0); /* the loops were tuned for steps of 4 frames */
#ifndef ESCHER_RX_PASSES
#define ESCHER_RX_PASSES 4 /* over a window that was nearly solved before */
#endif
enum { kPasses = ESCHER_RX_PASSES };
#ifndef ESCHER_RX_JOINT
/* steps at most, for all values of a window together */
#define ESCHER_RX_JOINT 5
#endif
enum { kJoint = ESCHER_RX_JOINT };
enum { kLen = ((kWin + 1) * kH) };
enum { kLo = kH }; /* samples kLo..kHi of a window are used */
enum { kHi = (kWin * kH) };
enum { kLo3 = (kLo / 3) }; /* the same at every third sample */
enum { kHi3 = (kHi / 3) };
enum { kDec = 24 }; /* the carrier is estimated at 1 kHz */
enum { kNcar = ((kWin - 1) * kH / kDec) };
enum {
  kUpn = 29
}; /* taps of the filter between a third of the rate and all of it */
enum { kNshape = 6 }; /* ways an audio path can bend the signal */
enum { kNf = 32768 }; /* for filtering */
enum { kPer = (kSup * kH) };
enum { kFcn = 7680 };   /* carrier search */
enum { kFcnear = 960 }; /* +-3 kHz */
enum { kFcm = 2720 };   /* +-8.5 kHz */
enum { kFcx = 40 };     /* room for drift */
enum {
  kFcw = (2 * (kFcm + kFcx) + 1)
}; /* frequencies kept of a search spectrum */
#ifndef ESCHER_RX_FCHOP
/* samples from one search spectrum to the next (480: twice the work, no better
 * lock) */
#define ESCHER_RX_FCHOP 960
#endif
enum { kFchop = ESCHER_RX_FCHOP };
enum {
  kFcrows = (30720 / kFchop)
}; /* spectra remembered: the longest search takes 29 */
static const float kThreshold = 5.6f;
#ifndef ESCHER_RX_EVERY
#define ESCHER_RX_EVERY 4 /* frames between searches */
#endif
enum { kEvery = ESCHER_RX_EVERY };
enum { kRxmax = ((40 + 1) * kH) }; /* longest stretch searched */
static const int kSearch[2] = {20, 40};
static const double kSpread[kNshape] = {0.4, 0.4, 0.08, 0.4, 0.2, 0.03};

typedef struct {
  float score, freq, rate;
  double start;
  int pol;
} Hit;

/* The k-th smallest of a (n values, reordered: those before k are not larger).
 */
static float Kth(float* a, int n, int k) {
  int lo = 0, hi = n - 1;
  while (lo < hi) {
    float p = a[(lo + hi) / 2];
    int i = lo, j = hi;
    while (i <= j) {
      while (a[i] < p) i++;
      while (a[j] > p) j--;
      if (i <= j) {
        float t = a[i];
        a[i++] = a[j];
        a[j--] = t;
      }
    }
    if (k <= j)
      hi = j;
    else if (k >= i)
      lo = i;
    else
      break;
  }
  return a[k];
}

#include "audio.inc"

enum { kLen3 = kLen / 3, kH3 = kH / 3 };

typedef struct Receiver {
  /* tables */
  RfftPlan rlen, rper, rlow;
  float* low3;  /* a window at a third of the rate */
  FftPlan f120; /* for the values' shapes at a third of the rate (see Synth3) */
  Cpx pre4[kH3 / 2], post4[kH3 / 2];
  float win3[2 * kH3];
  Cpx g1[kNb], g_f[kNb],
      /* what each value is multiplied by: nothing, the audio path, the same a
         quarter turn on */
      g_g[kNb];
  float up[3][10], down[kUpn], dcorr[kNb], lp30[37];
  FftPlan fnf, f480, fcn, fng; /* fnf: only while the tables are made */
  Cpx* filt3[2];               /* the first two for averages of 8 samples */
  Cpx* filt[2]; /* low-passes: 12 and 60 Hz; only while the tables are made */
  int flen[2];
  Cpx* pwave; /* spectrum of the pilots' phase over one period */
  float pwave_ms;
  Cpx* shape[kNshape]; /* over kLen/2 + 1 frequencies */
  int bin[kNb], rank[kNbank];
  const float *bw[kNbank], *bu[kNbank];
  float hann480[480], hann1920[1920], prior[kNb], q;
  uint8_t fre[kNb], pilot[kNb], both[kNb]; /* to be solved for; pilot; either */
  /* stream */
  Cpx *buf, *cln; /* as received; with bursts of noise bridged */
  uint8_t* mk;    /* samples of a burst */
  long base, have, cap, done,
      upto; /* cln is final before done, provisional up to upto */
  long next_search, tried;
  int locked;
  float now, usual; /* how well the pilots fit in the last step, and normally */
  int gone;         /* steps without a signal */
  int mute, over, proven, fresh;
  float vol;  /* see Gate() */
  long ended; /* where the last lock was lost */
  /* lock */
  int pol, first, tries, low, seen, solved;
  double ppm, fref, fat, rate, t0;
  long fr;
  double path[kNshape], p_a[kNshape][kNshape], pb[kNshape];
  float quick, pc, pv;
  float x[kWin][kNb], snr[kWin][kNb];
  float cn0, blanked;
  /* where in the stream the next frame to be heard starts; < 0: no matter */
  double due;
  /* work */
  Cpx *w1, *w2, *w3, *w4; /* kNf each */
  Cpx *z, *e, *g, *sp, *h_spec;
  float *ph, *r, *tmp, *pow;
  uint8_t* bad;
  /* search spectra of 80 ms each, every 20 ms, and where each starts in the
   * stream (-1: none) */
  float* fcp;
  long fcat[kFcrows];
  int audio; /* the stream is a radio's audio, not I/Q */
  Audio au;
  double path0[kNshape], spread[kNshape];
  IdReader id;
  char call[12], grid[8];
  float vsnr;
} Receiver;

/* ------------------------------------------------------------- small parts */
static float Median(float* a, int n) {
  float u = Kth(a, n, n / 2);
  if (n & 1) return u;
  float l = a[0];
  for (int i = 1; i < n / 2; i++)
    if (a[i] > l) l = a[i];
  return 0.5f * (l + u);
}

/* Low-pass number f, as its transform over kNf points. Uses w1 (kNf long). */
static void MakeFilter(Receiver* r, int f, double fc, int n) {
  const FftPlan* t = &r->fnf;
  double s = 0;
  double* h = malloc(sizeof(double) * (size_t)n);
  for (int i = 0; i < n; i++) {
    double a = 2 * fc / kFs * (i - n / 2),
           c = a == 0 ? 1 : sin(M_PI * a) / (M_PI * a);
    h[i] = c * (0.5 - 0.5 * cos(2 * M_PI * i / (n - 1)));
    s += h[i];
  }
  memset(r->w1, 0, sizeof(Cpx) * kNf);
  for (int i = 0; i < n; i++) r->w1[i].re = (float)(h[i] / s / t->n);
  free(h);
  r->filt[f] = malloc(sizeof(Cpx) * kNf);
  r->flen[f] = n;
  Fft(t, r->w1, r->filt[f], 0);
}

/* y at n positions p0, p0 + step, ...: band-limited interpolation. */
static void Interpolate(const Cpx* y, long ny, double p0, double step, int n,
                        Cpx* out) {
  static const float kAngle = (float)(2 * M_PI / 17);
  float ck[16], sk[16];
  for (int k = 0; k < 16; k++) {
    ck[k] = cosf(kAngle * (float)(k - 7));
    sk[k] = sinf(kAngle * (float)(k - 7));
  }
  for (int i = 0; i < n; i++) {
    double p = p0 + step * i, fl = floor(p);
    long j = (long)fl;
    float f = (float)(p - fl), cf = cosf(kAngle * f), sf = sinf(kAngle * f),
          w[16], s = 0;
    if (f < 1e-6f) f = 1e-6f;
    if (f > 1 - 1e-6f) f = 1 - 1e-6f;
    for (int k = 0; k < 16;
         k++) { /* sinc times a raised cosine; common factors drop out */
      w[k] = (k & 1 ? 1.0f : -1.0f) / (f - (float)(k - 7)) *
             (1 + cf * ck[k] + sf * sk[k]);
      s += w[k];
    }
    Cpx a = {0, 0};
    if (j >= 7 && j + 8 < ny) {
      const Cpx* q = y + j - 7;
      for (int k = 0; k < 16; k++) {
        a.re += w[k] * q[k].re;
        a.im += w[k] * q[k].im;
      }
    } else
      for (int k = 0; k < 16; k++) {
        long l = j + k - 7;
        l = l < 0 ? 0 : l >= ny ? ny - 1 : l;
        a.re += w[k] * y[l].re;
        a.im += w[k] * y[l].im;
      }
    out[i].re = a.re / s;
    out[i].im = a.im / s;
  }
}

/* Noise per sample: median of the spectrum beyond 8 kHz from the middle. */
static float NoiseFloor(Receiver* r, const Cpx* y, int n, float bad) {
  float power[480] = {0}, v[480];
  Cpx a[480], b[480];
  int m = n / 480, k = 0;
  if (m < 1) return 1e-12f;
  float e = 0;
  for (int i = 0; i < 480; i++) e += r->hann480[i] * r->hann480[i];
  for (int j = 0; j < m; j++) {
    for (int i = 0; i < 480; i++) {
      a[i].re = y[j * 480 + i].re * r->hann480[i];
      a[i].im = y[j * 480 + i].im * r->hann480[i];
    }
    Fft(&r->f480, a, b, 0);
    for (int i = 161; i < 320; i++)
      power[i] += b[i].re * b[i].re + b[i].im * b[i].im;
  }
  for (int i = 161; i < 320; i++) v[k++] = power[i];
  float f = Median(v, k) / ((float)m * e) / (1 - bad);
  return f > 1e-12f ? f : 1e-12f;
}

#ifndef ESCHER_RX_BLANK0
/* samples it skips when taking medians: of single samples, of averages of 12 */
#define ESCHER_RX_BLANK0 2
#define ESCHER_RX_BLANK1 9
#endif
enum { kBlank0 = ESCHER_RX_BLANK0, kBlank1 = ESCHER_RX_BLANK1 };
/* Noise blanker: marks short bursts and bridges them with straight lines.
 * Returns the share of samples marked. */
static float Blanker(Receiver* r, Cpx* y, int n, uint8_t* bad) {
  const int kB = 48, m = n / kB;
  memset(bad, 0, (size_t)n);
  if (m < 15) return 0;
  float *a = r->tmp, *w = r->pow, mid[kRxmax / 48 + 1], lim[kRxmax / 48 + 1];
  for (int pass = 0; pass < 2; pass++) {
    int near = pass ? 15 : 5, grow = pass ? 4 : 1, nb = m - near + 1,
        l = near * kB, until = -1;
    float k = pass ? 6.0f : 5.0f;
    if (!pass)
      for (int i = 0; i < n; i++)
        a[i] = sqrtf(y[i].re * y[i].re + y[i].im * y[i].im);
    else { /* averages of 12 samples */
      double s = 0;
      for (int i = 0; i < 6; i++)
        s += (double)y[i].re * y[i].re + (double)y[i].im * y[i].im;
      for (int i = 0; i < n; i++) { /* s covers i-6 .. i+5 */
        int lo = i < 6 ? 0 : i - 6, hi = i + 6 > n ? n : i + 6;
        a[i] = (float)sqrt(s > 0 ? s / (hi - lo) : 0);
        if (i + 6 < n)
          s += (double)y[i + 6].re * y[i + 6].re +
               (double)y[i + 6].im * y[i + 6].im;
        if (i >= 6)
          s -= (double)y[i - 6].re * y[i - 6].re +
               (double)y[i - 6].im * y[i - 6].im;
      }
    }
    for (int b = 0; b < nb; b++) {
      const int by = pass ? kBlank1 : kBlank0,
                c = l / by; /* averages change slowly: a few tell enough */
      for (int i = 0; i < c; i++) w[i] = a[b * kB + i * by];
      mid[b] = Median(w, c);
      for (int i = 0; i < c; i++) w[i] = fabsf(a[b * kB + i * by] - mid[b]);
      lim[b] = mid[b] + k * 1.48f * Median(w, c);
    }
    for (int i = 0; i < n; i++) {
      int j = i / kB - near / 2;
      j = j < 0 ? 0 : j >= nb ? nb - 1 : j;
      if (a[i] > lim[j]) {
        for (int q = i - grow < 0 ? 0 : i - grow; q < i; q++) bad[q] = 1;
        until = i + grow;
      }
      if (i <= until) bad[i] = 1;
    }
  }
  int cnt = 0;
  for (int i = 0; i < n; i++) cnt += bad[i];
  if (!cnt || cnt > 0.4f * (float)n) {
    memset(bad, 0, (size_t)n);
    return 0;
  }
  for (int i = 0; i < n; i++) {
    if (!bad[i]) continue;
    int j = i;
    while (j < n && bad[j]) j++; /* i-1 and j are good, if they exist */
    Cpx p = y[i > 0 ? i - 1 : j], q = y[j < n ? j : i - 1];
    for (int l = i; l < j; l++) {
      float f = (float)(l - i + 1) / (float)(j - i + 1);
      y[l].re = p.re + f * (q.re - p.re);
      y[l].im = p.im + f * (q.im - p.im);
    }
    i = j;
  }
  return (float)cnt / (float)n;
}

/* The blanker on the stream: each sample is looked at once, with kCtx samples
 * of surroundings on either side, not again for every window it is part of. */
enum { kCtx = 480 };
static void CleanTo(Receiver* r, long s1) {
  if (s1 > r->have) s1 = r->have;
  if (s1 <= r->done || r->upto == r->have) return;
  long a = r->done - kCtx < 0 ? 0 : r->done - kCtx, b = r->have;
  if (b - a > kRxmax) a = b - kRxmax;
  if (a > r->done) { /* too far behind: what is skipped stays as it was */
    memcpy(r->cln + r->done, r->buf + r->done,
           sizeof(Cpx) * (size_t)(a - r->done));
    memset(r->mk + r->done, 0, (size_t)(a - r->done));
    r->done = a;
  }
  Cpx* y = r->e;
  int n = (int)(b - a);
  memcpy(y, r->buf + a, sizeof(Cpx) * (size_t)n);
  Blanker(r, y, n, r->bad);
  memcpy(r->cln + r->done, y + (r->done - a),
         sizeof(Cpx) * (size_t)(b - r->done));
  memcpy(r->mk + r->done, r->bad + (r->done - a), (size_t)(b - r->done));
  if (b - kCtx > r->done) r->done = b - kCtx;
  r->upto = b;
}

/* Sines and cosines of n angles of moderate size, eight and more at a time. */
static void SincosAll(const float* a, int n, float* s, float* c) {
  for (int i = 0; i < n; i++) {
    float x = 0.5f * (a[i] - 6.2831853f * rintf(a[i] * 0.15915494f)), y = x * x;
    float u =
        x * (1 + y * (-1.6666667e-1f +
                      y * (8.3333333e-3f +
                           y * (-1.9841270e-4f +
                                y * (2.7557319e-6f - y * 2.5052108e-8f)))));
    float v =
        1 +
        y * (-0.5f + y * (4.1666667e-2f +
                          y * (-1.3888889e-3f +
                               y * (2.4801587e-5f + y * (-2.7557319e-7f +
                                                         y * 2.0876757e-9f)))));
    s[i] = 2 * u * v;
    c[i] = 1 - 2 * u * u;
  }
}

/* ------------------------------------------------------------------ search */
/* Power spectra of y, 1920 samples at a time, every kFchop. y starts at sample
 * `at` of the stream. A spectrum of samples that will not change any more
 * (before `final`) is kept: the next search, 120 ms later, covers nearly the
 * same stretch. */
static int Spectra(Receiver* r, const Cpx* y, int n, long at, long final,
                   const float** row) {
  int nf = (n - 1920) / kFchop + 1;
  for (int j = 0; j < nf; j++) {
    long pos = at + (long)j * kFchop;
    int slot = (int)((pos / kFchop) % kFcrows);
    float* power = r->fcp + (size_t)slot * kFcw;
    row[j] = power;
    if (r->fcat[slot] == pos) continue;
    memset(r->w1, 0, sizeof(Cpx) * kFcn);
    for (int i = 0; i < 1920; i++) {
      r->w1[i].re = y[j * kFchop + i].re * r->hann1920[i];
      r->w1[i].im = y[j * kFchop + i].im * r->hann1920[i];
    }
    Fft(&r->fcn, r->w1, r->w2, 0);
    for (int i = 0; i < kFcw; i++) {
      Cpx v = r->w2[(i - kFcm - kFcx + kFcn) % kFcn];
      power[i] = v.re * v.re + v.im * v.im;
    }
    r->fcat[slot] = pos + 1920 <= final ? pos : -1;
  }
  return nf;
}

/* Frequency in the middle of the stretch and drift, from the carrier that is
 * left: within +-3 kHz (0) and anywhere (1). */
static void FindCarrier(const float** row, int nf, float* freq, float* rate) {
  enum { kM = 2 * kFcm + 1 };
  static float s[kM], c[kM];
  static double cum[kM + 1];
  const float df = (float)kFs / kFcn;
  float best[2] = {-1, -1};
  for (int d = -8; d <= 8; d++) {
    memset(c, 0, sizeof c);
    for (int j = 0; j < nf; j++) {
      const float* p =
          row[j] + kFcx +
          (int)lrint(d * 15.0 * ((j - (nf - 1) / 2.0) * kFchop / kFs) / df);
      for (int i = 0; i < kM; i++) c[i] += p[i];
    }
    cum[0] = 0;
    for (int i = 0; i < kM; i++) {
      s[i] = 0;
      for (int k = i < 2 ? 0 : i - 2; k <= i + 2 && k < kM; k++)
        s[i] += c[k] / 5;
      cum[i + 1] = cum[i] + s[i];
    }
    for (int w = 0; w < 2; w++) { /* near, and the whole range */
      const int m = w ? kFcm : kFcnear;
      int top = 0;
      float tv = -1;
      for (int i = kFcm - m; i <= kFcm + m;
           i++) { /* it must stand out of its surroundings */
        int lo = i < 64 ? 0 : i - 64, hi = i + 65 > kM ? kM : i + 65;
        float v =
            s[i] *
            sqrtf(s[i] / (float)((cum[hi] - cum[lo]) / (hi - lo) + 1e-30));
        if (v > tv) {
          tv = v;
          top = i;
        }
      }
      if (s[top] > best[w]) {
        best[w] = s[top];
        freq[w] = (float)(top - kFcm) * df;
        rate[w] = (float)d * 15.0f;
      }
    }
  }
}

enum { kNg = 4096 }; /* the carrier's slow part is worked out at 3 kHz */
static Hit PilotsAt(Receiver* r, const Cpx* y, int n, float f0, float rate) {
  Cpx *z = r->w3, *g = r->w4;
  Hit best = {-1, 0, rate, 0, 1};
  for (int i = 0; i < n; i++) {
    double t = (i - n / 2.0) / kFs, a = -2 * M_PI * (f0 * t + rate * t * t / 2);
    Cpx w = {(float)cos(a), (float)sin(a)};
    z[i] = Cmul(y[i], w);
  }
  /* Both carrier filters let through a few hundred Hz at most: averages of 8
   * samples (3 kHz) hold all of that, one short transform of them serves both
   * filters, and the samples between come from a curve through four points.
   * (The filters make up for what the averaging does to their band.) */
  static Cpx av[kNg], av_spec[kNg];
  memset(av, 0, sizeof av);
  for (int j = 0; j < n / 8; j++) {
    Cpx a = {0, 0};
    for (int i = 8 * j; i < 8 * j + 8; i++) a = Cadd(a, z[i]);
    av[j] = a;
  }
  Fft(&r->fng, av, av_spec, 0);
  for (int way = 0; way < 2; way++) { /* steady and fading carriers */
    static float acc[kPer], c[kPer], s2[kPer];
    static Cpx lo[kNg], gl[kNg];
    Cpx c_spec[kPer / 2 + 1];
    for (int k = 0; k < kNg; k++) lo[k] = Cmul(av_spec[k], r->filt3[way][k]);
    Fft(&r->fng, lo, gl, 1);
    const int half = r->flen[way] / 2, by = kNf / kNg;
    for (int i = 0; i < n; i++) {
      int p = i + half, j = p / by;
      float u = (float)(p % by) / by, u2 = u * u, u3 = u2 * u;
      float a0 = -0.5f * u3 + u2 - 0.5f * u, a1 = 1.5f * u3 - 2.5f * u2 + 1,
            a2 = -1.5f * u3 + 2 * u2 + 0.5f * u, a3 = 0.5f * u3 - 0.5f * u2;
      const Cpx *q0 = &gl[(j - 1) & (kNg - 1)], *q1 = &gl[j],
                *q2 = &gl[(j + 1) & (kNg - 1)], *q3 = &gl[(j + 2) & (kNg - 1)];
      g[i].re = a0 * q0->re + a1 * q1->re + a2 * q2->re + a3 * q3->re;
      g[i].im = a0 * q0->im + a1 * q1->im + a2 * q2->im + a3 * q3->im;
    }
    /* The phase the carrier leaves, folded over one period of the pilots.
     * Its slow part needs no filter: the pilots have nothing below 400 Hz,
     * and the match below is against them alone. */
    memset(acc, 0, sizeof acc);
    for (int i = 0; i < n; i++)
      acc[i % kPer] += z[i].im * g[i].re - z[i].re * g[i].im;
    Rfft(&r->rper, acc, c_spec);
    for (int i = 0; i <= kPer / 2; i++) {
      Cpx p = {r->pwave[i].re, -r->pwave[i].im};
      c_spec[i] = Cmul(c_spec[i], p);
    }
    Irfft(&r->rper, c_spec, c);
    double sum = 0;
    int top = 0;
    for (int i = 0; i < kPer; i++) {
      s2[i] = c[i] * c[i];
      if (s2[i] > c[top] * c[top]) top = i;
    }
    const int low = kPer * 9 / 10;
    Kth(s2, kPer, low);
    for (int i = 0; i < low; i++) sum += s2[i];
    float scale = 1.0f / ((float)sqrt(sum / low) * 1.27f + 1e-30f);
    float a = fabsf(c[(top + kPer - 1) % kPer]), b = fabsf(c[top]),
          d = fabsf(c[(top + 1) % kPer]);
    if (b * scale > best.score) {
      best.score = b * scale;
      best.start = top + 0.5 * (a - d) / (a - 2 * b + d - 1e-12f);
      best.pol = c[top] > 0 ? 1 : -1;
    }
  }
  best.freq = f0 - rate * (float)n / 2 / kFs;
  return best;
}

/* Both ranges, the better fit wins: another station's carrier further out must
 * not hide us, and one of our own sidebands must not pass for us. */
static Hit Acquire(Receiver* r, const Cpx* y, int n, long at) {
  float f[2] = {0, 0}, d[2] = {0, 0};
  const float* row[kFcrows];
  int nf = Spectra(r, y, n, at, r->base + r->done, row);
  FindCarrier(row, nf, f, d);
  Hit a = PilotsAt(r, y, n, f[0], d[0]);
  if (f[1] == f[0] && d[1] == d[0]) return a;
  Hit b = PilotsAt(r, y, n, f[1], d[1]);
  return b.score > a.score ? b : a;
}

/* Best result over the stretches of signal that end at `end`. */
static int Look(Receiver* r, long end, Hit* h, long* at) {
  for (int s = 0; s < 2; s++) {
    long n = (kSearch[s] + 1) * kH, a = end - n;
    if (a < r->base) break;
    Cpx* y = r->e; /* scratch, kRxmax long */
    if (r->audio) {
      memcpy(y, r->buf + (a - r->base), sizeof(Cpx) * (size_t)n);
      *h = AcquireAudio(&r->au, &r->rper, y, (int)n);
    } else {
      CleanTo(r, end - r->base);
      memcpy(y, r->cln + (a - r->base), sizeof(Cpx) * (size_t)n);
      *h = Acquire(r, y, (int)n, a);
    }
    if (h->score >= kThreshold) {
      h->start += (double)a;
      *at = a;
      return 1;
    }
  }
  return 0;
}

static double FreqAt(const Receiver* r, double at) {
  return r->fref + r->rate * (at - r->fat) / kFs;
}

static void Start(Escher* m, long end, const Hit* h, long at) {
  Receiver* r = m->rx;
  r->locked = 1;
  r->pol = h->pol;
  r->ppm = 0;
  r->fref = h->freq;
  r->fat = (double)at;
  r->rate = h->rate;
  r->t0 = h->start - kPer;
  double from =
      (double)(at + 10 > end - (kWin + 2) * kH ? at + 10
                                               : end - (kWin + 2) * kH);
  r->fr = (long)ceil((from - r->t0) / kH);
  r->solved = 0;
  r->first = 1;
  r->tries = 0;
  r->low = 0;
  r->seen = 0;
  for (int i = 0; i < kNshape; i++) {
    r->path0[i] = 0;
    r->spread[i] = r->audio ? kAudioSpread[i] : kSpread[i];
  }
  if (r->audio) {
    AudioPath(r->path0, (int)h->freq);
    r->fref = 0;
  }
  memcpy(r->path, r->path0, sizeof r->path);
  memset(r->p_a, 0, sizeof r->p_a);
  memset(r->pb, 0, sizeof r->pb);
  for (int i = 0; i < kNshape; i++)
    r->p_a[i][i] = 1 / (r->spread[i] * r->spread[i]);
  r->quick = 6;
  r->pc = r->pv = 0;
  r->fresh = 1;
  IdReset(&r->id);
}

/* ------------------------------------------------------------------- track */
/* One window of I/Q at the frame times, tuned to zero, into z and bad. */
static void Window(Receiver* r, float* s2) {
  double step = 1 + r->ppm,
         p0 = r->t0 + (double)r->fr * kH * step - (double)r->base,
         a = p0 + kLo * step, b = p0 + kHi * step;
  long s0 = (long)a - 400, s1 = (long)b + 400;
  if (s0 < 0) s0 = 0;
  if (s1 > r->have) s1 = r->have;
  int n = (int)(s1 - s0);
  if (r->audio) {
    Audio* q = &r->au;
    /* Both bands lie below 3 kHz: every third sample holds all of them. */
    Interpolate(r->buf + s0, n, a - (double)s0, 3 * step, kHi3 - kLo3,
                r->z + kLo3);
    if (r->first) q->level = Loudness(q, r->z + kLo3, kHi3 - kLo3, kQuiet3);
    float g = (float)r->pol / q->level;
    memset(q->p0, 0, sizeof(float) * kLen3);
    memset(q->b0, 0, sizeof(float) * kLen3);
    for (int i = kLo3; i < kHi3; i++) {
      q->p0[i] = g * r->z[i].re;
      q->b0[i] = g * r->z[i].im;
    }
    r->blanked = 0;
    *s2 = 1;
    return;
  }
  uint8_t* bb = r->bad + kLen; /* marks on the stream, before resampling */
  CleanTo(r, s1);
  memcpy(r->e, r->cln + s0, sizeof(Cpx) * (size_t)n);
  memcpy(bb, r->mk + s0, (size_t)n);
  memset(r->z, 0, sizeof(Cpx) * kLen);
  memset(r->bad, 0, kLen);
  Interpolate(r->e, n, a - (double)s0, step, kHi - kLo, r->z + kLo);
  int cnt = 0;
  for (int i = kLo; i < kHi; i++) {
    double p = p0 + i * step, t = (p + (double)r->base - r->fat) / kFs,
           w = -2 * M_PI * (r->fref * t + r->rate * t * t / 2);
    long j = lrint(p) - s0;
    Cpx c = {(float)cos(w), (float)sin(w)};
    r->bad[i] = bb[j < 0 ? 0 : j >= n ? n - 1 : j];
    cnt += r->bad[i];
    r->z[i] = Cmul(r->z[i], c);
    if (r->pol < 0) r->z[i].im = -r->z[i].im;
  }
  long a0 = (long)(kLo + r->t0 + (double)r->fr * kH - (double)r->base);
  a0 = (a0 < 0 ? 0 : a0) - s0;
  if (a0 < 0) a0 = 0;
  r->blanked = (float)cnt / (kHi - kLo);
  *s2 =
      NoiseFloor(r, r->e + a0,
                 n - (int)a0 < kHi - kLo ? n - (int)a0 : kHi - kLo, r->blanked);
}

/* Solve A x = b, A symmetric positive definite, small. */
static void Solve(double a_mat[kNshape][kNshape], const double* b, double* x) {
  double chol[kNshape][kNshape] = {{0}}, y[kNshape];
  for (int i = 0; i < kNshape; i++) {
    for (int j = 0; j <= i; j++) {
      double s = a_mat[i][j];
      for (int k = 0; k < j; k++) s -= chol[i][k] * chol[j][k];
      chol[i][j] = i == j ? sqrt(s > 1e-12 ? s : 1e-12) : s / chol[j][j];
    }
    y[i] = b[i];
    for (int k = 0; k < i; k++) y[i] -= chol[i][k] * y[k];
    y[i] /= chol[i][i];
  }
  for (int i = kNshape - 1; i >= 0; i--) {
    x[i] = y[i];
    for (int k = i + 1; k < kNshape; k++) x[i] -= chol[k][i] * x[k];
    x[i] /= chol[i][i];
  }
}

static double Turning(const Cpx* g, int k) {
  double re = 0, im = 0;
  for (int i = k; i < kNcar; i++) {
    re += g[i].re * g[i - k].re + g[i].im * g[i - k].im;
    im += g[i].im * g[i - k].re - g[i].re * g[i - k].im;
  }
  return atan2(im, re) / (2 * M_PI * k * kDec / kFs);
}

/* ----------------------------------------------- one window of radio audio
 * All of it at every third sample, 8 kHz.
 * Phase that the values make behind the path, and the way back; the path is
 * folded into the values' shapes (see Fold). */
static void Synth3(const Receiver* r, const Cpx* g, float x[kWin][kNb],
                   float* p);
static void Analyse3(const Receiver* r, const Cpx* g, const float* p,
                     const uint8_t* which, float v[kWin][kNb]);
static void Model(Escher* m, float x[kWin][kNb], float* p) {
  const float gain = (float)sqrt((double)kH / kNb);
  Synth3(m->rx, m->rx->g_f, x, p);
  for (int i = 0; i < kLen3; i++) p[i] *= gain;
}
static void Back(Escher* m, const float* p, const uint8_t* which,
                 float v[kWin][kNb]) {
  const float gain =
      3 * (float)sqrt((double)kH / kNb); /* 3: a third of the samples */
  Analyse3(m->rx, m->rx->g_f, p, which, v);
  for (int t = 0; t < kWin; t++)
    for (int k = 0; k < kNb; k++) v[t][k] *= gain;
}

/* Clicks: below its threshold an FM radio slips whole turns of phase. Finds
 * them in e (our band, radians) and writes what they add to our band and to
 * the band above into k and kb. which: values whose slots are left out of it.
 * lim0: median noise. */
static void Unclick(Escher* m, const float* e, const uint8_t* which,
                    const float* h2, float lim0) {
  Receiver* r = m->rx;
  Audio* a = &r->au;
  const float gain2 = (float)kH / kNb;
  double energy = 0;
  int cnt = 0;
  for (int k = 0; k <= kLen3 / 2; k++) {
    a->t_spec[k] = Cmul(a->click[k], r->h_spec[k]);
    energy += (k == 0 || k == kLen3 / 2 ? 1.0 : 2.0) *
              (a->t_spec[k].re * a->t_spec[k].re +
               a->t_spec[k].im * a->t_spec[k].im) /
              kLen3;
  }
  if (which) {
    for (int k = 0; k < kNb; k++) cnt += which[k];
    energy *= 1 - cnt * kSlot;
  }
  Rfft(&r->rlow, e, a->e_spec);
  memset(a->k_spec, 0, sizeof(Cpx) * (kLen3 / 2 + 1));
  const float lim =
      0.5f +
      6 * lim0 / (float)(3 * energy); /* 3 E: as counted over all samples */
  for (int round = 0; round < kRounds; round++) {
    for (int k = 0; k <= kLen3 / 2; k++) {
      a->v_spec[k] = Csub(a->e_spec[k], Cmul(a->k_spec[k], a->t_spec[k]));
    }
    if (which) { /* take out what lies in those slots */
      float v[kWin][kNb];
      Irfft(&r->rlow, a->v_spec, a->t);
      Back(m, a->t, which, v);
      for (int t = 0; t < kWin; t++)
        for (int k = 0; k < kNb; k++) v[t][k] /= h2[k] * gain2;
      Model(m, v, a->t);
      Rfft(&r->rlow, a->t, r->sp);
      for (int k = 0; k <= kLen3 / 2; k++)
        a->v_spec[k] = Csub(a->v_spec[k], r->sp[k]);
    }
    for (int k = 0; k <= kLen3 / 2; k++) {
      Cpx c = {a->t_spec[k].re / (float)energy,
               -a->t_spec[k].im / (float)energy};
      a->v_spec[k] = Cmul(a->v_spec[k], c);
    }
    Irfft(&r->rlow, a->v_spec, a->c); /* 1 where there is a click */
    float top = 0;
    for (int i = 0; i < kLen3; i++) {
      if (i < kLo3 || i >= kHi3 || a->n0[i] < 0.05f)
        a->c[i] = 0; /* so little noise makes no clicks */
      else if (fabsf(a->c[i]) > top)
        top = fabsf(a->c[i]);
    }
    float need = 0.5f * top > lim ? 0.5f * top : lim;
    int found = 0;
    for (int i = kLo3; i < kHi3; i++) {
      float c = fabsf(a->c[i]);
      if (c <= need) continue;
      int ok = 1;
      for (int j = i - 8; j <= i + 8; j++)
        if (fabsf(a->c[j]) > c) {
          ok = 0;
          break;
        }
      if (ok) { /* where between the samples */
        const float p = fabsf(a->c[i - 1]), d = fabsf(a->c[i + 1]),
                    sg = a->c[i] > 0 ? 1.0f : -1.0f;
        float f = 0.5f * (p - d) / (p - 2 * c + d - 1e-12f * c);
        f = f > 0.5f ? 0.5f : f < -0.5f ? -0.5f : f;
        const double w = -2 * M_PI * ((double)i + f) /
                         kLen3; /* its spectrum, exactly there */
        float ur[8], ui[8];     /* eight turning side by side */
        for (int j = 0; j < 8; j++) {
          ur[j] = sg * (float)cos(w * j);
          ui[j] = sg * (float)sin(w * j);
        }
        const float wr = (float)cos(8 * w), wi = (float)sin(8 * w);
        for (int k = 0; k < kLen3 / 2; k += 8)
          for (int j = 0; j < 8; j++) {
            a->k_spec[k + j].re += ur[j];
            a->k_spec[k + j].im += ui[j];
            const float t = ur[j] * wr - ui[j] * wi;
            ui[j] = ur[j] * wi + ui[j] * wr;
            ur[j] = t;
          }
        a->k_spec[kLen3 / 2].re += ur[0];
        a->k_spec[kLen3 / 2].im += ui[0];
        found = 1;
      }
    }
    if (!found) break;
  }
  for (int k = 0; k <= kLen3 / 2; k++)
    a->v_spec[k] = Cmul(a->k_spec[k], a->t_spec[k]);
  Irfft(&r->rlow, a->v_spec, a->k);
  for (int k = 0; k <= kLen3 / 2; k++)
    a->v_spec[k] = Cmul(a->k_spec[k], Cmul(a->clickab[k], r->h_spec[k]));
  Irfft(&r->rlow, a->v_spec, a->kb);
}

/* What each sample is worth once the clicks are out: one over its noise. Not
 * all of a click's own noise is gone then. */
static void Worth(Audio* a) {
  for (int i = 0; i < kLen3; i++) a->t[i] = a->b0[i] - a->kb[i];
  NoiseAt(a->t, 1, kLen3, kQuiet3, a->w);
  for (int i = 0; i < kLen3; i++)
    a->w[i] = i < kLo3 || i >= kHi3 ? 0 : 1 / (a->w[i] + a->n0[i] + kFloor);
}

/* The values of one window, into x, snr and, for the pilots, the correction v
 * that is left. Returns the pilots' own reading in heard. */
static void SolveAudio(Escher* m, const float* h2, float v[kWin][kNb],
                       float heard[kWin][kNb]) {
  Receiver* r = m->rx;
  Audio* a = &r->au;
  const float gain2 = (float)kH / kNb;
  static float pil[kWin][kNb], x[kWin][kNb], g[kWin][kNb], d[kWin][kNb],
      q[kWin][kNb], s[kWin][kNb], diag[kWin][kNb];
  uint8_t all[kNb];
  memset(all, 1, sizeof all);
  memset(pil, 0, sizeof pil);
  for (int t = 0; t < kWin; t++)
    for (int k = 0; k < kNb; k++) {
      x[t][k] = r->fre[k] ? r->x[t][k] : 0;
      if (r->pilot[k]) pil[t][k] = r->x[t][k];
    }
  NoiseAt(a->b0, 1, kLen3, kQuiet3, a->n0);
  memcpy(a->t, a->n0, sizeof(float) * kLen3);
  const float lim0 = Median(a->t, kLen3);

  /* To see whether the pilots are really there: nothing assumed about them. */
  Unclick(m, a->p0, r->both, h2, lim0);
  Worth(a);
  float top = 0;
  for (int i = kLo3; i < kHi3; i++)
    if (a->w[i] > top) top = a->w[i];
  for (int i = 0; i < kLen3; i++)
    a->e[i] = (a->p0[i] - a->k[i]) * a->w[i] / top;
  Back(m, a->e, r->pilot, heard);

  Model(m, pil, a->ours_p);
  const int steps = r->solved ? 3 : 6;
  for (int pass = 0; pass < 3;
       pass++) { /* at first the voice is not known yet */
    if (pass) Model(m, x, a->c);
    for (int i = 0; i < kLen3; i++)
      a->e[i] = i < kLo3 || i >= kHi3
                    ? 0
                    : a->p0[i] - a->ours_p[i] - (pass ? a->c[i] : 0);
    Unclick(m, a->e, pass ? NULL : r->fre, h2, lim0);
    Worth(a);
    float wf[kWin + 1] = {0};
    for (int i = kLo3; i < kHi3; i++) wf[i / kH3] += a->w[i];
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++) {
        r->snr[t][k] = gain2 * (wf[t] + wf[t + 1]) / (2 * kH3) * h2[k];
        diag[t][k] = r->fre[k] ? 1 / (1 / r->prior[k] + r->snr[t][k]) : 0;
      }
    /* least squares by conjugate gradients */
    Model(m, x, a->c);
    for (int i = 0; i < kLen3; i++)
      a->e[i] = a->w[i] * (a->p0[i] - a->k[i] - a->ours_p[i] - a->c[i]);
    Back(m, a->e, r->fre, g);
    double rs = 0;
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++) {
        g[t][k] -= r->fre[k] ? x[t][k] / r->prior[k] : 0;
        d[t][k] = s[t][k] = diag[t][k] * g[t][k];
        rs += (double)g[t][k] * s[t][k];
      }
    for (int it = 0; it < steps; it++) {
      Model(m, d, a->c);
      for (int i = 0; i < kLen3; i++) a->e[i] = a->w[i] * a->c[i];
      Back(m, a->e, r->fre, q);
      double dq = 1e-30, old = rs + 1e-30;
      for (int t = 0; t < kWin; t++)
        for (int k = 0; k < kNb; k++)
          if (r->fre[k]) {
            q[t][k] += d[t][k] / r->prior[k];
            dq += (double)d[t][k] * q[t][k];
          }
      float al = (float)(rs / dq);
      rs = 0;
      for (int t = 0; t < kWin; t++)
        for (int k = 0; k < kNb; k++) {
          x[t][k] += al * d[t][k];
          g[t][k] -= al * q[t][k];
          s[t][k] = diag[t][k] * g[t][k];
          rs += (double)g[t][k] * s[t][k];
        }
      float be = (float)(rs / old);
      for (int t = 0; t < kWin; t++)
        for (int k = 0; k < kNb; k++) d[t][k] = s[t][k] + be * d[t][k];
    }
  }
  Model(m, x, a->c);
  for (int i = 0; i < kLen3; i++)
    a->e[i] = a->w[i] * (a->p0[i] - a->k[i] - a->ours_p[i] - a->c[i]);
  Back(m, a->e, all, v);
  /* What is left in the empty slots tells how noisy it really is. */
  float o[kWin + 1] = {0};
  double sw = 0;
  for (int t = 1; t < kWin - 1; t++) {
    int n = 0;
    for (int k = 0; k < kNb; k++)
      if (!r->both[k]) {
        float u = r->snr[t][k];
        o[t] += v[t][k] * v[t][k] / (u > 1e-3f ? u : 1e-3f);
        n++;
      }
    o[t] /= (float)n;
  }
  for (int t = 0; t < kWin; t++) {
    float u = t > 0 && t < kWin - 1 ? (o[t - 1] + o[t] + o[t + 1]) / 3 : 1;
    a->extra[t] = u > 1 ? u : 1;
  }
  for (int t = 0; t < kWin; t++)
    for (int k = 0; k < kNb; k++) r->x[t][k] = x[t][k] + pil[t][k];
  for (int i = kLo3; i < kHi3; i++) sw += a->w[i];
  r->cn0 = 10 * log10f((float)(sw / (kHi3 - kLo3)) * kFs + 1e-9f);
}

/* The values' shapes at every third sample, through the audio path.
 * Each value keeps to its own narrow band, so the path does to it what it does
 * at that one frequency: a gain and a turn of phase, one complex number a
 * value. Against filtering the whole signal this is off by -38 dB on average
 * with the path at the limits allowed, and by nothing with a flat path.
 *
 * A frame of values with these numbers makes the phase
 *     p[n] = win[n] Re sum_k x[k] g[k] exp(j 2 pi (K + 1/2)(n + 120 + 1/6) /
 * 480),   K = kKlow + k, which is a cosine and a sine transform of 240 points
 * (DCT-IV), each by way of a complex FFT of 120. The 1/6 (the shapes are
 * sampled between our samples) is a turn of phase per value and is kept in g.
 */
static void Dct4(const Receiver* r, const float* a, float* d) {
  Cpx t[kH3 / 2], y[kH3 / 2];
  for (int n = 0; n < kH3 / 2; n++) {
    const Cpx c = {a[2 * n], a[kH3 - 1 - 2 * n]};
    t[n] = Cmul(c, r->pre4[n]);
  }
  Fft(&r->f120, t, y, 0);
  for (int k = 0; k < kH3 / 2; k++) {
    const Cpx c = Cmul(y[k], r->post4[k]);
    d[2 * k] = c.re;
    d[kH3 - 1 - 2 * k] = -c.im;
  }
}

static void Fold(Receiver* r, float* h2) {
  for (int k = 0; k < kNb; k++) {
    double a = 0, b = 0;
    for (int i = 0; i < kNshape; i++) {
      a += r->path[i] * r->shape[i][r->bin[k]].re;
      b += r->path[i] * r->shape[i][r->bin[k]].im;
    }
    const float amp = (float)exp(a);
    const Cpx g = {amp * (float)cos(b), amp * (float)sin(b)};
    r->g_f[k] = Cmul(g, r->g1[k]);
    r->g_g[k].re = -r->g_f[k].im;
    r->g_g[k].im = r->g_f[k].re;
    h2[k] = amp * amp;
  }
}

/* The phase that frames of values make, at every third sample, and the way
 * back. */
static void Synth3(const Receiver* r, const Cpx* g, float x[kWin][kNb],
                   float* p) {
  enum { kM = kH3, kHalf = kH3 / 2 };
  float a[kM], b[kM], d[kM], e[kM];
  memset(p, 0, sizeof(float) * kLen3);
  memset(a, 0, sizeof a);
  memset(b, 0, sizeof b);
  for (int t = 0; t < kWin; t++) {
    int any = 0;
    for (int k = 0; k < kNb; k++) {
      const float c = x[t][k];
      any |= c != 0;
      a[kKlow + k] = c * g[k].re;
      b[kM - 1 - kKlow - k] = c * g[k].im;
    }
    if (!any) continue;
    Dct4(r, a, d);
    Dct4(r, b, e);
    for (int i = 1; i < kM; i += 2) e[i] = -e[i];
    float* q = p + t * kH3;
    const float* w = r->win3;
    for (int i = 0; i < kHalf; i++)
      q[i] += w[i] * (d[kHalf + i] - e[kHalf + i]);
    for (int i = 0; i < kM; i++)
      q[kHalf + i] -= w[kHalf + i] * (d[kM - 1 - i] + e[kM - 1 - i]);
    for (int i = 0; i < kHalf; i++)
      q[kHalf + kM + i] += w[kHalf + kM + i] * (e[i] - d[i]);
  }
}
static void Analyse3(const Receiver* r, const Cpx* g, const float* p,
                     const uint8_t* which, float v[kWin][kNb]) {
  enum { kM = kH3, kHalf = kH3 / 2 };
  float fc[kM], fs[kM], c[kM], s[kM];
  for (int t = 0; t < kWin; t++) {
    const float *q = p + t * kH3, *w = r->win3;
    /* the sine's fold is written back to front, which the transform wants */
    for (int i = 0; i < kHalf; i++) {
      const float u = w[i] * q[i], z = w[kHalf + kM + i] * q[kHalf + kM + i];
      fc[kHalf + i] = u;
      fs[kHalf - 1 - i] = u;
      fc[i] = -z;
      fs[kM - 1 - i] = -z;
    }
    for (int i = 0; i < kM; i++) {
      const float u = w[kHalf + i] * q[kHalf + i];
      fc[kM - 1 - i] -= u;
      fs[i] += u;
    }
    Dct4(r, fc, c);
    Dct4(r, fs, s);
    for (int k = 0; k < kNb; k++) {
      const int K = kKlow + k;
      v[t][k] =
          which[k] ? g[k].re * c[K] - g[k].im * (K & 1 ? -s[K] : s[K]) : 0;
    }
  }
}

/* From every third sample to all of them, kLo..kHi, and what goes with it the
 * other way: low-pass, every third sample, times 3. */
static void Up3(const Receiver* r, const float* p, float* out) {
  for (int i = kLo; i < kHi; i++) {
    const float *q = p + i / 3 - 4, *w = r->up[i % 3];
    float a = 0;
    for (int u = 0; u < 10; u++) a += w[u] * q[u];
    out[i] = a;
  }
}
static void Down3(const Receiver* r, const float* in, float* out) {
  memset(out, 0, sizeof(float) * kLen3);
  for (int j = kUpn / 6 + 1; j < kLen3 - kUpn / 6 - 1; j++)
    out[j] = Dot(r->down, in + 3 * j - kUpn / 2, kUpn);
}

/* One step for the values of a window of I/Q, by least squares, from what is
 * left (r3: at every third sample). All values together, with conjugate
 * gradients: in a fade the signal's strength changes within a frame, and then
 * every value leaks into its neighbours. Each on its own, they would not
 * settle on a strong signal. */
static void Improve(Escher* m, float s2, float mu, const float* r3) {
  Receiver* r = m->rx;
  static float g[kWin][kNb], d[kWin][kNb], q[kWin][kNb], s[kWin][kNb],
      diag[kWin][kNb], dx[kWin][kNb], w3[kLen3], p3[kLen3];
  const float gain = (float)sqrt((double)kH / kNb);
  double rs = 0;
  memset(dx, 0, sizeof dx);
  /* The weights are needed only roughly: the phase reaches little above 2 kHz
   * and the carrier changes slowly, so a third of the rate will do. */
  for (int j = 0; j < kLen3; j++) {
    float a = 0;
    for (int i = 3 * j - 1; i <= 3 * j + 1; i++) {
      if (i < kLo || i >= kHi || r->bad[i]) continue;
      Cpx c = r->g[i];
      a += (c.re * c.re + c.im * c.im) * 2 / s2;
    }
    w3[j] = a * gain *
            gain; /* a third of the sum, times 3 for the samples left out */
  }
  Analyse3(r, r->g_f, r3, r->fre, g);
  for (int t = 0; t < kWin; t++)
    for (int k = 0; k < kNb; k++) {
      diag[t][k] = r->fre[k] ? 1 / (1 / r->prior[k] + r->snr[t][k]) : 0;
      g[t][k] = r->fre[k] ? gain * g[t][k] - r->x[t][k] / r->prior[k] : 0;
      d[t][k] = s[t][k] = diag[t][k] * g[t][k];
      rs += (double)g[t][k] * s[t][k];
    }
  const double enough = 0.03 * rs;
  for (int i = 0; i < kJoint && rs > enough; i++) {
    Synth3(r, r->g_f, d, p3);
    for (int j = 0; j < kLen3; j++) p3[j] *= w3[j];
    Analyse3(r, r->g_f, p3, r->fre, q);
    double dq = 1e-30, old = rs + 1e-30;
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++)
        if (r->fre[k]) {
          q[t][k] += d[t][k] / r->prior[k];
          dq += (double)d[t][k] * q[t][k];
        }
    float al = (float)(rs / dq);
    rs = 0;
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++)
        if (r->fre[k]) {
          dx[t][k] += al * d[t][k];
          g[t][k] -= al * q[t][k];
          s[t][k] = diag[t][k] * g[t][k];
          rs += (double)g[t][k] * s[t][k];
        }
    float be = (float)(rs / old);
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++)
        if (r->fre[k]) d[t][k] = s[t][k] + be * d[t][k];
  }
  for (int t = 0; t < kWin; t++)
    for (int k = 0; k < kNb; k++)
      if (r->fre[k]) r->x[t][k] += mu * dx[t][k];
}

/* Solves one window. Returns 2: frames received (in x and snr), 1: the signal
 * is there but too weak, frames skipped, 0: nothing, start again. */
static int Track(Escher* m) {
  Receiver* r = m->rx;
  static const float hzs = (float)(2 * M_PI / kFs);
  const float gain =
      (float)sqrt((double)kH / kNb); /* values to radians, 1 rad rms */
  float s2, h2[kNb], v[kWin][kNb], dv[kWin][kNb], off[kWin][kNb], wt[kWin][kNb];
  Cpx ed[kNcar], gd[kNcar];
  static float coef_re[kNbank][kNcar], coef_im[kNbank][kNcar];
  float* x0 = &r->x[0][0];

again:
  Window(r, &s2);
  if (!r->solved)
    memset(r->x, 0, sizeof r->x);
  else {
    memmove(x0, x0 + kStep * kNb, sizeof(float) * (kWin - kStep) * kNb);
    memset(x0 + (kWin - kStep) * kNb, 0, sizeof(float) * kStep * kNb);
  }
  for (int t = 0; t < kWin; t++)
    for (int i = 0; i < kNp; i++)
      r->x[t][kPb[i]] = m->pil[(r->fr + t) % kSup][i];
  static float p3[kLen3], r3[kLen3];
  if (r->audio) {
    for (int k = 0; k <= kLen3 / 2; k++) { /* for the clicks, which are wide */
      float a = 0, b = 0;
      for (int i = 0; i < kNshape; i++) {
        a += (float)r->path[i] * r->shape[i][k].re;
        b += (float)r->path[i] * r->shape[i][k].im;
      }
      a = expf(a);
      r->h_spec[k].re = a * cosf(b);
      r->h_spec[k].im = a * sinf(b);
    }
  }
  Fold(r, h2);

  static float heard[kWin][kNb];
  int iters = r->audio ? 0 : r->solved ? kPasses : 14;
  if (r->audio) {
    SolveAudio(m, h2, v, heard);
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++) v[t][k] /= gain;
  }
  for (int it = 0; it < iters; it++) {
    Synth3(r, r->g_f, r->x, p3);
    Up3(r, p3, r->ph);
    static float sn[kLen], cs[kLen];
    for (int i = kLo; i < kHi; i++) r->ph[i] *= gain;
    SincosAll(r->ph + kLo, kHi - kLo, sn + kLo, cs + kLo);
    for (int i = kLo; i < kHi; i++) {
      Cpx c = {cs[i], sn[i]}, cc = {c.re, -c.im};
      if (it && r->bad[i])
        r->z[i] = Cmul(r->g[i], c); /* what should have been there */
      r->e[i] = Cmul(r->z[i], cc);
    }
    double p = 0;
    for (int j = 0; j < kNcar; j++) {
      Cpx s = {0, 0};
      for (int i = 0; i < kDec; i++) s = Cadd(s, r->e[kLo + j * kDec + i]);
      ed[j].re = s.re / kDec;
      ed[j].im = s.im / kDec;
      p += ed[j].re * ed[j].re + ed[j].im * ed[j].im;
    }
    float nv = s2 / kDec, pw = (float)(p / kNcar) - nv;
    if (pw < 0.05f * nv) pw = 0.05f * nv;
    /* The carrier, by the smoother that explains it best. */
    double best = 0;
    int bb = 0;
    float er[kNcar], ei[kNcar];
    for (int j = 0; j < kNcar; j++) {
      er[j] = ed[j].re;
      ei[j] = ed[j].im;
    }
    for (int b = 0; b < kNbank; b++) {
      double ll = 0;
      for (int i = 0; i < r->rank[b]; i++) {
        const float* u = r->bu[b] + i * kNcar;
        float a = r->bw[b][i] * pw, lam = a + nv, cr = Dot(u, er, kNcar),
              ci = Dot(u, ei, kNcar);
        ll -= (double)(cr * cr + ci * ci) * (1.0 / lam - 1.0 / nv) +
              log(lam / nv);
        coef_re[b][i] = cr * a / lam;
        coef_im[b][i] = ci * a / lam;
      }
      if (b && ll <= best) continue;
      best = ll;
      bb = b;
    }
    float gr[kNcar] = {0}, gi[kNcar] = {0};
    for (int i = 0; i < r->rank[bb]; i++) {
      const float *u = r->bu[bb] + i * kNcar, cr = coef_re[bb][i],
                  ci = coef_im[bb][i];
      for (int j = 0; j < kNcar; j++) {
        gr[j] += cr * u[j];
        gi[j] += ci * u[j];
      }
    }
    for (int j = 0; j < kNcar; j++) {
      gd[j].re = gr[j];
      gd[j].im = gi[j];
    }
    float scale =
        it == 0 && !r->solved
            ? 1.6487213f
            : 1.0f; /* the modulation takes part of the carrier away */
    for (int i = 0; i < kHi - kLo; i++) {
      float a = ((float)i + 0.5f) / kDec - 0.5f;
      int j = a < 0 ? 0 : (int)a;
      if (j > kNcar - 2) j = kNcar - 2;
      a = a < 0 ? 0 : a - (float)j > 1 ? 1 : a - (float)j;
      r->g[kLo + i].re = scale * (gd[j].re + a * (gd[j + 1].re - gd[j].re));
      r->g[kLo + i].im = scale * (gd[j].im + a * (gd[j + 1].im - gd[j].im));
    }
    float wf[kWin + 1] = {0};
    memset(r->r, 0, sizeof(float) * kLen);
    for (int i = kLo; i < kHi; i++) {
      if (r->bad[i]) continue;
      Cpx g = r->g[i], e = r->e[i];
      wf[i / kH] += (g.re * g.re + g.im * g.im) * 2 / s2;
      r->r[i] = (g.re * e.im - g.im * e.re) * 2 / s2;
    }
    Down3(r, r->r, r3);
    if (it == iters - 1)
      Analyse3(r, r->g_f, r3, r->both,
               v); /* what is left for the pilots, further down */
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++)
        r->snr[t][k] = gain * gain * (wf[t] + wf[t + 1]) / (2 * kH) * h2[k];
    Improve(m, s2, it < iters - 3 ? 0.6f : 1.0f, r3);
  }
  int n0 = r->solved ? kWin - 1 - kStep : 1,
      n1 = kWin - 1; /* frames that are new here */
  double slope = 0;
  if (!r->audio) {
    double pg = 0;
    for (int j = 0; j < kNcar; j++)
      pg += gd[j].re * gd[j].re + gd[j].im * gd[j].im;
    /* The fit takes some noise for signal: 700 Hz of it, measured from 27
     * to 37 dB-Hz, steady and fading. Nothing below 20 dB-Hz is shown. */
    float s = (float)(pg / kNcar) / s2 * kFs - 700;
    r->cn0 = 10 * log10f(s > 100 ? s : 100);
    /* Tuning error: over 40 ms for precision, over 5 ms to know which turn. */
    slope = Turning(gd, 40);
    slope += 25.0 * rint((Turning(gd, 5) - slope) / 25.0);
  }

  /* Are the pilots there? Asked without using the solution. */
  float c = 0, vv = 0;
  if (r->audio) {
    for (int t = n0; t < n1; t++)
      for (int i = 0; i < kNp; i++) {
        float a = heard[t][kPb[i]];
        c += a * r->x[t][kPb[i]];
        vv += a * a;
      }
  } else {
    /* The carrier as it is below 30 Hz, from averages over 1 ms with lines
     * between them; the phase around it, against the pilots. */
    enum { kNav = kLen / kDec, kNlp = 37 };
    static Cpx c1[kNav + kNlp], c2[kNav + 1];
    double pz = 0;
    memset(c1, 0, sizeof c1);
    for (int j = kLo / kDec; j < kHi / kDec; j++) {
      Cpx a = {0, 0};
      for (int i = j * kDec; i < (j + 1) * kDec; i++) {
        float b = -hzs * (float)(slope * i);
        Cpx w = {cosf(b), sinf(b)};
        r->w3[i] = Cmul(r->z[i], w);
        a = Cadd(a, r->w3[i]);
        pz += r->z[i].re * r->z[i].re + r->z[i].im * r->z[i].im;
      }
      c1[j + kNlp / 2].re = a.re / kDec;
      c1[j + kNlp / 2].im = a.im / kDec;
    }
    for (int j = 0; j < kNav; j++) {
      Cpx a = {0, 0};
      for (int i = 0; i < kNlp; i++) {
        a.re += r->lp30[i] * c1[j + i].re;
        a.im += r->lp30[i] * c1[j + i].im;
      }
      c2[j] = a;
    }
    c2[kNav] = c2[kNav - 1];
    float k = 1.0f / ((float)(pz / kLen) + 1e-30f);
    memset(r->tmp, 0, sizeof(float) * kLen);
    for (int i = kLo; i < kHi; i++) {
      float a = ((float)i + 0.5f) / kDec - 0.5f;
      int j = (int)a;
      a -= (float)j;
      Cpx g = {c2[j].re + a * (c2[j + 1].re - c2[j].re),
               c2[j].im + a * (c2[j + 1].im - c2[j].im)};
      r->tmp[i] = k * (r->w3[i].im * g.re - r->w3[i].re * g.im);
    }
    Down3(r, r->tmp, r3);
    Analyse3(r, r->g1, r3, r->pilot, dv);
    for (int t = n0; t < n1; t++)
      for (int i = 0; i < kNp; i++) {
        float a = dv[t][kPb[i]];
        c += a * r->x[t][kPb[i]];
        vv += a * a;
      }
  }
  if (r->tries == 0 || !r->first) {
    float k = (float)pow(0.85, kPart);
    r->pc = k * r->pc + c;
    r->pv = k * k * r->pv + vv;
  }
  float pr = r->pc / sqrtf(r->pv + 1e-12f);
  {
    float q = r->solved ? (float)kPart : 1, k = powf(0.5f, q);
    r->quick = k * r->quick + (1 - k) * c / sqrtf(q * vv + 1e-12f);
    r->now = c / sqrtf(vv + 1e-12f);
  }

  /* Timing, shown by the pilots only. */
  static float along[kWin][kNb];
  { /* how fast the phase moves: from the samples either side */
    Synth3(r, r->g_f, r->x, p3);
    r3[0] = r3[kLen3 - 1] = 0;
    for (int j = 1; j < kLen3 - 1; j++) r3[j] = (p3[j + 1] - p3[j - 1]) / 6;
    Analyse3(r, r->g_f, r3, r->pilot, dv);
    for (int t = 0; t < kWin; t++)
      for (int i = 0; i < kNp; i++)
        dv[t][kPb[i]] *= 3 * r->dcorr[kPb[i]] / h2[kPb[i]];
  }
  double num = 0, den = 1e-9;
  for (int t = 0; t < kWin; t++)
    for (int i = 0; i < kNp; i++) {
      int k = kPb[i];
      float sn = r->snr[t][k];
      off[t][k] = gain * v[t][k] / (sn > 1e-3f ? sn : 1e-3f);
      wt[t][k] = sn / (1 + 0.3f * sn);
      if (t < 1 || t >= kWin - 1) continue;
      num += dv[t][k] * off[t][k] * wt[t][k];
      den += dv[t][k] * dv[t][k] * wt[t][k];
    }
  double tau = num / den, rel = den / (den + 10);
  tau = tau > 2 ? 2 : tau < -2 ? -2 : tau;
  if (!r->first &&
      r->quick > 2) { /* the transmitter's audio path, the same way */
    static float v_shape[kNshape][kWin][kNb];
    double keep = pow(++r->seen * kPart > 12 ? 0.97 : 0.85, kPart);
    { /* a path's bends change little from one value to the next */
      Analyse3(r, r->g_f, p3, r->pilot, along);
      for (int s = 0; s < 3; s++)
        for (int t = 0; t < kWin; t++)
          for (int i = 0; i < kNp; i++) {
            int k = kPb[i];
            v_shape[s][t][k] =
                3 * r->shape[s][r->bin[k]].re * along[t][k] / h2[k];
          }
      Synth3(r, r->g_g, r->x, p3);
      Analyse3(r, r->g_f, p3, r->pilot, along);
      for (int s = 3; s < kNshape; s++)
        for (int t = 0; t < kWin; t++)
          for (int i = 0; i < kNp; i++) {
            int k = kPb[i];
            v_shape[s][t][k] =
                3 * r->shape[s][r->bin[k]].im * along[t][k] / h2[k];
          }
    }
    for (int i = 0; i < kNshape; i++) {
      r->pb[i] *= keep;
      for (int j = 0; j < kNshape; j++) {
        double p0 = i == j ? 1 / (r->spread[i] * r->spread[i]) : 0;
        r->p_a[i][j] = p0 + keep * (r->p_a[i][j] - p0);
      }
    }
    for (int t = n0; t < n1; t++)
      for (int q = 0; q < kNp; q++) {
        int k = kPb[q];
        double o = off[t][k] - tau * dv[t][k];
        for (int i = 0; i < kNshape; i++)
          o += (r->path[i] - r->path0[i]) * v_shape[i][t][k];
        for (int i = 0; i < kNshape; i++) {
          r->pb[i] += v_shape[i][t][k] * wt[t][k] * o;
          for (int j = 0; j < kNshape; j++)
            r->p_a[i][j] += v_shape[i][t][k] * wt[t][k] * v_shape[j][t][k];
        }
      }
    Solve(r->p_a, r->pb, r->path);
    for (int i = 0; i < kNshape; i++) {
      double a = 2.5 * r->spread[i];
      r->path[i] = r->path0[i] + (r->path[i] > a    ? a
                                  : r->path[i] < -a ? -a
                                                    : r->path[i]);
    }
  }
  r->t0 -= (r->first ? 0.9 : 1 - pow(0.6, kPart)) * rel * tau;
  if (!r->first) { /* sample clock */
    double k = -0.04 * kPart * kPart * tau * rel / (kStep * kH);
    r->ppm += k;
    r->ppm = r->ppm > 2e-4 ? 2e-4 : r->ppm < -2e-4 ? -2e-4 : r->ppm;
    r->t0 -= k * ((double)r->fr + kWin / 2.0) * kH;
  }
  r->fref += r->pol * (r->first ? 0.6 : 1 - pow(0.6, kPart)) * slope;
  double here = r->t0 + ((double)r->fr + kWin / 2.0) * kH;
  r->fref = FreqAt(r, here);
  r->fat = here;
  r->rate += 0.04 * kPart * kPart * r->pol * slope * kFs / (kStep * kH);
  r->rate = r->rate > 200 ? 200 : r->rate < -200 ? -200 : r->rate;

  if (r->first && r->tries < 3 && pr >= 4.0f) {
    r->tries++;
    r->solved = 0;
    goto again;
  }
  r->low = pr < 3.5f || r->quick < 0.7f ? r->low + 1 : 0;
  int fresh = !r->solved;
  long end = (long)(r->t0 + (double)(r->fr + kWin) * kH * (1 + r->ppm));
  if ((fresh && pr < 4.6f) || r->low * kStep >= 16) {
    r->locked = 0;
    if (!fresh) r->ended = end;
    r->next_search =
        end > r->tried + kEvery * kH ? end : r->tried + kEvery * kH;
    return 0;
  }
  if ((pr < 5.0f || r->quick < 2.0f) &&
      !fresh) { /* fading, or somebody else now? */
    Hit h;
    long at;
    if (Look(r, end, &h, &at)) {
      double d = fmod((h.start - r->t0) * (1 - r->ppm), kPer);
      if (d < 0) d += kPer;
      if ((d < kPer - d ? d : kPer - d) > (r->audio ? 30 : 8) ||
          (!r->audio && fabs(h.freq - FreqAt(r, (double)at)) > 60)) {
        r->tried = end;
        Start(m, end, &h, at);
        return 0;
      }
    }
  }
  r->solved = 1;
  r->first = 0;
  r->fr += kStep;
  return r->low == 0 ? 2 : 1;
}

/* -------------------------------------------------------------- open, push */
static void RxOpen(Escher* m, const float* p, const int32_t* rank) {
  Receiver* r = m->rx = calloc(1, sizeof *r);
  RfftInit(&r->rlen, kLen);
  RfftInit(&r->rper, kPer);
  RfftInit(&r->rlow, kLen3);
  r->low3 = calloc(kLen3, sizeof(float));
  FftInit(&r->f120, kH3 / 2);
  for (int n = 0; n < kH3 / 2; n++) {
    const double u = -M_PI * (4 * n + 1) / (4.0 * kH3), w = -M_PI * n / kH3;
    r->pre4[n].re = (float)cos(u);
    r->pre4[n].im = (float)sin(u);
    r->post4[n].re = (float)cos(w);
    r->post4[n].im = (float)sin(w);
  }
  for (int n = 0; n < 2 * kH3; n++)
    r->win3[n] = (float)(sin(M_PI * (3 * n + 0.5) / (2 * kH)) * sqrt(2.0 / kH));
  for (int k = 0; k < kNb; k++) {
    const double u = -2 * M_PI * (kKlow + k + 0.5) / (3.0 * 2 * kH3);
    r->g1[k].re = (float)cos(u);
    r->g1[k].im = (float)sin(u);
    double w = 2 * M_PI * (kKlow + k + 0.5) * 3 / (2.0 * kH);
    r->dcorr[k] = (float)(w / sin(w));
  }
  { /* 30 Hz low-pass at 1 kHz */
    double h[37], sum = 0;
    for (int i = 0; i < 37; i++) {
      double a = 2 * 30.0 / (kFs / kDec) * (i - 18),
             c = a == 0 ? 1 : sin(M_PI * a) / (M_PI * a);
      h[i] = c * (0.5 - 0.5 * cos(2 * M_PI * (i + 1) / 38));
      sum += h[i];
    }
    for (int i = 0; i < 37; i++) r->lp30[i] = (float)(h[i] / sum);
  }
  { /* a sinc under a Kaiser window, 7.0: images 65 dB down */
    double h[kUpn], sum = 0;
    for (int i = 0; i < kUpn; i++) {
      double x = (i - kUpn / 2) / 3.0, y = 2.0 * i / (kUpn - 1) - 1,
             a = 7.0 * sqrt(1 - y * y), i0 = 1, term = 1;
      for (int j = 1; j < 40; j++) {
        term *= (a / 2 / j) * (a / 2 / j);
        i0 += term;
      }
      h[i] = (x == 0 ? 1 : sin(M_PI * x) / (M_PI * x)) * i0;
      sum += h[i];
    }
    for (int i = 0; i < kUpn; i++) r->down[i] = (float)(3 * h[i] / sum);
    for (int ph = 0; ph < 3; ph++)
      for (int u = 0; u < 10; u++) {
        int j = ph + 26 - 3 * u;
        r->up[ph][u] = j >= 0 && j < kUpn ? r->down[j] : 0;
      }
  }
  FftInit(&r->fnf, kNf);
  FftInit(&r->f480, 480);
  FftInit(&r->fcn, kFcn);
  FftInit(&r->fng, kNg);
  r->fcp = malloc(sizeof(float) * kFcrows * kFcw);
  Cpx** q[5] = {&r->e, &r->z, &r->g, &r->sp,
                &r->h_spec}; /* e: a stretch searched; the others: one window */
  r->w1 = calloc(kNf, sizeof(Cpx));
  r->w2 = calloc(kFcn, sizeof(Cpx));
  r->w3 = calloc(kRxmax, sizeof(Cpx));
  r->w4 = calloc(kRxmax, sizeof(Cpx));
  for (int i = 0; i < 5; i++) *q[i] = calloc(i ? kLen : kRxmax, sizeof(Cpx));
  r->ph = calloc(kLen, sizeof(float));
  r->r = calloc(kLen, sizeof(float));
  r->tmp = calloc(kRxmax, sizeof(float));
  r->pow = calloc(kRxmax, sizeof(float));
  r->bad = calloc(kRxmax + kLen, 1);
  MakeFilter(r, 0, 12, 2401);
  MakeFilter(r, 1, 60, 601);
  for (int w = 0; w < 2; w++) {
    r->filt3[w] = malloc(sizeof(Cpx) * kNg);
    for (int k = 0; k < kNg; k++) {
      const int q = k < kNg / 2 ? k : k - kNg;
      double re = 0, im = 0; /* what a sum of 8 does at this frequency */
      for (int i = 0; i < 8; i++) {
        re += cos(2 * M_PI * q * i / kNf);
        im += sin(2 * M_PI * q * i / kNf);
      }
      const double u = re * re + im * im;
      const Cpx c = {(float)(8 * re / u), (float)(-8 * im / u)};
      r->filt3[w][k] = Cmul(r->filt[w][q < 0 ? kNf + q : q], c);
    }
  }
  free(r->filt[0]);
  free(r->filt[1]);
  r->filt[0] = r->filt[1] = NULL;
  FftFree(&r->fnf); /* the long tables have done their work */
  free(r->w1);
  r->w1 = calloc(kFcn, sizeof(Cpx));
  for (int b = 0; b < kNbank; b++) {
    r->rank[b] = rank[b];
    r->bw[b] = Take(&p, (size_t)rank[b]);
    r->bu[b] = Take(&p, (size_t)rank[b] * kNcar);
  }
  for (int i = 0; i < 480; i++)
    r->hann480[i] = (float)(0.5 - 0.5 * cos(2 * M_PI * i / 479));
  for (int i = 0; i < 1920; i++)
    r->hann1920[i] = (float)(0.5 - 0.5 * cos(2 * M_PI * i / 1919));

  /* one period of the phase the pilots alone make */
  float* pw = calloc(kPer, sizeof(float));
  double ms = 0;
  for (int j = 0; j < kSup; j++)
    for (int i = 0; i < kNp; i++)
      for (int n = 0; n < 2 * kH; n++)
        pw[(j * kH + n) % kPer] += m->pil[j][i] * m->basis[kPb[i] * 2 * kH + n];
  for (int i = 0; i < kPer; i++) ms += pw[i] * pw[i];
  r->pwave_ms = (float)(ms / kPer);
  r->pwave = malloc(sizeof(Cpx) * (kPer / 2 + 1));
  Rfft(&r->rper, pw, r->pwave);
  free(pw);

  /* ways to bend the signal: level, tilt, low-end loss; phase: constant, low
   * end, top end */
  double fp[kNp], ff = 0, a[3] = {0, 0, 0};
  for (int i = 0; i < kNp; i++) {
    double f = fp[i] = (kKlow + kPb[i] + 0.5) * kFs / (2.0 * kH) / 1000;
    ff += f * f;
    a[0] += f;
    a[1] += 1;
    a[2] += f * f * f * f;
  }
  for (int s = 0; s < kNshape; s++)
    r->shape[s] = calloc(kLen / 2 + 1, sizeof(Cpx));
  for (int k = 0; k <= kLen / 2; k++) {
    double f = k * (double)kFs / kLen / 1000;
    f = f < 0.25 ? 0.25 : f > 2.6 ? 2.6 : f;
    r->shape[0][k].re = 1;
    r->shape[1][k].re = (float)log(f);
    r->shape[2][k].re = (float)(1 / (f * f) - 1);
    r->shape[3][k].im = (float)(1 - f * a[0] / ff);
    r->shape[4][k].im = (float)(1 / f - f * a[1] / ff);
    r->shape[5][k].im = (float)(f * f * f - f * a[2] / ff);
  }
  AudioOpen(&r->au, &r->rlen, &r->rper, r->pwave, r->shape);
  r->q = (float)(kNv - kNdata) / kUsed;
  for (int k = 0; k < kNb; k++) {
    r->bin[k] = (int)rint((kKlow + k + 0.5) * (kWin + 1) / 2.0);
    r->prior[k] = r->q;
  }
  for (int i = 0; i < kNp; i++) r->pilot[kPb[i]] = 1;
  for (int i = 0; i < kNv; i++) r->fre[m->vb[i]] = m->used[i];
  for (int i = 0; i < kNdata; i++) {
    r->fre[m->vb[kData[i]]] = 1;
    r->prior[m->vb[kData[i]]] = 1;
  }
  for (int k = 0; k < kNb; k++) r->both[k] = r->pilot[k] || r->fre[k];
  EscherRxReset(m);
}

static void RxClose(Escher* m) {
  Receiver* r = m->rx;
  RfftFree(&r->rlen);
  RfftFree(&r->rper);
  RfftFree(&r->rlow);
  free(r->low3);
  FftFree(&r->f120);
  FftFree(&r->f480);
  FftFree(&r->fcn);
  FftFree(&r->fng);
  AudioClose(&r->au);
  free(r->filt3[0]);
  free(r->filt3[1]);
  for (int i = 0; i < kNshape; i++) free(r->shape[i]);
  free(r->pwave);
  free(r->w1);
  free(r->w2);
  free(r->w3);
  free(r->w4);
  free(r->z);
  free(r->e);
  free(r->g);
  free(r->sp);
  free(r->h_spec);
  free(r->fcp);
  free(r->ph);
  free(r->r);
  free(r->tmp);
  free(r->pow);
  free(r->bad);
  free(r->buf);
  free(r->cln);
  free(r->mk);
  free(r);
}

/* The lock is kept for most of a second after the signal goes, as it may only
 * be fading, but the decoder makes voice-like sounds out of noise. So the sound
 * is turned off once the pilots are gone (a bare carrier has none either) or
 * the values drown in noise, for long enough: a word in a short fade is still
 * worth hearing. A signal that was strong does not need as long, nor does a new
 * lock that may be a mistake. A transmission ends with 300 ms of no sound at
 * all, far below what any microphone gives: pilots that go after that mean that
 * it is over. snr: of the values, mean log10. */
enum {
  kSure = 6
}; /* steps of 2 frames; a step of the tracker counts for kStep / 2 */
enum { kSureStrong = 4 };
enum { kSureNew = 3 };
enum { kSureOver = 2 };
static const float kNothing = 1e-9f; /* mean square */
static void Gate(Receiver* r, int got, float snr, float* out, int n) {
  int gone =
      got != 2 || r->quick < 1.5f || r->now < 0.5f * r->usual || snr < -0.3f;
  int sure = r->proven < 4 ? kSureNew : r->usual > 3.8f ? kSureStrong : kSure;
  float e = 0;
  for (int i = 0; i < n; i++) e += out[i] * out[i];
  if (n && e < kNothing * (float)n)
    r->over = 1;
  else if (!gone && r->gone == 0)
    r->over = 0;
  if (r->over) sure = kSureOver;
  const int u = kStep / 2;
  if (gone)
    r->gone = r->gone + u < kSure ? r->gone + u : kSure;
  else {
    /* a new lock's first look is at half a second, which may be the end of the
     * last transmission */
    if (!r->fresh) r->gone = r->gone > 2 * u ? r->gone - 2 * u : 0;
    r->usual += (1 - powf(0.9f, (float)u)) * (r->now - r->usual);
    r->proven += u;
  }
  r->fresh = 0;
  if (r->gone >= sure && !r->mute) {
    r->mute = 1;
    r->gone = kSure;
  } else if (r->gone <= 2 && !(r->over && gone))
    r->mute = 0;
  const float to = r->mute ? 0 : 1, by = 1.0f / kHop; /* over 10 ms */
  for (int i = 0; i < n; i++) {
    r->vol = r->vol < to ? (r->vol + by < to ? r->vol + by : to)
                         : (r->vol - by > to ? r->vol - by : to);
    out[i] *= r->vol;
  }
}

void EscherRxReset(Escher* m) {
  Receiver* r = m->rx;
  r->base = r->have = r->done = r->upto = 0;
  r->locked = 0;
  r->tried = 0;
  r->ended = -(kSearch[1] + kWin) * kH;
  r->next_search = (kSearch[0] + 1) * kH;
  for (int i = 0; i < kFcrows; i++) r->fcat[i] = -1;
  r->call[0] = r->grid[0] = 0;
  IdReset(&r->id);
  AudioReset(&r->au);
  DecReset(m);
}

static int Receive(Escher* m, const float* in, int n, float* out, int audio) {
  Receiver* r = m->rx;
  int nout = 0, room = ESCHER_RX_MAX_OUT(n) - kStep * kEscherSpeechFrame;
  if (r->audio != audio) {
    r->audio = audio;
    EscherRxReset(m);
  }
  if (r->have + n > r->cap) {
    r->cap = r->have + n + kRxmax;
    r->buf = realloc(r->buf, sizeof(Cpx) * (size_t)r->cap);
    r->cln = realloc(r->cln, sizeof(Cpx) * (size_t)r->cap);
    r->mk = realloc(r->mk, (size_t)r->cap);
  }
  if (audio)
    r->have += AudioFront(&r->au, in, n, r->buf + r->have);
  else {
    memcpy(r->buf + r->have, in, sizeof(Cpx) * (size_t)n);
    r->have += n;
  }
  long now = r->base + r->have;
  for (;;) {
    if (!r->locked) {
      if (r->next_search > now) break;
      Hit h;
      long at, end = r->next_search;
      r->tried = end;
      if (Look(r, end, &h, &at)) {
        Start(m, end, &h, at);
        DecReset(m);
        r->due = -1;
        r->usual = 2;
        r->over = r->proven = 0;
        r->mute = end - r->ended < (kSearch[1] + kWin) * kH;
        r->gone = r->mute ? kSure : 0;
        r->vol = r->mute ? 0 : 1;
      } else
        r->next_search += kEvery * kH;
      continue;
    }
    if (r->t0 + (double)(r->fr + kWin) * kH * (1 + r->ppm) + 20 > (double)now)
      break;
    int heard = !r->first, got = Track(m);
    if (got == 0 && (r->locked || !heard))
      /* locked anew: the sound goes on. A false start: nothing to end */
      continue;
    long f0 = r->fr - kStep + kWin - 1 -
              kStep; /* number of the first frame handed over */
    float sum = 0;
    int said = nout;
    /* After a new lock in the middle of things the frames may overlap the
     * last ones heard, or leave a hole: keep the sound on time. */
    double from = r->t0 + (double)f0 * kH * (1 + r->ppm);
    int late = got && r->due >= 0 ? (int)lrint((r->due - from) / kH) : 0,
        t0 = late > 0 ? (late < kStep ? late : kStep) : 0;
    if (late < -8) late = -8;
    for (; late < 0; late++) {
      float v[kNv] = {0}, csi[kNc];
      for (int i = 0; i < kNc; i++) csi[i] = -2;
      if (nout + kEscherSpeechFrame <= room)
        nout += EscherDecodeFrame(m, v, csi, out + nout);
    }
    if (late < kStep) r->due = from + kStep * kH * (1 + r->ppm);
    float vs[kStep][kNv] = {{0}}, cs[kStep][kNc];
    int nd = 0;
    for (int t = 0; t < kStep; t++) {
      float *v = vs[nd], *csi = cs[nd];
      memset(v, 0, sizeof vs[0]);
      for (int i = 0; i < kNc; i++) csi[i] = -2;
      if (got == 2) {
        const float *x = r->x[kWin - 1 - kStep + t],
                    *s = r->snr[kWin - 1 - kStep + t];
        float b[kNdata], bc[kNdata];
        for (int i = 0; i < kNv; i++) v[i] = x[m->vb[i]];
        for (int i = 0; i < kNc; i++) {
          float a = r->q * 0.5f * (s[m->vb[2 * i]] + s[m->vb[2 * i + 1]]);
          if (audio) a /= r->au.extra[kWin - 1 - kStep + t];
          csi[i] = log10f(a < 1e-2f ? 1e-2f : a > 1e4f ? 1e4f : a);
          sum += csi[i];
        }
        if (m->tap)
          m->tap(m->tap_ctx, r->t0 + (double)(f0 + t) * kH * (1 + r->ppm),
                 f0 + t, v, csi);
        for (int i = 0; i < kNdata; i++) {
          b[i] = v[kData[i]];
          bc[i] = csi[kData[i] / 2];
          v[kData[i]] = 0;
        }
        IdPush(&r->id, f0 + t, b, bc);
      }
      /* too weak, or gone: the decoder is told that it knows nothing */
      if (t >= t0 && nout + (nd + 1) * kEscherSpeechFrame <= room) nd++;
    }
    if (nd) nout += DecodeFrames(m, vs[0], cs[0], nd, out + nout);
    Gate(r, got, sum / (kStep * kNc), out + said, nout - said);
    if (got == 2) r->vsnr = 10 * sum / (kStep * kNc);
    if (r->id.found && r->id.call[0]) {
      memcpy(r->call, r->id.call, sizeof r->call);
      memcpy(r->grid, r->id.grid, sizeof r->grid);
    }
  }
  long keep = now - (kSearch[1] + 8) * kH;
  if (r->locked) {
    long k = (long)(r->t0 + (double)r->fr * kH * (1 + r->ppm)) - 100;
    if (k < keep) keep = k;
  }
  if (keep > r->base) {
    long d = keep - r->base;
    memmove(r->buf, r->buf + d, sizeof(Cpx) * (size_t)(r->have - d));
    memmove(r->cln, r->cln + d, sizeof(Cpx) * (size_t)(r->have - d));
    memmove(r->mk, r->mk + d, (size_t)(r->have - d));
    r->have -= d;
    r->base = keep;
    r->done = r->done > d ? r->done - d : 0;
    r->upto = r->upto > d ? r->upto - d : 0;
  }
  return nout;
}

int EscherRx(Escher* m, const float* iq, int n, float* out) {
  return Receive(m, iq, n, out, 0);
}
int EscherRxAudio(Escher* m, const float* audio, int n, float* out) {
  return Receive(m, audio, n, out, 1);
}

void EscherRxStatus(const Escher* m, EscherStatus* st) {
  const Receiver* r = m->rx;
  memset(st, 0, sizeof *st);
  st->sync = r->locked && !r->first;
  memcpy(st->callsign, r->call, sizeof st->callsign);
  memcpy(st->grid, r->grid, sizeof st->grid);
  if (!st->sync) return;
  st->blanked = (int)(1000 * r->blanked);
  st->cn0_db = r->cn0;
  st->value_snr_db = r->vsnr;
  st->freq_offset = (float)FreqAt(r, (double)(r->base + r->have));
}

void EscherRxTap(Escher* m, EscherTapFn fn, void* ctx) {
  m->tap = fn;
  m->tap_ctx = ctx;
}

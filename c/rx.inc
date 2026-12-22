/* Receiver: finds and follows the signal by itself. Included by escher.c.
 * Search: the left-over carrier gives frequency and drift; the pilots,
 * correlated over about half a second, give frame timing and which way the
 * phase runs. Track: every 60 ms a 480 ms window is solved jointly for the
 * voice values, the carrier (level, phase, fading) and small timing and
 * frequency errors, starting from the previous window's answer. The pilots also
 * show what the transmitter's audio path did (deviation, filtering): that is
 * learned slowly and built into the signal model. */
enum { kWin = 16 }; /* frames in a tracking window */
#ifndef ESCHER_RX_STEP
#define ESCHER_RX_STEP 2 /* frames it advances, and hands over at a time */
#endif
enum { kStep = ESCHER_RX_STEP };
static const double kPart =
    (kStep / 4.0); /* the loops were tuned for steps of 4 frames */
#ifndef ESCHER_RX_PASSES
#define ESCHER_RX_PASSES 4 /* over a window that was nearly solved before */
#endif
enum { kPasses = ESCHER_RX_PASSES };
enum { kJoint = 5 }; /* steps at most, for all values of a window together */
enum { kLen = ((kWin + 1) * kH) };
enum { kLo = kH }; /* samples kLo..kHi of a window are used */
enum { kHi = (kWin * kH) };
enum { kDec = 24 }; /* the carrier is estimated at 1 kHz */
enum { kNcar = ((kWin - 1) * kH / kDec) };
enum { kNshape = 6 };  /* ways an audio path can bend the signal */
enum { kNf = 32768 };  /* for filtering */
enum { kNfs = 13824 }; /* for filter 3, over one window */
enum { kPer = (kSup * kH) };
enum { kFcn = 7680 };   /* carrier search */
enum { kFcnear = 960 }; /* +-3 kHz */
enum { kFcm = 2720 };   /* +-8.5 kHz */
enum { kFcx = 40 };     /* room for drift */
static const float kThreshold = 5.6f;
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

typedef struct Receiver {
  /* tables */
  RfftPlan rlen, rper, rlow;
  float *low3, *basis3; /* a window and the shapes at a third of the rate */
  FftPlan fnf, fnfs, f480, fcn;
  Cpx* filt[4]; /* low-passes: 12, 60, 300 and 30 Hz */
  int flen[4];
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
  Cpx *z, *e, *g, *sp, *sent, *h_spec;
  float *ph, *r, *tmp, *pow;
  uint8_t* bad;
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

/* out = low-pass number f of in, the same length, no delay. Uses w1, w2. */
static void Lowpass(Receiver* r, int f, const Cpx* in, int n, Cpx* out) {
  const FftPlan* t =
      f == 3 ? &r->fnfs : &r->fnf; /* t->n must hold n and the filter */
  memcpy(r->w1, in, sizeof(Cpx) * (size_t)n);
  memset(r->w1 + n, 0, sizeof(Cpx) * (size_t)(t->n - n));
  Fft(t, r->w1, r->w2, 0);
  for (int i = 0; i < t->n; i++) r->w2[i] = Cmul(r->w2[i], r->filt[f][i]);
  Fft(t, r->w2, r->w1, 1);
  memcpy(out, r->w1 + r->flen[f] / 2, sizeof(Cpx) * (size_t)n);
}

static void MakeFilter(Receiver* r, int f, double fc, int n) {
  const FftPlan* t = f == 3 ? &r->fnfs : &r->fnf;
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
      const int by = pass ? 3 : 1,
                c = l /
                    by; /* averages change slowly: every third tells enough */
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

/* The phase that frames of values make, as a spectrum, and the way back. The
 * values reach little above 2 kHz, so a third of the sampling rate is enough.
 */
enum { kLen3 = kLen / 3, kH3 = kH / 3 };
static void Synth(const Escher* m, float x[kWin][kNb], Cpx* x_spec) {
  const Receiver* r = m->rx;
  float* p = r->low3;
  memset(p, 0, sizeof(float) * kLen3);
  for (int t = 0; t < kWin; t++)
    for (int k = 0; k < kNb; k++) {
      float c = 3 * x[t][k], *q = p + t * kH3;
      const float* b = r->basis3 + k * 2 * kH3;
      if (c != 0)
        for (int n = 0; n < 2 * kH3; n++) q[n] += c * b[n];
    }
  Rfft(&r->rlow, p, x_spec);
  memset(x_spec + kLen3 / 2, 0, sizeof(Cpx) * (kLen / 2 + 1 - kLen3 / 2));
}

static void Analyse(const Escher* m, const Cpx* X, const uint8_t* which,
                    float v[kWin][kNb]) {
  const Receiver* r = m->rx;
  Irfft(&r->rlow, X, r->low3);
  for (int t = 0; t < kWin; t++)
    for (int k = 0; k < kNb; k++)
      v[t][k] = which[k]
                    ? Dot(r->basis3 + k * 2 * kH3, r->low3 + t * kH3, 2 * kH3)
                    : 0;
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
/* Frequency in the middle of y and drift, from the carrier that is left. */
static void FindCarrier(Receiver* r, const Cpx* y, int n, int m, float* freq,
                        float* rate) {
  enum { kW = 2 * (kFcm + kFcx) + 1, kM = 2 * kFcm + 1 };
  int nf = (n - 1920) / 480 + 1;
  float *power = malloc(sizeof(float) * (size_t)(nf * kW)), s[kM], c[kM];
  double cum[kM + 1];
  for (int j = 0; j < nf; j++) {
    memset(r->w1, 0, sizeof(Cpx) * kFcn);
    for (int i = 0; i < 1920; i++) {
      r->w1[i].re = y[j * 480 + i].re * r->hann1920[i];
      r->w1[i].im = y[j * 480 + i].im * r->hann1920[i];
    }
    Fft(&r->fcn, r->w1, r->w2, 0);
    for (int i = 0; i < kW; i++) {
      Cpx v = r->w2[(i - kFcm - kFcx + kFcn) % kFcn];
      power[j * kW + i] = v.re * v.re + v.im * v.im;
    }
  }
  const float df = (float)kFs / kFcn;
  float best = -1;
  for (int d = -8; d <= 8; d++) {
    memset(c, 0, sizeof c);
    for (int j = 0; j < nf; j++) {
      const float* p =
          power + j * kW + kFcx +
          (int)lrint(d * 15.0 * ((j - (nf - 1) / 2.0) * 480 / kFs) / df);
      for (int i = 0; i < kM; i++) c[i] += p[i];
    }
    cum[0] = 0;
    for (int i = 0; i < kM; i++) {
      s[i] = 0;
      for (int k = i < 2 ? 0 : i - 2; k <= i + 2 && k < kM; k++)
        s[i] += c[k] / 5;
      cum[i + 1] = cum[i] + s[i];
    }
    int top = 0;
    float tv = -1;
    for (int i = kFcm - m; i <= kFcm + m;
         i++) { /* it must stand out of its surroundings */
      int lo = i < 64 ? 0 : i - 64, hi = i + 65 > kM ? kM : i + 65;
      float v =
          s[i] * sqrtf(s[i] / (float)((cum[hi] - cum[lo]) / (hi - lo) + 1e-30));
      if (v > tv) {
        tv = v;
        top = i;
      }
    }
    if (s[top] > best) {
      best = s[top];
      *freq = (float)(top - kFcm) * df;
      *rate = (float)d * 15.0f;
    }
  }
  free(power);
}

static Hit PilotsAt(Receiver* r, const Cpx* y, int n, float f0, float rate) {
  Cpx *z = r->w3, *g = r->w4;
  Hit best = {-1, 0, rate, 0, 1};
  for (int i = 0; i < n; i++) {
    double t = (i - n / 2.0) / kFs, a = -2 * M_PI * (f0 * t + rate * t * t / 2);
    Cpx w = {(float)cos(a), (float)sin(a)};
    z[i] = Cmul(y[i], w);
  }
  for (int way = 0; way < 2; way++) { /* steady and fading carriers */
    static float acc[kPer], c[kPer], s2[kPer];
    Cpx c_spec[kPer / 2 + 1];
    Lowpass(r, way, z, n, g);
    Cpx* s = r->sp; /* scratch, kRxmax long */
    for (int i = 0; i < n; i++) {
      s[i].re = z[i].im * g[i].re - z[i].re * g[i].im;
      s[i].im = 0;
    }
    Lowpass(r, 2, s, n, g);
    double e = 0;
    for (int i = 0; i < n; i++) {
      s[i].re -= g[i].re;
      e += (double)s[i].re * s[i].re;
    }
    float k = 1.0f / ((float)sqrt(e / n) + 1e-30f);
    memset(acc, 0, sizeof acc);
    for (int i = 0; i < n; i++) acc[i % kPer] += s[i].re * k;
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
static Hit Acquire(Receiver* r, const Cpx* y, int n) {
  float f[2] = {0, 0}, d[2] = {0, 0};
  FindCarrier(r, y, n, kFcnear, &f[0], &d[0]);
  FindCarrier(r, y, n, kFcm, &f[1], &d[1]);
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
      *h = Acquire(r, y, (int)n);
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
    Interpolate(r->buf + s0, n, a - (double)s0, step, kHi - kLo, r->z + kLo);
    if (r->first) q->level = Loudness(q, r->z + kLo, kHi - kLo);
    float g = (float)r->pol / q->level;
    memset(q->p0, 0, sizeof(float) * kLen);
    memset(q->b0, 0, sizeof(float) * kLen);
    for (int i = kLo; i < kHi; i++) {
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
static void Solve(double A[kNshape][kNshape], const double* b, double* x) {
  double chol[kNshape][kNshape] = {{0}}, y[kNshape];
  for (int i = 0; i < kNshape; i++) {
    for (int j = 0; j <= i; j++) {
      double s = A[i][j];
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

/* How the pilots would move with a small change of the signal, whose spectrum
 * is in sp. */
static void PilotsAlong(Escher* m, const float* h2, float out[kWin][kNb]) {
  Receiver* r = m->rx;
  for (int k = 0; k <= kLen / 2; k++) {
    Cpx c = {r->h_spec[k].re, -r->h_spec[k].im};
    r->sp[k] = Cmul(r->sp[k], c);
  }
  Analyse(m, r->sp, r->pilot, out);
  for (int t = 0; t < kWin; t++)
    for (int i = 0; i < kNp; i++) out[t][kPb[i]] /= h2[kPb[i]];
}

/* ----------------------------------------------- one window of radio audio */
/* Phase that the values make behind the path, and the way back. */
static void Model(Escher* m, float x[kWin][kNb], float* p) {
  Receiver* r = m->rx;
  const float gain = (float)sqrt((double)kH / kNb);
  Synth(m, x, r->sp);
  for (int k = 0; k <= kLen / 2; k++) {
    Cpx v = Cmul(r->sp[k], r->h_spec[k]);
    r->sp[k].re = gain * v.re;
    r->sp[k].im = gain * v.im;
  }
  Irfft(&r->rlen, r->sp, p);
}
static void Back(Escher* m, const float* p, const uint8_t* which,
                 float v[kWin][kNb]) {
  Receiver* r = m->rx;
  const float gain = (float)sqrt((double)kH / kNb);
  Rfft(&r->rlen, p, r->sp);
  for (int k = 0; k <= kLen / 2; k++) {
    Cpx c = {gain * r->h_spec[k].re, -gain * r->h_spec[k].im};
    r->sp[k] = Cmul(r->sp[k], c);
  }
  Analyse(m, r->sp, which, v);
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
  for (int k = 0; k <= kLen / 2; k++) {
    a->t_spec[k] = Cmul(a->click[k], r->h_spec[k]);
    energy += (k == 0 || k == kLen / 2 ? 1.0 : 2.0) *
              (a->t_spec[k].re * a->t_spec[k].re +
               a->t_spec[k].im * a->t_spec[k].im) /
              kLen;
  }
  if (which) {
    for (int k = 0; k < kNb; k++) cnt += which[k];
    energy *= 1 - cnt * kSlot;
  }
  Rfft(&r->rlen, e, a->e_spec);
  memset(a->hits, 0, sizeof(float) * kLen);
  memset(a->k_spec, 0, sizeof(Cpx) * (kLen / 2 + 1));
  const float lim = 0.5f + 6 * lim0 / (float)energy;
  for (int round = 0; round < kRounds; round++) {
    for (int k = 0; k <= kLen / 2; k++) {
      a->v_spec[k] = Csub(a->e_spec[k], Cmul(a->k_spec[k], a->t_spec[k]));
    }
    if (which) { /* take out what lies in those slots */
      float v[kWin][kNb];
      Irfft(&r->rlen, a->v_spec, a->t);
      Back(m, a->t, which, v);
      for (int t = 0; t < kWin; t++)
        for (int k = 0; k < kNb; k++) v[t][k] /= h2[k] * gain2;
      Model(m, v, a->t);
      Rfft(&r->rlen, a->t, r->sp);
      for (int k = 0; k <= kLen / 2; k++)
        a->v_spec[k] = Csub(a->v_spec[k], r->sp[k]);
    }
    for (int k = 0; k <= kLen / 2; k++) {
      Cpx c = {a->t_spec[k].re / (float)energy,
               -a->t_spec[k].im / (float)energy};
      a->v_spec[k] = Cmul(a->v_spec[k], c);
    }
    Irfft(&r->rlen, a->v_spec, a->c); /* 1 where there is a click */
    float top = 0;
    for (int i = 0; i < kLen; i++) {
      if (i < kLo || i >= kHi || a->n0[i] < 0.05f)
        a->c[i] = 0; /* so little noise makes no clicks */
      else if (fabsf(a->c[i]) > top)
        top = fabsf(a->c[i]);
    }
    float need = 0.5f * top > lim ? 0.5f * top : lim;
    int found = 0;
    for (int i = kLo; i < kHi; i++) {
      float c = fabsf(a->c[i]);
      if (c <= need) continue;
      int ok = 1;
      for (int j = i - 24; j <= i + 24; j++)
        if (fabsf(a->c[j]) > c) {
          ok = 0;
          break;
        }
      if (ok) {
        a->hits[i] += a->c[i] > 0 ? 1.0f : -1.0f;
        found = 1;
      }
    }
    if (!found) break;
    Rfft(&r->rlen, a->hits, a->k_spec);
  }
  for (int k = 0; k <= kLen / 2; k++)
    a->v_spec[k] = Cmul(a->k_spec[k], a->t_spec[k]);
  Irfft(&r->rlen, a->v_spec, a->k);
  for (int k = 0; k <= kLen / 2; k++)
    a->v_spec[k] = Cmul(a->k_spec[k], Cmul(a->clickab[k], r->h_spec[k]));
  Irfft(&r->rlen, a->v_spec, a->kb);
}

/* What each sample is worth once the clicks are out: one over its noise. Not
 * all of a click's own noise is gone then. */
static void Worth(Audio* a) {
  for (int i = 0; i < kLen; i++) a->t[i] = a->b0[i] - a->kb[i];
  NoiseAt(a->t, 1, kLen, a->w);
  for (int i = 0; i < kLen; i++)
    a->w[i] = i < kLo || i >= kHi ? 0 : 1 / (a->w[i] + a->n0[i] + kFloor);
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
  NoiseAt(a->b0, 1, kLen, a->n0);
  memcpy(a->t, a->n0, sizeof(float) * kLen);
  const float lim0 = Median(a->t, kLen);

  /* To see whether the pilots are really there: nothing assumed about them. */
  Unclick(m, a->p0, r->both, h2, lim0);
  Worth(a);
  float top = 0;
  for (int i = kLo; i < kHi; i++)
    if (a->w[i] > top) top = a->w[i];
  for (int i = 0; i < kLen; i++) a->e[i] = (a->p0[i] - a->k[i]) * a->w[i] / top;
  Back(m, a->e, r->pilot, heard);

  Model(m, pil, a->ours_p);
  const int steps = r->solved ? 3 : 6;
  for (int pass = 0; pass < 3;
       pass++) { /* at first the voice is not known yet */
    if (pass) Model(m, x, a->c);
    for (int i = 0; i < kLen; i++)
      a->e[i] = i < kLo || i >= kHi
                    ? 0
                    : a->p0[i] - a->ours_p[i] - (pass ? a->c[i] : 0);
    Unclick(m, a->e, pass ? NULL : r->fre, h2, lim0);
    Worth(a);
    float wf[kWin + 1] = {0};
    for (int i = kLo; i < kHi; i++) wf[i / kH] += a->w[i];
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++) {
        r->snr[t][k] = gain2 * (wf[t] + wf[t + 1]) / (2 * kH) * h2[k];
        diag[t][k] = r->fre[k] ? 1 / (1 / r->prior[k] + r->snr[t][k]) : 0;
      }
    /* least squares by conjugate gradients */
    Model(m, x, a->c);
    for (int i = 0; i < kLen; i++)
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
      for (int i = 0; i < kLen; i++) a->e[i] = a->w[i] * a->c[i];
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
  for (int i = 0; i < kLen; i++)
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
  for (int i = kLo; i < kHi; i++) sw += a->w[i];
  r->cn0 = 10 * log10f((float)(sw / (kHi - kLo)) * kFs + 1e-9f);
}

/* One step for the values of a window of I/Q, by least squares, from what is
 * left (r->r). All values together, with conjugate gradients: in a fade the
 * signal's strength changes within a frame, and then every value leaks into
 * its neighbours. Each on its own, they would not settle on a strong signal. */
static void Improve(Escher* m, float s2, float mu) {
  Receiver* r = m->rx;
  static float g[kWin][kNb], d[kWin][kNb], q[kWin][kNb], s[kWin][kNb],
      diag[kWin][kNb], dx[kWin][kNb], w3[kLen3], p3[kLen3];
  const float gain = (float)sqrt((double)kH / kNb);
  double rs = 0;
  memset(dx, 0, sizeof dx);
  /* The steps below need the weights only roughly: the phase reaches little
   * above 2 kHz and the carrier changes slowly, so they work at a third of the
   * rate. What they aim at, the residual, is still exact at the full rate. */
  for (int j = 0; j < kLen3; j++) {
    float a = 0;
    for (int i = 3 * j - 1; i <= 3 * j + 1; i++) {
      if (i < kLo || i >= kHi || r->bad[i]) continue;
      Cpx c = r->g[i];
      a += (c.re * c.re + c.im * c.im) * 2 / s2;
    }
    w3[j] = a / 3;
  }
  Back(m, r->r, r->fre, g);
  for (int t = 0; t < kWin; t++)
    for (int k = 0; k < kNb; k++) {
      diag[t][k] = r->fre[k] ? 1 / (1 / r->prior[k] + r->snr[t][k]) : 0;
      g[t][k] = r->fre[k] ? g[t][k] - r->x[t][k] / r->prior[k] : 0;
      d[t][k] = s[t][k] = diag[t][k] * g[t][k];
      rs += (double)g[t][k] * s[t][k];
    }
  const double enough = 0.03 * rs;
  for (int i = 0; i < kJoint && rs > enough; i++) {
    Synth(m, d, r->sp);
    for (int k = 0; k <= kLen3 / 2; k++) {
      Cpx v = Cmul(r->sp[k], r->h_spec[k]);
      r->sp[k].re = gain * v.re;
      r->sp[k].im = gain * v.im;
    }
    Irfft(&r->rlow, r->sp, p3); /* the phase at every third sample, times 3 */
    for (int j = 0; j < kLen3; j++) p3[j] *= w3[j];
    Rfft(&r->rlow, p3, r->sp);
    for (int k = 0; k <= kLen3 / 2; k++) {
      Cpx c = {gain * r->h_spec[k].re, -gain * r->h_spec[k].im};
      r->sp[k] = Cmul(r->sp[k], c);
    }
    Analyse(m, r->sp, r->fre, q);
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
  for (int k = 0; k <= kLen / 2; k++) {
    float a = 0, b = 0;
    for (int i = 0; i < kNshape; i++) {
      a += (float)r->path[i] * r->shape[i][k].re;
      b += (float)r->path[i] * r->shape[i][k].im;
    }
    a = expf(a);
    r->h_spec[k].re = a * cosf(b);
    r->h_spec[k].im = a * sinf(b);
  }
  for (int k = 0; k < kNb; k++) {
    Cpx c = r->h_spec[r->bin[k]];
    h2[k] = c.re * c.re + c.im * c.im;
  }

  static float heard[kWin][kNb];
  int iters = r->audio ? 0 : r->solved ? kPasses : 14;
  if (r->audio) {
    SolveAudio(m, h2, v, heard);
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++) v[t][k] /= gain;
  }
  for (int it = 0; it < iters; it++) {
    Synth(m, r->x, r->sp);
    for (int k = 0; k <= kLen / 2; k++) r->sp[k] = Cmul(r->sp[k], r->h_spec[k]);
    Irfft(&r->rlen, r->sp, r->ph);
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
    if (it == iters - 1) { /* what is left for the pilots, further down */
      Rfft(&r->rlen, r->r, r->sp);
      for (int k = 0; k <= kLen / 2; k++) {
        Cpx c = {r->h_spec[k].re, -r->h_spec[k].im};
        r->sp[k] = Cmul(r->sp[k], c);
      }
      Analyse(m, r->sp, r->both, v);
    }
    for (int t = 0; t < kWin; t++)
      for (int k = 0; k < kNb; k++)
        r->snr[t][k] = gain * gain * (wf[t] + wf[t + 1]) / (2 * kH) * h2[k];
    Improve(m, s2, it < iters - 3 ? 0.6f : 1.0f);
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
    double pz = 0;
    for (int i = 0; i < kLen; i++) {
      float a = -hzs * (float)(slope * i);
      Cpx w = {cosf(a), sinf(a)};
      r->w3[i] = Cmul(r->z[i], w);
      pz += r->z[i].re * r->z[i].re + r->z[i].im * r->z[i].im;
    }
    Lowpass(r, 3, r->w3, kLen, r->w4);
    float k = 1.0f / ((float)(pz / kLen) + 1e-30f);
    for (int i = 0; i < kLen; i++)
      r->tmp[i] = k * (r->w3[i].im * r->w4[i].re - r->w3[i].re * r->w4[i].im);
    Rfft(&r->rlen, r->tmp, r->sp);
    Analyse(m, r->sp, r->pilot, dv);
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
  Synth(m, r->x, r->sent);
  for (int k = 0; k <= kLen / 2; k++)
    r->sent[k] = Cmul(r->sent[k], r->h_spec[k]);
  for (int k = 0; k <= kLen / 2; k++) {
    float a = (float)(2 * M_PI * k / kLen);
    r->sp[k].re = -a * r->sent[k].im;
    r->sp[k].im = a * r->sent[k].re;
  }
  PilotsAlong(m, h2, dv);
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
    for (int s = 0; s < kNshape; s++) {
      for (int k = 0; k <= kLen / 2; k++)
        r->sp[k] = Cmul(r->sent[k], r->shape[s][k]);
      PilotsAlong(m, h2, v_shape[s]);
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
    r->next_search = end > r->tried + 4 * kH ? end : r->tried + 4 * kH;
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
  r->basis3 = malloc(sizeof(float) * kNb * 2 * kH3);
  for (int k = 0; k < kNb; k++)
    for (int n = 0; n < 2 * kH3; n++)
      r->basis3[k * 2 * kH3 + n] = m->basis[k * 2 * kH + 3 * n];
  FftInit(&r->fnf, kNf);
  FftInit(&r->fnfs, kNfs);
  FftInit(&r->f480, 480);
  FftInit(&r->fcn, kFcn);
  Cpx **w[4] = {&r->w1, &r->w2, &r->w3, &r->w4},
      **q[6] = {&r->z, &r->e, &r->g, &r->sp, &r->sent, &r->h_spec};
  for (int i = 0; i < 4; i++) *w[i] = calloc(kNf, sizeof(Cpx));
  for (int i = 0; i < 6; i++) *q[i] = calloc(kRxmax, sizeof(Cpx));
  r->ph = calloc(kRxmax, sizeof(float));
  r->r = calloc(kRxmax, sizeof(float));
  r->tmp = calloc(kRxmax, sizeof(float));
  r->pow = calloc(kRxmax, sizeof(float));
  r->bad = calloc(kRxmax + kLen, 1);
  MakeFilter(r, 0, 12, 2401);
  MakeFilter(r, 1, 60, 601);
  MakeFilter(r, 2, 300, 301);
  MakeFilter(r, 3, 30, 901);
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
  free(r->basis3);
  FftFree(&r->fnf);
  FftFree(&r->fnfs);
  FftFree(&r->f480);
  FftFree(&r->fcn);
  AudioClose(&r->au);
  for (int i = 0; i < 4; i++) free(r->filt[i]);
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
  free(r->sent);
  free(r->h_spec);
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
enum { kSure = 6 }; /* steps */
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
  if (gone)
    r->gone = r->gone + 1 < kSure ? r->gone + 1 : kSure;
  else {
    /* a new lock's first look is at half a second, which may be the end of the
     * last transmission */
    if (!r->fresh) r->gone = r->gone > 2 ? r->gone - 2 : 0;
    r->usual += 0.1f * (r->now - r->usual);
    r->proven++;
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
    r->cap = r->have + n + 4 * kRxmax;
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
        r->next_search += 4 * kH;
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

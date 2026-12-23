/* The receiver's input from an ordinary FM radio's loudspeaker. Included by
 * rx.inc. The radio's de-emphasis turns frequency back into phase, so between
 * 300 Hz and 3 kHz its audio is the signal's phase, at some volume and perhaps
 * upside down. There is no carrier to follow then, and the rest is a linear
 * problem. How noisy each moment is, is heard just above our signal: the stream
 * holds our band (re) and the band just above it (im) in place of I/Q. */
enum { kNfir = 301 };
enum { kQuiet = 361 };  /* samples over which the noise is measured (15 ms) */
enum { kQuiet3 = 121 }; /* the same at every third sample */
static const float kFloor =
    1e-3f; /* the least noise there can be, against the signal's 1 rad */
static const float kSlot =
    0.0057f;          /* share of a click's energy in one value's slot */
enum { kRounds = 6 }; /* of looking for clicks */
enum { kNlow = 4 };   /* guesses at the radio's low cut */
static const float kLowcut[kNlow] = {0.3f, 0.75f, 1.25f, 1.8f};
static const double kAudioSpread[kNshape] = {0.4, 0.2, 0.08, 0.4, 0.3, 0.04};

typedef struct {
  float ours[kNfir], above[kNfir], hist[2 * kNfir];
  int nh, skip;
  float inband, level;
  Cpx* wave[kNlow];     /* the pilots' phase behind each of the low cuts */
  Cpx *click, *clickab; /* what one whole turn of phase does to the two bands */
  Cpx *t_spec, *e_spec, *k_spec, *v_spec;
  float *sum1, *p0, *b0, *n0, *k, *kb, *e, *w, *ours_p, *c, *t;
  float extra[kWin];
} Audio;

static void AudioPath(double* path, int k) {
  memset(path, 0, sizeof(double) * kNshape);
  path[2] = -0.04;
  path[4] = kLowcut[k];
  path[5] = -0.02;
}

static void MakeBand(float* h, double lo, double hi) {
  double g[kNfir], re = 0, im = 0;
  for (int i = 0; i < kNfir; i++) {
    int k = i - kNfir / 2;
    double v =
        k ? (sin(2 * M_PI * hi / kFs * k) - sin(2 * M_PI * lo / kFs * k)) /
                (M_PI * k)
          : 2 * (hi - lo) / kFs;
    g[i] = v * (0.5 - 0.5 * cos(2 * M_PI * i / (kNfir - 1)));
    re += g[i] * cos(M_PI * (lo + hi) / kFs * k);
    im -= g[i] * sin(M_PI * (lo + hi) / kFs * k);
  }
  for (int i = 0; i < kNfir; i++)
    h[i] = (float)(g[i] / sqrt(re * re + im * im));
}

static void AudioReset(Audio* a) {
  memset(a->hist, 0, sizeof a->hist);
  a->nh = 0;
  a->skip = kNfir / 2;
}

static void AudioOpen(Audio* a, const RfftPlan* rlen, const RfftPlan* rper,
                      const Cpx* pwave, Cpx* const* shape) {
  float** f[10] = {&a->c, &a->t,  &a->p0, &a->b0, &a->n0,
                   &a->k, &a->kb, &a->e,  &a->w,  &a->ours_p};
  Cpx** q[6] = {&a->click,  &a->clickab, &a->t_spec,
                &a->e_spec, &a->k_spec,  &a->v_spec};
  for (int i = 0; i < 10; i++)
    *f[i] = calloc(
        i < 2 ? kRxmax : kLen / 3,
        sizeof(float)); /* the last eight: a window at a third of the rate */
  for (int i = 0; i < 6; i++) *q[i] = calloc(kLen / 2 + 1, sizeof(Cpx));
  MakeBand(a->ours, 230, 2240);
  MakeBand(a->above, 2350, 2850);
  double sa = 0, so = 0;
  for (int i = 0; i < kNfir; i++) {
    so += a->ours[i] * a->ours[i];
    sa += a->above[i] * a->above[i];
  }
  a->inband = (float)so;
  for (int i = 0; i < kNfir; i++) a->above[i] /= (float)sqrt(sa);
  for (int s = 0; s < 2; s++) {
    memset(a->t, 0, sizeof(float) * kLen);
    memcpy(a->t, s ? a->above : a->ours, sizeof(float) * kNfir);
    Rfft(rlen, a->t, a->v_spec);
    Cpx* c = s ? a->clickab : a->click;
    for (int k = 1; k <= kLen / 2; k++)
      c[k].im = -(float)(kLen / 3) / (float)k *
                sqrtf(a->v_spec[k].re * a->v_spec[k].re +
                      a->v_spec[k].im * a->v_spec[k].im);
  }
  for (int j = 0; j < kNlow; j++) {
    double p[kNshape];
    AudioPath(p, j);
    a->wave[j] = calloc(kPer / 2 + 1, sizeof(Cpx));
    for (int k = 0; k <= kPer / 2;
         k++) { /* the path, read off at this frequency */
      double x = (double)k * kLen / kPer, v[2] = {0, 0}, u[2] = {0, 0};
      int i = (int)x;
      if (i > kLen / 2 - 1) i = kLen / 2 - 1;
      for (int s = 0; s < kNshape; s++) {
        v[0] += p[s] * shape[s][i].re;
        v[1] += p[s] * shape[s][i].im;
        u[0] += p[s] * shape[s][i + 1].re;
        u[1] += p[s] * shape[s][i + 1].im;
      }
      double l = v[0] + (x - i) * (u[0] - v[0]),
             ph = v[1] + (x - i) * (u[1] - v[1]);
      Cpx g = {(float)(exp(l) * cos(ph)), (float)(exp(l) * sin(ph))};
      a->wave[j][k] = Cmul(pwave[k], g);
    }
  }
  (void)rper;
  AudioReset(a);
}

static void AudioClose(Audio* a) {
  float* f[10] = {a->p0, a->b0, a->n0,     a->k, a->kb,
                  a->e,  a->w,  a->ours_p, a->c, a->t};
  Cpx* q[6] = {a->click,  a->clickab, a->t_spec,
               a->e_spec, a->k_spec,  a->v_spec};
  for (int i = 0; i < 10; i++) free(f[i]);
  for (int i = 0; i < 6; i++) free(q[i]);
  for (int i = 0; i < kNlow; i++) free(a->wave[i]);
}

/* n samples of audio -> the two bands. Returns how many came out. */
static int AudioFront(Audio* a, const float* x, int n, Cpx* out) {
  int k = 0;
  for (int i = 0; i < n; i++) {
    a->hist[a->nh] = a->hist[a->nh + kNfir] = x[i];
    a->nh = (a->nh + 1) % kNfir;
    if (a->skip) {
      a->skip--;
      continue;
    }
    out[k].re = Dot(a->ours, a->hist + a->nh, kNfir);
    out[k++].im = Dot(a->above, a->hist + a->nh, kNfir);
  }
  return k;
}

/* Noise around each sample: squares of the band above, smoothed by a raised
 * cosine, which a sum and a turning sum do in one go. */
static void NoiseAt(const float* b, int stride, int n, int quiet, float* out) {
  const int m = quiet / 2;
  const double th = 2 * M_PI / (quiet + 1), cr = cos(th), ci = sin(th),
               er = cos(th * (quiet + 1)), ei = sin(th * (quiet + 1));
  double s = 0, o = 0, re = 0, im = 0, ore = 0, oim = 0;
  for (int i = -m; i < n;
       i++) { /* window i-m .. i+m, weights 1 - cos(th * (1 .. quiet)) */
    double in = i + m < n ? (double)b[(i + m) * stride] * b[(i + m) * stride]
                          : 0,
           one = i + m < n, r;
    double gone = i - m - 1 >= 0 ? (double)b[(i - m - 1) * stride] *
                                       b[(i - m - 1) * stride]
                                 : 0,
           left = i - m - 1 >= 0;
    s += in - gone;
    o += one - left;
    /* the oldest had weight angle th; everything turns back by one step, the
     * new one enters at th * quiet */
    re -= gone * cr;
    im -= gone * ci;
    ore -= left * cr;
    oim -= left * ci;
    r = re * cr + im * ci;
    im = im * cr - re * ci;
    re = r;
    r = ore * cr + oim * ci;
    oim = oim * cr - ore * ci;
    ore = r;
    double qr = er * cr + ei * ci, qi = ei * cr - er * ci;
    re += in * qr;
    im += in * qi;
    ore += one * qr;
    oim += one * qi;
    if (i >= 0) {
      double v = (s - re) / (o - ore);
      out[i] = v > 0 ? (float)v : 0;
    }
  }
}

/* Of the signal itself, RMS, in n samples of the stream. Uses t and c. */
static float Loudness(Audio* a, const Cpx* y, int n, int quiet) {
  double all = 0, p = 0, q = 0, se = 0;
  NoiseAt(&y[0].im, 2, n, quiet, a->t);
  for (int i = 0; i < n; i++)
    all += (double)y[i].re * y[i].re + (double)a->t[i] * a->t[i];
  float lo = (float)(1e-9 * all / n + 1e-30);
  for (int i = 0; i < n; i++) a->c[i] = a->t[i] + lo;
  float u = Kth(a->c, n, n / 10);
  for (int i = 0; i < n; i++) { /* the clean moments count */
    double e = (a->t[i] + lo + u) / u;
    e = 1 / (e * e);
    se += e;
    p += e * y[i].re * y[i].re;
    q += e * a->t[i];
  }
  p /= se;
  q = p - a->inband * q / se;
  return (float)sqrt((q > 0.1 * p ? q : 0.1 * p) + 1e-30);
}

static Hit AcquireAudio(Audio* a, const RfftPlan* rper, const Cpx* y, int n) {
  static float acc[kPer], c[kPer], s2[kPer];
  static Cpx a_spec[kPer / 2 + 1], c_spec[kPer / 2 + 1];
  Hit best = {-1, 0, 0, 0, 1};
  float lv = Loudness(a, y, n, kQuiet);
  memset(acc, 0, sizeof acc);
  for (int i = 0; i < n; i++)
    acc[i % kPer] += y[i].re / lv / (a->t[i] / (lv * lv) + kFloor);
  Rfft(rper, acc, a_spec);
  for (int j = 0; j < kNlow; j++) {
    for (int i = 0; i <= kPer / 2; i++) {
      Cpx p = {a->wave[j][i].re, -a->wave[j][i].im};
      c_spec[i] = Cmul(a_spec[i], p);
    }
    Irfft(rper, c_spec, c);
    double sum = 0;
    int top = 0;
    const int low = kPer * 9 / 10;
    for (int i = 0; i < kPer; i++) {
      s2[i] = c[i] * c[i];
      if (s2[i] > c[top] * c[top]) top = i;
    }
    Kth(s2, kPer, low);
    for (int i = 0; i < low; i++) sum += s2[i];
    float scale = 1.0f / ((float)sqrt(sum / low) * 1.27f + 1e-30f),
          p = fabsf(c[(top + kPer - 1) % kPer]), q = fabsf(c[top]),
          d = fabsf(c[(top + 1) % kPer]);
    if (q * scale > best.score) {
      best.score = q * scale;
      best.start = top + 0.5 * (p - d) / (p - 2 * q + d - 1e-12f * q);
      best.pol = c[top] > 0 ? 1 : -1;
      best.freq = (float)j; /* not a frequency here: which low cut */
    }
  }
  return best;
}

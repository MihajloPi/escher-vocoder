/* Escher: neural digital voice for VHF and UHF. See escher.h. MIT license. */
#include "escher.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------ numerology */
/* The signal. Both ends must use the same numbers.
 * Each 30 ms frame is 100 real values: 88 voice positions, of which 44 carry a
 * voice value, and 12 known pilots (+1 or -1, a pattern that repeats every 16
 * frames). They set the transmitter's phase through 100 overlapping windowed
 * cosines (a 60 ms lapped transform) spaced 16.7 Hz from 400 to 2067 Hz.
 * Frequency swings above 3 kHz are limited. The envelope is constant; what an
 * FM modulator needs is the derivative of the phase. */
enum { kFs = 24000 };
enum { kH = 720 };  /* samples per frame */
enum { kNb = 100 }; /* values per frame */
enum { kNv = 88 };  /* of which voice positions; the rest are pilots */
enum { kNp = 12 };
enum { kUsed = 44 }; /* voice positions that carry a voice value */
enum { kNdata = 2 }; /* voice positions that carry a callsign bit */
enum { kSup = 16 };  /* frames before the pilot pattern repeats */
static const float kLimit = 3000.0f; /* peak deviation, Hz */
enum { kKlow = 24 };                 /* first value: (24 + 0.5) * 16.67 Hz */
enum { kLpHalf = 60 }; /* half length of the filter after the limiter */
static const int kPb[kNp] = {5, 7, 10, 16, 19, 34, 36, 50, 58, 68, 74, 96};
static const int kData[kNdata] = {21, 33};
static const char kPhex[] = "4a17ef2437a5d4a4864f606cd60aedca59e6c9960ab5b1e2";

/* The networks */
enum { kNc = 44 }; /* pairs of values, as the networks see them */
enum { kHop = 160 };
enum { kAwin = 640 };
enum { kNbin = (kAwin / 2 + 1) };
enum {
  kNfeat = (3 * kNbin)
}; /* log magnitude, then phase advance as cos and sin */
enum { kRatio = 3 };
enum { kDwk = 7 };
enum { kNbank = 5 }; /* carrier smoothers */

typedef struct {
  float re, im;
} Cpx;

/* ------------------------------------------------------------------- FFT */
/* Complex FFT of any length with small factors, in stages of 4, 2, 3, 5 or p.
 */
typedef struct {
  int n, stages, p[20];
  Cpx *tw[20], *tmp;
} FftPlan;

static void FftInit(FftPlan* f, int n) {
  int rest = n, len = 1;
  f->n = n;
  f->stages = 0;
  f->tmp = malloc(sizeof(Cpx) * (size_t)n);
  while (rest > 1) {
    int p = rest % 4 == 0 ? 4 : 2;
    while (rest % p) p++;
    Cpx* t = malloc(sizeof(Cpx) * (size_t)(len * p));
    for (int q = 0; q < p; q++)
      for (int j = 0; j < len; j++) {
        double a = -2.0 * M_PI * q * j / ((double)len * p);
        t[q * len + j].re = (float)cos(a);
        t[q * len + j].im = (float)sin(a);
      }
    f->tw[f->stages] = t;
    f->p[f->stages++] = p;
    len *= p;
    rest /= p;
  }
}

static void FftFree(FftPlan* f) {
  for (int i = 0; i < f->stages; i++) free(f->tw[i]);
  free(f->tmp);
}

static inline Cpx Cmul(Cpx a, Cpx b) {
  Cpx r = {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
  return r;
}
static inline Cpx Cadd(Cpx a, Cpx b) {
  Cpx r = {a.re + b.re, a.im + b.im};
  return r;
}
static inline Cpx Csub(Cpx a, Cpx b) {
  Cpx r = {a.re - b.re, a.im - b.im};
  return r;
}

/* One butterfly of odd size p for len values of j, eight at a time. Inputs q
 * and p - q share their cosines and sines, which saves three quarters. */
static void Odd(int p, int len, int stride, const Cpx* w, const Cpx* x,
                Cpx* y) {
  enum { kB = 8 };
  const int h = p / 2;
  float co[16], si[16], sr[16][kB], sm[16][kB], dr[16][kB], di[16][kB];
  for (int q = 0; q < p; q++)
    if (q <= h) {
      co[q] = (float)cos(2 * M_PI * q / p);
      si[q] = (float)sin(2 * M_PI * q / p);
    }
  for (int j0 = 0; j0 < len; j0 += kB) {
    const int n = len - j0 < kB ? len - j0 : kB;
    float zr[kB] = {0}, zi[kB] = {0}, tr[kB] = {0}, ti[kB] = {0};
    for (int b = 0; b < n; b++) {
      tr[b] = zr[b] = x[j0 + b].re;
      ti[b] = zi[b] = x[j0 + b].im;
    }
    for (int q = 1; q <= h; q++) {
      const Cpx *x1 = x + q * stride + j0, *x2 = x + (p - q) * stride + j0,
                *w1 = w + q * len + j0, *w2 = w + (p - q) * len + j0;
      for (int b = 0; b < n; b++) {
        Cpx u = Cmul(x1[b], w1[b]), v = Cmul(x2[b], w2[b]);
        sr[q][b] = u.re + v.re;
        sm[q][b] = u.im + v.im;
        dr[q][b] = u.re - v.re;
        di[q][b] = u.im - v.im;
        tr[b] += sr[q][b];
        ti[b] += sm[q][b];
      }
      for (int b = n; b < kB; b++)
        sr[q][b] = sm[q][b] = dr[q][b] = di[q][b] = 0;
    }
    for (int b = 0; b < n; b++) {
      y[j0 + b].re = tr[b];
      y[j0 + b].im = ti[b];
    }
    for (int r = 1; r <= h; r++) {
      float ar[kB], ai[kB], br[kB] = {0}, bi[kB] = {0};
      memcpy(ar, zr, sizeof ar);
      memcpy(ai, zi, sizeof ai);
      for (int q = 1, k = r; q <= h; q++, k += r) {
        if (k >= p) k -= p;
        const float c = co[k <= h ? k : p - k], g = k <= h ? si[k] : -si[p - k];
        for (int b = 0; b < kB; b++) {
          ar[b] += c * sr[q][b];
          ai[b] += c * sm[q][b];
          br[b] += g * di[q][b];
          bi[b] -= g * dr[q][b];
        }
      }
      Cpx *y1 = y + r * len + j0, *y2 = y + (p - r) * len + j0;
      for (int b = 0; b < n; b++) {
        y1[b].re = ar[b] + br[b];
        y1[b].im = ai[b] + bi[b];
        y2[b].re = ar[b] - br[b];
        y2[b].im = ai[b] - bi[b];
      }
    }
  }
}

/* out = transform of in, unscaled; inv: e^{+j...}. in is clobbered, and must
 * not be out. */
static void Fft(const FftPlan* f, Cpx* in, Cpx* out, int inv) {
  int n = f->n, len = 1;
  Cpx *a = in, *b = f->stages & 1 ? out : f->tmp;
  if (inv)
    for (int i = 0; i < n; i++) a[i].im = -a[i].im;
  if (!f->stages) {
    out[0] = in[0];
    return;
  }
  for (int s = 0; s < f->stages; s++) {
    int p = f->p[s], m = n / (len * p), stride = len * m;
    const Cpx* w = f->tw[s];
    for (int k = 0; k < m; k++) {
      const Cpx* x = a + len * k;
      Cpx* y = b + len * p * k;
      if (p == 4) {
        for (int j = 0; j < len; j++) {
          Cpx t0 = x[j], t1 = Cmul(x[j + stride], w[len + j]),
              t2 = Cmul(x[j + 2 * stride], w[2 * len + j]),
              t3 = Cmul(x[j + 3 * stride], w[3 * len + j]);
          Cpx u0 = Cadd(t0, t2), u1 = Csub(t0, t2), u2 = Cadd(t1, t3),
              u3 = Csub(t1, t3);
          y[j] = Cadd(u0, u2);
          y[j + 2 * len] = Csub(u0, u2);
          y[j + len].re = u1.re + u3.im;
          y[j + len].im = u1.im - u3.re;
          y[j + 3 * len].re = u1.re - u3.im;
          y[j + 3 * len].im = u1.im + u3.re;
        }
      } else if (p == 2) {
        for (int j = 0; j < len; j++) {
          Cpx t0 = x[j], t1 = Cmul(x[j + stride], w[len + j]);
          y[j] = Cadd(t0, t1);
          y[j + len] = Csub(t0, t1);
        }
      } else {
        Odd(p, len, stride, w, x, y);
      }
    }
    len *= p;
    a = b;
    b = a == out ? f->tmp : out;
  }
  if (inv)
    for (int i = 0; i < n; i++) out[i].im = -out[i].im;
}

/* Real signals of even length n, by way of a complex FFT of half the length. */
typedef struct {
  int n;
  FftPlan h;
  Cpx *tw, *a, *b;
} RfftPlan;

static void RfftInit(RfftPlan* r, int n) {
  r->n = n;
  FftInit(&r->h, n / 2);
  r->tw = malloc(sizeof(Cpx) * (size_t)(n / 2 + 1));
  r->a = malloc(sizeof(Cpx) * (size_t)(n / 2));
  r->b = malloc(sizeof(Cpx) * (size_t)(n / 2));
  for (int k = 0; k <= n / 2; k++) {
    r->tw[k].re = (float)cos(2 * M_PI * k / n);
    r->tw[k].im = (float)-sin(2 * M_PI * k / n);
  }
}
static void RfftFree(RfftPlan* r) {
  FftFree(&r->h);
  free(r->tw);
  free(r->a);
  free(r->b);
}

/* x (n) -> X (n/2 + 1), unscaled */
static void Rfft(const RfftPlan* r, const float* x, Cpx* x_spec) {
  int m = r->n / 2;
  memcpy(r->a, x, sizeof(float) * (size_t)r->n);
  Fft(&r->h, r->a, r->b, 0);
  for (int k = 0; k <= m; k++) {
    Cpx z = r->b[k % m], c = r->b[(m - k) % m];
    Cpx e = {0.5f * (z.re + c.re), 0.5f * (z.im - c.im)},
        o = {0.5f * (z.im + c.im), -0.5f * (z.re - c.re)};
    x_spec[k] = Cadd(e, Cmul(o, r->tw[k]));
  }
}

/* X (n/2 + 1) -> x (n), scaled by 1/n like numpy's irfft */
static void Irfft(const RfftPlan* r, const Cpx* x_spec, float* x) {
  int m = r->n / 2;
  float g = 1.0f / (float)r->n;
  for (int k = 0; k < m; k++) {
    Cpx p = x_spec[k], q = {x_spec[m - k].re, -x_spec[m - k].im};
    if (k == 0) {
      p.im = 0;
      q.im = 0;
    }
    Cpx e = Cadd(p, q), d = Csub(p, q), w = {r->tw[k].re, -r->tw[k].im},
        o = Cmul(d, w);
    r->a[k].re = (e.re - o.im) * g;
    r->a[k].im = (e.im + o.re) * g;
  }
  Fft(&r->h, r->a, r->b, 1);
  memcpy(x, r->b, sizeof(float) * (size_t)r->n);
}

/* -------------------------------------------------------------------- NN */
#if defined(__GNUC__) || defined(__clang__)
/* Eight sums of four floats each: one sum alone waits for its own last
 * addition, so the processor's multipliers would be idle most of the time. */
typedef float v4_t __attribute__((vector_size(16), aligned(4), may_alias));
static float Dot(const float* restrict a, const float* restrict b, int n) {
  v4_t s0 = {0}, s1 = s0, s2 = s0, s3 = s0, s4 = s0, s5 = s0, s6 = s0, s7 = s0;
  int i = 0;
  for (; i + 31 < n; i += 32) {
    const v4_t *p = (const v4_t*)(a + i), *q = (const v4_t*)(b + i);
    s0 += p[0] * q[0];
    s1 += p[1] * q[1];
    s2 += p[2] * q[2];
    s3 += p[3] * q[3];
    s4 += p[4] * q[4];
    s5 += p[5] * q[5];
    s6 += p[6] * q[6];
    s7 += p[7] * q[7];
  }
  s0 += s1 + s2 + s3 + s4 + s5 + s6 + s7;
  float t = s0[0] + s0[1] + s0[2] + s0[3];
  for (; i < n; i++) t += a[i] * b[i];
  return t;
}
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_AMD64) || \
                            (defined(_M_IX86_FP) && _M_IX86_FP >= 1))
/* The same eight sums with SSE, for MSVC, which has no vector extensions. */
#include <xmmintrin.h>
static float Dot(const float* restrict a, const float* restrict b, int n) {
  __m128 s[8];
  int i = 0;
  for (int k = 0; k < 8; k++) s[k] = _mm_setzero_ps();
  for (; i + 31 < n; i += 32)
    for (int k = 0; k < 8; k++)
      s[k] = _mm_add_ps(s[k], _mm_mul_ps(_mm_loadu_ps(a + i + 4 * k),
                                         _mm_loadu_ps(b + i + 4 * k)));
  for (int k = 1; k < 8; k++) s[0] = _mm_add_ps(s[0], s[k]);
  float v[4];
  _mm_storeu_ps(v, s[0]);
  float t = v[0] + v[1] + v[2] + v[3];
  for (; i < n; i++) t += a[i] * b[i];
  return t;
}
#else
static float Dot(const float* restrict a, const float* restrict b, int n) {
  float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
  int i = 0;
  for (; i + 3 < n; i += 4) {
    s0 += a[i] * b[i];
    s1 += a[i + 1] * b[i + 1];
    s2 += a[i + 2] * b[i + 2];
    s3 += a[i + 3] * b[i + 3];
  }
  for (; i < n; i++) s0 += a[i] * b[i];
  return (s0 + s1) + (s2 + s3);
}
#endif

/* y = W x + b (or y += W x when b is NULL) */
static void Matvec(const float* weights, const float* b, const float* x,
                   float* y, int out, int in) {
  for (int o = 0; o < out; o++)
    y[o] = (b ? b[o] : y[o]) + Dot(weights + (size_t)o * in, x, in);
}

/* The same for n vectors. Each row of W is read once for all of them: W does
 * not fit the processor's cache, and fetching it is what takes the time. */
static void Matvecs(const float* weights, const float* b, const float* x,
                    float* y, int out, int in, int n) {
  for (int o = 0; o < out; o++)
    for (int j = 0; j < n; j++)
      y[(size_t)j * out + o] =
          b[o] + Dot(weights + (size_t)o * in, x + (size_t)j * in, in);
}

static void Layernorm(const float* w, const float* b, const float* x, float* y,
                      int n) {
  float mean = 0, var = 0;
  for (int i = 0; i < n; i++) mean += x[i];
  mean /= n;
  for (int i = 0; i < n; i++) var += (x[i] - mean) * (x[i] - mean);
  float inv = 1.0f / sqrtf(var / n + 1e-5f);
  for (int i = 0; i < n; i++) y[i] = (x[i] - mean) * inv * w[i] + b[i];
}

typedef struct {
  int dim, hid;
  const float *dw, *dwb, *nw, *nb, *w1, *b1, *w2, *b2, *gamma;
  float* hist; /* kDwk frames of dim, oldest first */
} Block;

static const float* Take(const float** p, size_t n) {
  const float* r = *p;
  *p += n;
  return r;
}

static void BlockInit(Block* b, const float** p, int dim, int mult) {
  b->dim = dim;
  b->hid = dim * mult;
  b->dw = Take(p, (size_t)dim * kDwk);
  b->dwb = Take(p, dim);
  b->nw = Take(p, dim);
  b->nb = Take(p, dim);
  b->w1 = Take(p, (size_t)b->hid * dim);
  b->b1 = Take(p, b->hid);
  b->w2 = Take(p, (size_t)dim * b->hid);
  b->b2 = Take(p, dim);
  b->gamma = Take(p, dim);
  b->hist = calloc((size_t)kDwk * dim, sizeof(float));
}

/* n frames, one after the other, through a ConvNeXt block, in place. scratch
 * needs n * (2 * dim + hid). */
static void BlockSteps(Block* b, float* x, int n, float* scratch) {
  int d = b->dim;
  float *y = scratch, *z = y + (size_t)n * d, *h = z + (size_t)n * d;
  for (int j = 0; j < n; j++) {
    memmove(b->hist, b->hist + d, sizeof(float) * (size_t)(kDwk - 1) * d);
    memcpy(b->hist + (size_t)(kDwk - 1) * d, x + (size_t)j * d,
           sizeof(float) * d);
    for (int c = 0; c < d; c++) {
      float s = b->dwb[c];
      for (int t = 0; t < kDwk; t++)
        s += b->dw[c * kDwk + t] * b->hist[(size_t)t * d + c];
      y[c] = s;
    }
    Layernorm(b->nw, b->nb, y, z + (size_t)j * d, d);
  }
  Matvecs(b->w1, b->b1, z, h, b->hid, d, n);
  for (int i = 0; i < n * b->hid; i++)
    h[i] = 0.5f * h[i] * (1.0f + erff(h[i] * 0.70710678f));
  Matvecs(b->w2, b->b2, h, y, d, b->hid, n);
  for (int j = 0; j < n; j++)
    for (int c = 0; c < d; c++)
      x[(size_t)j * d + c] += y[(size_t)j * d + c] * b->gamma[c];
}

static void BlockStep(Block* b, float* x, float* scratch) {
  BlockSteps(b, x, 1, scratch);
}

/* ----------------------------------------------------------------- state */
struct Receiver;

struct Escher {
  float* weights;
  int edim, en1, en2, ddim, dn1, dn2, mult, delay;
  int ddim2, big; /* decoder width at 100 frames/s; the widest of all */
  FftPlan f640;
  float win[kAwin];
  float* scratch;

  /* encoder */
  const float *e_inp, *e_inpb, *e_down, *e_downb, *e_nw, *e_nb, *e_out, *e_outb;
  Block *eb1, *eb2;
  float abuf[kAwin];      /* last 640 speech samples */
  float fhist[3][kNfeat]; /* last 3 feature frames */
  float prev_re[kNbin],
      prev_im[kNbin]; /* previous spectrum, for the phase advance */
  float* e3;          /* 3 frames of edim for the stride-3 conv */

  /* decoder */
  const float *d_inp, *d_inpb, *d_up, *d_upb, *d_nw, *d_nb, *d_out, *d_outb;
  Block *db1, *db2;
  float dhist[3][3 * kNc];
  float ola[kAwin];
  int d_skip; /* hops still to drop at the start */
  const float *d_pit, *d_pitb, *d_hout, *d_houtb, *d_voi, *d_voib;
  uint32_t rng;        /* phases of the noise part in voiced frames */
  float* dwork;        /* for kDmax frames at a time */
  float* hq;           /* 2 * kNbin gains, then kPbins pitch scores */
  float srcbuf[kAwin]; /* last 640 samples of the source */
  double src_ph;       /* phase of the fundamental */
  float src_prev;      /* pitch of the previous frame, Hz; < 0 at the start */

  /* signal tables */
  float* basis;         /* kNb shapes of 2 * H samples */
  float pil[kSup][kNp]; /* pilots, +1 or -1 */
  int vb[kNv];          /* voice position -> value */
  uint8_t used[kNv];    /* carries a voice value */

  /* transmitter */
  float sbuf[kEscherSpeechFrame];
  int sfill;
  long tx_frame;
  float tail[kH]; /* second half of the last frame */
  float plast;    /* last phase sample */
  float lp[2 * kLpHalf + 1], lphist[2 * kLpHalf + 1];
  float id_bits[160];

  struct Receiver* rx;
  EscherTapFn tap;
  void* tap_ctx;
};

/* ---------------------------------------------------------------- encoder */
static void EncReset(Escher* m) {
  memset(m->abuf, 0, sizeof m->abuf);
  memset(m->fhist, 0, sizeof m->fhist);
  memset(m->prev_re, 0, sizeof m->prev_re);
  memset(m->prev_im, 0, sizeof m->prev_im);
  for (int i = 0; i < m->en1; i++)
    memset(m->eb1[i].hist, 0, sizeof(float) * kDwk * m->edim);
  for (int i = 0; i < m->en2; i++)
    memset(m->eb2[i].hist, 0, sizeof(float) * kDwk * m->edim);
}

void EscherEncodeFrame(Escher* m, const float* speech, float* sym) {
  int d = m->edim;
  Cpx tin[kAwin], tout[kAwin];
  float* x = m->scratch + 3 * (size_t)m->big * (m->mult + 2);
  for (int h = 0; h < kRatio; h++) {
    memmove(m->abuf, m->abuf + kHop, sizeof(float) * (kAwin - kHop));
    memcpy(m->abuf + kAwin - kHop, speech + h * kHop, sizeof(float) * kHop);
    for (int i = 0; i < kAwin; i++) {
      tin[i].re = m->abuf[i] * m->win[i];
      tin[i].im = 0;
    }
    Fft(&m->f640, tin, tout, 0);
    memmove(m->fhist[0], m->fhist[1], sizeof(float) * 2 * kNfeat);
    for (int k = 0; k < kNbin; k++) {
      static const float kRc[4] = {1, 0, -1, 0},
                         kRs[4] = {0, 1, 0,
                                   -1}; /* centre advance: k * 90 degrees */
      float re = tout[k].re, im = tout[k].im;
      m->fhist[2][k] = logf(sqrtf(re * re + im * im + 1e-9f) + 1e-2f);
      /* phase advance since the previous frame, minus the bin centre's */
      float ur = re * m->prev_re[k] + im * m->prev_im[k],
            ui = im * m->prev_re[k] - re * m->prev_im[k];
      float vr = ur * kRc[k & 3] + ui * kRs[k & 3],
            vi = ui * kRc[k & 3] - ur * kRs[k & 3];
      float a = sqrtf(vr * vr + vi * vi + 1e-12f) + 1e-4f;
      m->fhist[2][kNbin + k] = vr / a;
      m->fhist[2][2 * kNbin + k] = vi / a;
      m->prev_re[k] = re;
      m->prev_im[k] = im;
    }
    for (int t = 0; t < 3; t++)
      Matvec(m->e_inp + (size_t)t * d * kNfeat, t == 0 ? m->e_inpb : NULL,
             m->fhist[t], x, d, kNfeat);
    for (int i = 0; i < m->en1; i++) BlockStep(&m->eb1[i], x, m->scratch);
    memcpy(m->e3 + (size_t)h * d, x, sizeof(float) * d);
  }
  for (int t = 0; t < kRatio; t++)
    Matvec(m->e_down + (size_t)t * d * d, t == 0 ? m->e_downb : NULL,
           m->e3 + (size_t)t * d, x, d, d);
  for (int i = 0; i < m->en2; i++) BlockStep(&m->eb2[i], x, m->scratch);
  Layernorm(m->e_nw, m->e_nb, x, m->scratch, d);
  Matvec(m->e_out, m->e_outb, m->scratch, sym, 2 * kNc, d);
}

/* ---------------------------------------------------------------- decoder */
enum { kPbins = 181 }; /* pitch classes, 20 cents apart from 55 Hz */
static const float kPstep = (1.0f / 60);
static const float kLf0Min = 5.7813597f; /* log2(55) */
static const float kSrcTop = 7600.0f;
enum { kSrcNh = 138 }; /* harmonics at the lowest pitch */

/* Pitch from the class scores: best class, refined by the weighted mean of
 * the classes within 4 of it. Returns Hz. */
static float PitchOf(const float* s) {
  int b = 0;
  for (int i = 1; i < kPbins; i++)
    if (s[i] > s[b]) b = i;
  int lo = b - 4 < 0 ? 0 : b - 4, hi = b + 4 > kPbins - 1 ? kPbins - 1 : b + 4;
  float sw = 0, sx = 0;
  for (int i = lo; i <= hi; i++) {
    float w = expf(s[i] - s[b]);
    sw += w;
    sx += w * (kLf0Min + kPstep * (float)i);
  }
  return exp2f(sx / sw);
}

/* One hop of the harmonic source at pitch f0 (gliding from the previous
 * frame's pitch), then its windowed spectrum over the last 640 samples. */
static void SourceStep(Escher* m, float f0, Cpx* e_spec) {
  Cpx tm[kAwin];
  float prev = m->src_prev < 0 ? f0 : m->src_prev;
  memmove(m->srcbuf, m->srcbuf + kHop, sizeof(float) * (kAwin - kHop));
  for (int i = 0; i < kHop; i++) {
    float fs = prev + (f0 - prev) * (float)(i + 1) / kHop;
    m->src_ph += 2.0 * M_PI * fs / 16000.0;
    if (m->src_ph >= 2.0 * M_PI) m->src_ph -= 2.0 * M_PI;
    int nh = 0;
    while (nh < kSrcNh && (float)(nh + 1) * fs < kSrcTop) nh++;
    /* sum of cos(k ph), k = 1..nh, by rotating a unit vector */
    double c1 = cos(m->src_ph), s1 = sin(m->src_ph), c = 1, sn = 0, acc = 0;
    for (int k = 1; k <= nh; k++) {
      double t = c * c1 - sn * s1;
      sn = sn * c1 + c * s1;
      c = t;
      acc += c;
    }
    m->srcbuf[kAwin - kHop + i] =
        (float)acc * (4.0f / kAwin); /* a steady partial peaks at 1 */
  }
  m->src_prev = f0;
  for (int i = 0; i < kAwin; i++) {
    tm[i].re = m->srcbuf[i] * m->win[i];
    tm[i].im = 0;
  }
  Fft(&m->f640, tm, e_spec, 0);
}

static void DecReset(Escher* m) {
  memset(m->srcbuf, 0, sizeof m->srcbuf);
  m->src_ph = 0;
  m->src_prev = -1;
  m->rng = 1;
  memset(m->dhist, 0, sizeof m->dhist);
  memset(m->ola, 0, sizeof m->ola);
  m->d_skip = kAwin / kHop - 1;
  for (int i = 0; i < m->dn1; i++)
    memset(m->db1[i].hist, 0, sizeof(float) * kDwk * m->ddim);
  for (int i = 0; i < m->dn2; i++)
    memset(m->db2[i].hist, 0, sizeof(float) * kDwk * m->ddim2);
}

enum { kDmax = 4 }; /* frames decoded at a time, at most */
/* n frames of kNv values and kNc log10 SNRs -> speech. */
static int DecodeFrames(Escher* m, const float* sym, const float* csi, int n,
                        float* out) {
  int d1 = m->ddim, d = m->ddim2, nout = 0, nh = n * kRatio;
  float *lat = m->dwork, *xs = lat + (size_t)kDmax * d1,
        *work = xs + (size_t)kDmax * kRatio * d;
  float* o = m->scratch + 3 * (size_t)m->big * (m->mult + 2) + 2 * m->big;
  Cpx spec[kAwin], tm[kAwin];
  for (int f = 0; f < n; f++) {
    memmove(m->dhist[0], m->dhist[1], sizeof(float) * 2 * 3 * kNc);
    memcpy(m->dhist[2], sym + f * 2 * kNc, sizeof(float) * 2 * kNc);
    for (int i = 0; i < kNc; i++)
      m->dhist[2][2 * kNc + i] = 0.5f * csi[f * kNc + i];
    for (int t = 0; t < 3; t++)
      Matvec(m->d_inp + (size_t)t * d1 * 3 * kNc, t == 0 ? m->d_inpb : NULL,
             m->dhist[t], lat + (size_t)f * d1, d1, 3 * kNc);
  }
  for (int i = 0; i < m->dn1; i++) BlockSteps(&m->db1[i], lat, n, work);
  for (int f = 0; f < n; f++)
    for (int h = 0; h < kRatio; h++)
      Matvec(m->d_up + (size_t)h * d * d1, m->d_upb, lat + (size_t)f * d1,
             xs + (size_t)(f * kRatio + h) * d, d, d1);
  for (int i = 0; i < m->dn2; i++) BlockSteps(&m->db2[i], xs, nh, work);
  for (int h = 0; h < nh; h++) {
    float* x = xs + (size_t)h * d;
    Layernorm(m->d_nw, m->d_nb, x, m->scratch, d);
    Matvec(m->d_out, m->d_outb, m->scratch, o, 2 * kNbin, d);
    /* Voiced frame: harmonics from the source,
     * and the first head keeps its magnitudes but gets random phases, so
     * it adds noise only. Unvoiced: the first head alone. */
    float vs = 0;
    int voiced = 0;
    Matvec(m->d_voi, m->d_voib, m->scratch, &vs, 1, d);
    voiced = vs > 0;
    for (int k = 0; k < kNbin; k++) {
      float mag = expf(o[k] > 7.0f ? 7.0f : o[k]) - 1e-2f, ph = o[kNbin + k];
      if (voiced && m->rng) {
        m->rng = m->rng * 1664525u + 1013904223u;
        if (!m->rng) m->rng = 1;
        ph += (float)(m->rng >> 8) * (float)(2.0 * M_PI / 16777216.0);
      }
      spec[k].re = mag * cosf(ph);
      spec[k].im = mag * sinf(ph);
    }
    Cpx e_spec[kAwin];
    float* q = m->hq;
    Matvec(m->d_pit, m->d_pitb, m->scratch, q + 2 * kNbin, kPbins, d);
    SourceStep(m, PitchOf(q + 2 * kNbin),
               e_spec); /* always: keeps the phase running */
    if (voiced) {
      Matvec(m->d_hout, m->d_houtb, m->scratch, q, 2 * kNbin, d);
      for (int k = 0; k < kNbin; k++) {
        float g = expf(q[k] > 7.0f ? 7.0f : q[k]) - 1e-2f;
        float gr = g * cosf(q[kNbin + k]), gi = g * sinf(q[kNbin + k]);
        spec[k].re += gr * e_spec[k].re - gi * e_spec[k].im;
        spec[k].im += gr * e_spec[k].im + gi * e_spec[k].re;
      }
    }
    spec[0].im = 0;
    spec[kAwin / 2].im = 0;
    for (int k = 1; k < kAwin / 2; k++) {
      spec[kAwin - k].re = spec[k].re;
      spec[kAwin - k].im = -spec[k].im;
    }
    Fft(&m->f640, spec, tm, 1);
    for (int i = 0; i < kAwin; i++)
      m->ola[i] += tm[i].re * m->win[i] * (0.5f / kAwin);
    if (m->d_skip > 0)
      m->d_skip--;
    else {
      memcpy(out + nout, m->ola, sizeof(float) * kHop);
      nout += kHop;
    }
    memmove(m->ola, m->ola + kHop, sizeof(float) * (kAwin - kHop));
    memset(m->ola + kAwin - kHop, 0, sizeof(float) * kHop);
  }
  return nout;
}

int EscherDecodeFrame(Escher* m, const float* sym, const float* csi,
                      float* out) {
  return DecodeFrames(m, sym, csi, 1, out);
}

void EscherDecoderNoise(Escher* m, int on) { m->rng = on ? 1 : 0; }

/* --------------------------------------------------------------- callsign */
#include "ident.inc"

/* ------------------------------------------------------------ transmitter */
static void SignalTables(Escher* m) {
  m->basis = malloc(sizeof(float) * kNb * 2 * kH);
  for (int k = 0; k < kNb; k++)
    for (int n = 0; n < 2 * kH; n++)
      m->basis[k * 2 * kH + n] =
          (float)(sin(M_PI * (n + 0.5) / (2 * kH)) * sqrt(2.0 / kH) *
                  cos(M_PI / kH * (n + 0.5 + kH / 2) * (kKlow + k + 0.5)));
  for (int j = 0; j < kSup; j++) {
    int v = 0;
    for (int i = 0; i < 3; i++) {
      char c = kPhex[3 * j + i];
      v = v * 16 + (c <= '9' ? c - '0' : c - 'a' + 10);
    }
    for (int i = 0; i < kNp; i++)
      m->pil[j][i] = 1.0f - 2.0f * (float)(v >> (11 - i) & 1);
  }
  int n = 0;
  for (int k = 0; k < kNb; k++) {
    int p = 0;
    for (int i = 0; i < kNp; i++) p |= kPb[i] == k;
    if (!p) m->vb[n++] = k;
  }
  for (int i = 0; i < kUsed; i++) m->used[i * kNv / kUsed] = 1;
  /* Low-pass after the limiter: 1 up to 2700 Hz, 0 from 3600 Hz, a raised
   * cosine in between, as a symmetric filter. */
  float sum = 0;
  for (int i = -kLpHalf; i <= kLpHalf; i++) {
    double s = 0;
    for (int f = 0; f < 3600; f++) {
      double x = f + 0.5,
             g = x < 2700 ? 1 : 0.5 * (1 + cos(M_PI * (x - 2700) / 900));
      s += 2 * g * cos(2 * M_PI * x * i / kFs) / kFs;
    }
    m->lp[i + kLpHalf] =
        (float)(s * (0.5 + 0.5 * cos(M_PI * i / (kLpHalf + 1))));
    sum += m->lp[i + kLpHalf];
  }
  for (int i = 0; i <= 2 * kLpHalf; i++) m->lp[i] /= sum;
}

void EscherTxReset(Escher* m) {
  EncReset(m);
  memset(m->tail, 0, sizeof m->tail);
  memset(m->lphist, 0, sizeof m->lphist);
  m->sfill = 0;
  m->tx_frame = 0;
  m->plast = 0;
}

static void Send(Escher* m, const float* v, float* out) {
  float x[kNb] = {0}, p[2 * kH];
  double s = 0;
  for (int i = 0; i < kNv; i++)
    if (m->used[i]) s += (double)v[i] * v[i];
  float g = (float)sqrt((kNv - kNdata) / (s + 1e-9));
  for (int i = 0; i < kNv; i++)
    if (m->used[i]) x[m->vb[i]] = v[i] * g;
  for (int i = 0; i < kNdata; i++)
    x[m->vb[kData[i]]] = m->id_bits[(m->tx_frame * kNdata + i) % 160];
  for (int i = 0; i < kNp; i++) x[kPb[i]] = m->pil[m->tx_frame % kSup][i];
  memcpy(p, m->tail, sizeof m->tail);
  memset(p + kH, 0, sizeof(float) * kH);
  const float a = (float)sqrt((double)kH / kNb); /* to 1 radian rms */
  for (int k = 0; k < kNb; k++) {
    if (x[k] == 0) continue;
    const float *b = m->basis + k * 2 * kH, c = a * x[k];
    for (int n = 0; n < 2 * kH; n++) p[n] += c * b[n];
  }
  memcpy(m->tail, p + kH, sizeof m->tail);
  const float hz = (float)(kFs / (2 * M_PI));
  for (int n = 0; n < kH; n++) {
    float f = (p[n] - m->plast) * hz;
    m->plast = p[n];
    memmove(m->lphist, m->lphist + 1, sizeof(float) * 2 * kLpHalf);
    m->lphist[2 * kLpHalf] = f > kLimit ? kLimit : f < -kLimit ? -kLimit : f;
    out[n] = Dot(m->lp, m->lphist, 2 * kLpHalf + 1);
  }
  m->tx_frame++;
}

int EscherTx(Escher* m, const float* speech, int n, float* out) {
  int nout = 0;
  float v[kNv];
  while (n > 0) {
    int k = kEscherSpeechFrame - m->sfill;
    if (k > n) k = n;
    memcpy(m->sbuf + m->sfill, speech, sizeof(float) * (size_t)k);
    m->sfill += k;
    speech += k;
    n -= k;
    if (m->sfill == kEscherSpeechFrame) {
      EscherEncodeFrame(m, m->sbuf, v);
      Send(m, v, out + nout);
      nout += kH;
      m->sfill = 0;
    }
  }
  return nout;
}

int EscherTxEnd(Escher* m, float* out) {
  float z[kEscherSpeechFrame] = {0};
  int n = 0;
  if (m->sfill) n += EscherTx(m, z, kEscherSpeechFrame - m->sfill, out);
  for (int i = 0; i < 10; i++) n += EscherTx(m, z, kEscherSpeechFrame, out + n);
  return n;
}

void EscherFm(const float* f, int n, double* phase, float* iq) {
  double p = *phase;
  for (int i = 0; i < n; i++) {
    p += f[i] * (2 * M_PI / kFs);
    if (p > M_PI)
      p -= 2 * M_PI;
    else if (p < -M_PI)
      p += 2 * M_PI;
    iq[2 * i] = (float)cos(p);
    iq[2 * i + 1] = (float)sin(p);
  }
  *phase = p;
}

/* --------------------------------------------------------------- receiver */
#include "rx.inc"

/* ------------------------------------------------------------- open/close */
/* The tables of a weights file, as n floats in a row. */
static int ReadTables(FILE* f, float* w, size_t n) {
  int32_t count, t[3];
  if (fread(&count, 4, 1, f) != 1) return 0;
  for (; count > 0; count--) {
    if (fread(t, 4, 3, f) != 3 || t[0] < 1 || t[1] < 1 ||
        (size_t)t[0] > n / (size_t)t[1])
      return 0;
    size_t rows = (size_t)t[0], cols = (size_t)t[1], k = rows * cols;
    if (t[2] == 32) {
      if (fread(w, 4, k, f) != k) return 0;
    } else if (t[2] == 8) {
      float* scale = malloc(4 * rows);
      int8_t* q = malloc(k);
      int ok = scale && q && fread(scale, 4, rows, f) == rows &&
               fread(q, 1, k, f) == k;
      for (size_t i = 0; ok && i < k; i++) w[i] = scale[i / cols] * (float)q[i];
      free(scale);
      free(q);
      if (!ok) return 0;
    } else
      return 0;
    w += k;
    n -= k;
  }
  return n == 0;
}

Escher* EscherOpen(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) return NULL;
  int32_t h[10], nb, rank[kNbank];
  /* version 3 (Escher Lite): one more number, the decoder's width at 100
   * frames/s */
  int32_t d2 = 0;
  if (fread(h, 4, 10, f) != 10 || memcmp(h, "ESCH", 4) ||
      (h[1] != 2 && h[1] != 3) || (h[1] == 3 && fread(&d2, 4, 1, f) != 1) ||
      fread(&nb, 4, 1, f) != 1 || nb != kNbank ||
      fread(rank, 4, kNbank, f) != kNbank) {
    fclose(f);
    return NULL;
  }
  Escher* m = calloc(1, sizeof *m);
  m->edim = h[2];
  m->en1 = h[3];
  m->en2 = h[4];
  m->ddim = h[5];
  m->dn1 = h[6];
  m->dn2 = h[7];
  m->mult = h[8];
  m->delay = h[9];
  m->ddim2 = d2 ? d2 : m->ddim;
  size_t e = (size_t)m->edim, d1 = (size_t)m->ddim, d = (size_t)m->ddim2,
         u = (size_t)m->mult, smooth = 0;
  for (int i = 0; i < kNbank; i++) smooth += (size_t)rank[i] * (kNcar + 1);
  size_t eb = e * (kDwk + 5) + 2 * e * e * u + e * u,
         db1 = d1 * (kDwk + 5) + 2 * d1 * d1 * u + d1 * u,
         db = d * (kDwk + 5) + 2 * d * d * u + d * u;
  size_t n = 3 * e * kNfeat + e + (size_t)(m->en1 + m->en2) * eb + 3 * e * e +
             e + 2 * e + 2 * kNc * e + 2 * kNc + 3 * d1 * 3 * kNc + d1 +
             (size_t)m->dn1 * db1 + (size_t)m->dn2 * db + 3 * d * d1 + d +
             2 * d + 2 * kNbin * d + 2 * kNbin +
             (kPbins + 2 * kNbin + 1) * (d + 1) + smooth;
  m->weights = malloc(n * sizeof(float));
  if (!m->weights || !ReadTables(f, m->weights, n)) {
    fclose(f);
    free(m->weights);
    free(m);
    return NULL;
  }
  fclose(f);
  const float* p = m->weights;
  m->e_inp = Take(&p, 3 * e * kNfeat);
  m->e_inpb = Take(&p, e);
  m->eb1 = calloc((size_t)m->en1, sizeof(Block));
  for (int i = 0; i < m->en1; i++) BlockInit(&m->eb1[i], &p, m->edim, m->mult);
  m->e_down = Take(&p, 3 * e * e);
  m->e_downb = Take(&p, e);
  m->eb2 = calloc((size_t)m->en2, sizeof(Block));
  for (int i = 0; i < m->en2; i++) BlockInit(&m->eb2[i], &p, m->edim, m->mult);
  m->e_nw = Take(&p, e);
  m->e_nb = Take(&p, e);
  m->e_out = Take(&p, 2 * kNc * e);
  m->e_outb = Take(&p, 2 * kNc);
  m->d_inp = Take(&p, 3 * d1 * 3 * kNc);
  m->d_inpb = Take(&p, d1);
  m->db1 = calloc((size_t)m->dn1, sizeof(Block));
  for (int i = 0; i < m->dn1; i++) BlockInit(&m->db1[i], &p, m->ddim, m->mult);
  m->d_up = Take(&p, 3 * d * d1);
  m->d_upb = Take(&p, d);
  m->db2 = calloc((size_t)m->dn2, sizeof(Block));
  for (int i = 0; i < m->dn2; i++) BlockInit(&m->db2[i], &p, m->ddim2, m->mult);
  m->d_nw = Take(&p, d);
  m->d_nb = Take(&p, d);
  m->d_out = Take(&p, 2 * kNbin * d);
  m->d_outb = Take(&p, 2 * kNbin);
  m->d_pit = Take(&p, kPbins * d);
  m->d_pitb = Take(&p, kPbins);
  m->d_hout = Take(&p, 2 * kNbin * d);
  m->d_houtb = Take(&p, 2 * kNbin);
  m->d_voi = Take(&p, d);
  m->d_voib = Take(&p, 1);
  m->hq = calloc(2 * kNbin + kPbins, sizeof(float));
  size_t big = d > e ? d : e;
  if (d1 > big) big = d1;
  m->big = (int)big;
  m->scratch = calloc(3 * big * (u + 2) + 3 * big + 2 * kNbin, sizeof(float));
  m->e3 = calloc(3 * e, sizeof(float));
  m->dwork =
      calloc(kDmax * d1 + kDmax * kRatio * d + kDmax * kRatio * big * (2 + u),
             sizeof(float));
  FftInit(&m->f640, kAwin);
  for (int i = 0; i < kAwin; i++)
    m->win[i] = (float)(0.5 - 0.5 * cos(2.0 * M_PI * i / kAwin));
  SignalTables(m);
  EscherTxSetId(m, "", "");
  EscherTxReset(m);
  DecReset(m);
  RxOpen(m, p, rank);
  return m;
}

void EscherClose(Escher* m) {
  if (!m) return;
  RxClose(m);
  for (int i = 0; i < m->en1; i++) free(m->eb1[i].hist);
  for (int i = 0; i < m->en2; i++) free(m->eb2[i].hist);
  for (int i = 0; i < m->dn1; i++) free(m->db1[i].hist);
  for (int i = 0; i < m->dn2; i++) free(m->db2[i].hist);
  free(m->eb1);
  free(m->eb2);
  free(m->db1);
  free(m->db2);
  FftFree(&m->f640);
  free(m->basis);
  free(m->hq);
  free(m->scratch);
  free(m->e3);
  free(m->dwork);
  free(m->weights);
  free(m);
}

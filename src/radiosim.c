/* Simulated radio link and narrow FM voice (see radiosim.h). MIT license. */
#include "radiosim.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define FS 24000
#define NOSC 32
#define NSLOW 12
#define PLEN 31               /* a pulse, as the receiver's filter leaves it */
#define EVERY 8               /* the gain is worked out every so many samples */

struct radiosim {
    uint32_t rng;             /* noise */
    double cosa[NOSC], ph[NOSC], sf[NSLOW], sp[NSLOW], tune, line;
    float pulse[PLEN], tail[2 * PLEN];
    float g0[2], g1[2];
    int n;
    long t;
};

static uint32_t next(uint32_t *r) { *r ^= *r << 13; *r ^= *r >> 17; *r ^= *r << 5; return *r; }
static double uni(uint32_t *r) { return (next(r) + 0.5) / 4294967296.0; }
static void gauss(uint32_t *r, float s, float *a, float *b) {
    double m = s * sqrt(-2 * log(uni(r))), p = 2 * M_PI * uni(r);
    *a = (float)(m * cos(p)); *b = (float)(m * sin(p));
}
static double window(int i, int n) { return 0.42 - 0.5 * cos(2 * M_PI * (i + 1) / (n + 1)) + 0.08 * cos(4 * M_PI * (i + 1) / (n + 1)); }

radiosim_t *radiosim_open(unsigned seed) {
    radiosim_t *s = calloc(1, sizeof *s);
    s->rng = seed * 2654435761u + 1;
    for (int i = 0; i < NOSC; i++) { s->cosa[i] = cos(2 * M_PI * (i + uni(&s->rng)) / NOSC); s->ph[i] = 2 * M_PI * uni(&s->rng); }
    for (int i = 0; i < NSLOW; i++) { s->sf[i] = 0.1 + 0.9 * uni(&s->rng); s->sp[i] = 2 * M_PI * uni(&s->rng); }
    double e = 0;
    for (int i = 0; i < PLEN; i++) {
        double x = 2.0 * 9500 / FS * (i - PLEN / 2);
        s->pulse[i] = (float)(window(i, PLEN) * (x == 0 ? 1 : sin(M_PI * x) / (M_PI * x)));
        e += s->pulse[i] * s->pulse[i];
    }
    for (int i = 0; i < PLEN; i++) s->pulse[i] /= (float)sqrt(e);
    s->g1[0] = 1;
    return s;
}

void radiosim_close(radiosim_t *s) { free(s); }

static void level(radiosim_t *s, const radiosim_set_t *c, float *g) {
    double re = 1, im = 0, a = 1, dt = (double)EVERY / FS;
    if (c->fade_hz > 0) {
        re = im = 0;
        for (int i = 0; i < NOSC; i++) { re += cos(s->ph[i]); im += sin(s->ph[i]); }
        re /= sqrt(NOSC); im /= sqrt(NOSC);
    }
    for (int i = 0; i < NOSC; i++) s->ph[i] = fmod(s->ph[i] + 2 * M_PI * c->fade_hz * s->cosa[i] * dt, 2 * M_PI);
    double h = 0;
    for (int i = 0; i < NSLOW; i++) { s->sp[i] = fmod(s->sp[i] + 2 * M_PI * s->sf[i] * dt, 2 * M_PI); h += sin(s->sp[i]); }
    if (c->hills) a = pow(10, 6 * h * sqrt(2.0 / NSLOW) / 20) / 1.61;       /* mean power 1 */
    if (c->gaps && s->t % FS < FS / 5) a = 0;
    g[0] = (float)(a * re); g[1] = (float)(a * im);
}

void radiosim_run(radiosim_t *s, const radiosim_set_t *c, float *iq, int n) {
    const float p = FS / powf(10, c->cn0_db / 10), sd = sqrtf(p / 2);
    for (int i = 0; i < n; i++) {
        if (s->n == 0) { memcpy(s->g0, s->g1, sizeof s->g0); level(s, c, s->g1); }
        float f = (float)(s->n + 1) / EVERY, a, b;
        float gr = s->g0[0] + f * (s->g1[0] - s->g0[0]), gi = s->g0[1] + f * (s->g1[1] - s->g0[1]);
        s->n = (s->n + 1) % EVERY; s->t++;
        s->tune += 2 * M_PI * c->tuning_hz / FS;
        if (s->tune > M_PI) s->tune -= 2 * M_PI; else if (s->tune < -M_PI) s->tune += 2 * M_PI;
        float cr = (float)cos(s->tune), ci = (float)sin(s->tune), hr = gr * cr - gi * ci, hi = gr * ci + gi * cr;
        float x = iq[2 * i], y = iq[2 * i + 1];
        gauss(&s->rng, sd, &a, &b);
        s->line += 120.0 / FS;
        if (s->line >= 1) s->line -= 1;
        if (c->noise == 2 && s->line < 0.12) { a *= 10.05f; b *= 10.05f; }     /* 1 ms of 20 dB more noise, 120 times a second */
        if (c->noise == 1 && uni(&s->rng) < 50.0 / FS) {                       /* energy 30 dB over that of 1 ms of noise */
            float u, v;
            gauss(&s->rng, sqrtf(p / 2 * 24 * 1000), &u, &v);
            for (int k = 0; k < PLEN; k++) { s->tail[2 * k] += u * s->pulse[k]; s->tail[2 * k + 1] += v * s->pulse[k]; }
        }
        iq[2 * i] = x * hr - y * hi + a + s->tail[0]; iq[2 * i + 1] = x * hi + y * hr + b + s->tail[1];
        memmove(s->tail, s->tail + 2, sizeof(float) * 2 * (PLEN - 1));
        s->tail[2 * PLEN - 2] = s->tail[2 * PLEN - 1] = 0;
    }
}

void radiosim_spectrum(const float *iq, float *db) {
    enum { N = 1024 };
    double P[N] = {0}, e = 0;
    for (int part = 0; part < 3; part++) {                  /* three half-overlapping pieces */
        static float re[N], im[N];
        for (int i = 0; i < N; i++) {
            unsigned r = 0;
            for (int b = 0; b < 10; b++) r |= ((unsigned)i >> b & 1) << (9 - b);
            float w = (float)(0.5 - 0.5 * cos(2 * M_PI * i / N));
            re[r] = iq[2 * (part * 512 + i)] * w; im[r] = iq[2 * (part * 512 + i) + 1] * w;
            if (!part) e += w;
        }
        for (int len = 2; len <= N; len *= 2)
            for (int k = 0; k < len / 2; k++) {
                float c = (float)cos(2 * M_PI * k / len), s = (float)-sin(2 * M_PI * k / len);
                for (int i = k; i < N; i += len) {
                    int j = i + len / 2;
                    float x = re[j] * c - im[j] * s, y = re[j] * s + im[j] * c;
                    re[j] = re[i] - x; im[j] = im[i] - y; re[i] += x; im[i] += y;
                }
            }
        for (int i = 0; i < N; i++) P[(i + N / 2) % N] += re[i] * re[i] + im[i] * im[i];
    }
    for (int i = 0; i < N / 2; i++) db[i] = (float)(10 * log10((P[2 * i] + P[2 * i + 1]) / 3 / (e * e) + 1e-12));
}

/* -------------------------------------------------------------- FM voice */
#define DRIVE 2.1f           /* limiter at this many times the tracked level, which runs above the average */
#define NA 201                /* audio filter, at 16 kHz */
#define NR 241                /* 16 -> 24 kHz, at 48 kHz */
#define NI 97                 /* receive filter, at 24 kHz */
#define ND 601                /* de-emphasis and 24 -> 16 kHz, at 48 kHz */

struct fmvoice {
    float a[NA], ah[NA], r[NR], rh[NR], i[NI], ih[2 * NI], d[2][ND], dh[ND];
    double ph, dev;
    float pow, pr, pi;
    int rp, dp;
};

/* Symmetric filter with the gain g(f) at sample rate fs */
static void design(float *h, int n, double fs, double (*g)(double)) {
    for (int i = 0; i < n; i++) {
        double s = 0;
        for (int f = 0; f < fs / 2; f += 5) s += 2 * g(f + 2.5) * cos(2 * M_PI * (f + 2.5) * (i - n / 2) / fs) * 5 / fs;
        h[i] = (float)(s * window(i, n));
    }
}
static double g_tx(double f) { return f > 300 && f < 3000 ? f / 1000 : 0; }
static double g_up(double f) { return f < 4000 ? 3 : 0; }
static double g_if(double f) { return f < 6000; }
static double g_if5(double f) { return f < 7500; }
static double g_rx(double f) { return f > 300 && f < 3000 ? 2 * 1000 / f : 0; }
static double g_flat(double f) { return f > 100 && f < 4500 ? 2 : 0; }

static float run(const float *h, float *hist, int n, float x) {
    memmove(hist, hist + 1, sizeof(float) * (size_t)(n - 1));
    hist[n - 1] = x;
    float s = 0;
    for (int i = 0; i < n; i++) s += h[i] * hist[i];
    return s;
}

fmvoice_t *fmvoice_open(float deviation) {
    fmvoice_t *f = calloc(1, sizeof *f);
    f->dev = deviation;
    design(f->a, NA, 16000, g_tx); design(f->r, NR, 48000, g_up); design(f->i, NI, 24000, deviation > 3000 ? g_if5 : g_if);
    design(f->d[0], ND, 48000, g_rx); design(f->d[1], ND, 48000, g_flat);
    f->pow = 0.002f;
    return f;
}
void fmvoice_close(fmvoice_t *f) { free(f); }

void fmvoice_tx(fmvoice_t *f, const float *x, int n, float *iq) {
    int k = 0;
    for (int i = 0; i < n; i++) {
        float y = run(f->a, f->ah, NA, x[i]), p = y * y;
        f->pow += (p - f->pow) * (p > f->pow ? 1.0f / 8000 : 1.0f / 48000);
        if (f->pow < 1e-6f) f->pow = 1e-6f;
        y /= DRIVE * sqrtf(f->pow);
        y = y > 1 ? 1 : y < -1 ? -1 : y;
        for (int u = 0; u < 3; u++) {
            memmove(f->rh, f->rh + 1, sizeof(float) * (NR - 1));
            f->rh[NR - 1] = u ? 0 : y;
            if (f->rp ^= 1) {
                float s = 0;
                for (int j = 0; j < NR; j++) s += f->r[j] * f->rh[j];
                f->ph = fmod(f->ph + 2 * M_PI * f->dev * s / FS, 2 * M_PI);
                iq[2 * k] = (float)cos(f->ph); iq[2 * k + 1] = (float)sin(f->ph); k++;
            }
        }
    }
}

void fmvoice_rx(fmvoice_t *f, const float *iq, int n, float *out, int flat) {
    int k = 0;
    for (int i = 0; i < n; i++) {
        float re = run(f->i, f->ih, NI, iq[2 * i]), im = run(f->i, f->ih + NI, NI, iq[2 * i + 1]);
        float w = atan2f(im * f->pr - re * f->pi, re * f->pr + im * f->pi) * (float)(FS / (2 * M_PI * f->dev));
        f->pr = re; f->pi = im;
        for (int u = 0; u < 2; u++) {
            memmove(f->dh, f->dh + 1, sizeof(float) * (ND - 1));
            f->dh[ND - 1] = u ? 0 : w;
            if (f->dp == 0) {
                float s = 0;
                for (int j = 0; j < ND; j++) s += f->d[flat][j] * f->dh[j];
                s *= flat ? 0.15f : DRIVE * sqrtf(f->pow);       /* as loud as it went in */
                out[k++] = s > 1 ? 1 : s < -1 ? -1 : s;
            }
            f->dp = (f->dp + 1) % 3;
        }
    }
}

/* ------------------------------------------------- an FM radio's loudspeaker */
struct fmradio {
    float i[NI], ih[2 * NI], pr, pi;
    double em, q[3][5], z[3][2];
};

/* Second-order section: low (or high) cut at fc with the given Q. */
static void section(double *q, double fc, double Q, int high) {
    double w = 2 * M_PI * fc / FS, al = sin(w) / (2 * Q), c = cos(w), a0 = 1 + al, b = high ? (1 + c) / 2 : (1 - c) / 2;
    q[0] = b / a0; q[1] = (high ? -2 : 2) * b / a0; q[2] = b / a0; q[3] = -2 * c / a0; q[4] = (1 - al) / a0;
}

fmradio_t *fmradio_open(void) {
    fmradio_t *f = calloc(1, sizeof *f);
    design(f->i, NI, 24000, g_if);
    section(f->q[0], 300, 0.7071, 1);
    section(f->q[1], 3000, 0.5412, 0); section(f->q[2], 3000, 1.3066, 0);
    return f;
}
void fmradio_close(fmradio_t *f) { free(f); }

void fmradio_rx(fmradio_t *f, const float *iq, int n, float *out) {
    const double k = 1 - exp(-2 * M_PI * 300 / FS);          /* de-emphasis: 6 dB per octave above 300 Hz */
    for (int i = 0; i < n; i++) {
        float re = run(f->i, f->ih, NI, iq[2 * i]), im = run(f->i, f->ih + NI, NI, iq[2 * i + 1]);
        double x = atan2f(im * f->pr - re * f->pi, re * f->pr + im * f->pi) * (FS / (2 * M_PI * 2500));
        f->pr = re; f->pi = im;
        x = f->em += k * (x - f->em);
        for (int s = 0; s < 3; s++) {
            const double *q = f->q[s];
            double y = q[0] * x + f->z[s][0];
            f->z[s][0] = q[1] * x - q[3] * y + f->z[s][1]; f->z[s][1] = q[2] * x - q[4] * y;
            x = y;
        }
        out[i] = (float)x;
    }
}

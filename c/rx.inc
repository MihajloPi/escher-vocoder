/* Receiver: finds and follows the signal by itself. Included by escher.c.
 * Search: the left-over carrier gives frequency and drift; the pilots,
 * correlated over about half a second, give frame timing and which way the
 * phase runs. Track: every 120 ms a 480 ms window is solved jointly for the
 * voice values, the carrier (level, phase, fading) and small timing and
 * frequency errors, starting from the previous window's answer. The pilots also
 * show what the transmitter's audio path did (deviation, filtering): that is
 * learned slowly and built into the signal model. */
#define WIN 16                /* frames in a tracking window */
#ifndef STEP
#define STEP 4                /* frames it advances, and hands over at a time (2: twice the work, 60 ms less delay) */
#endif
#define PART (STEP / 4.0)     /* the loops were tuned for steps of 4 frames */
#ifndef PASSES
#define PASSES 4              /* over a window that was nearly solved before */
#endif
#ifndef JOINT
#define JOINT 5               /* steps at most, for all values of a window together */
#endif
#define LEN ((WIN + 1) * H)
#define LO H                  /* samples LO..HI of a window are used */
#define HI (WIN * H)
#define LO3 (LO / 3)             /* the same at every third sample */
#define HI3 (HI / 3)
#define DEC 24                /* the carrier is estimated at 1 kHz */
#define NCAR ((WIN - 1) * H / DEC)
#define UPN 29                /* taps of the filter between a third of the rate and all of it */
#define NSHAPE 6              /* ways an audio path can bend the signal */
#define NF 32768              /* for filtering */
#define PER (SUP * H)
#define FCN 7680              /* carrier search */
#define FCNEAR 960            /* +-3 kHz */
#define FCM 2720              /* +-8.5 kHz */
#define FCX 40                /* room for drift */
#define FCW (2 * (FCM + FCX) + 1)  /* frequencies kept of a search spectrum */
#ifndef FCHOP
#define FCHOP 960             /* samples from one search spectrum to the next (480: twice the work, no better lock) */
#endif
#define FCROWS (30720 / FCHOP) /* spectra remembered: the longest search takes 29 */
#define THRESHOLD 5.6f
#ifndef EVERY
#define EVERY 4               /* frames between searches */
#endif
#define RXMAX ((40 + 1) * H)  /* longest stretch searched */
static const int SEARCH[2] = {20, 40};
static const double SPREAD[NSHAPE] = {0.4, 0.4, 0.08, 0.4, 0.2, 0.03};

typedef struct { float score, freq, rate; double start; int pol; } hit_t;

/* The k-th smallest of a (n values, reordered: those before k are not larger). */
static float kth(float *a, int n, int k) {
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        float p = a[(lo + hi) / 2];
        int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < p) i++;
            while (a[j] > p) j--;
            if (i <= j) { float t = a[i]; a[i++] = a[j]; a[j--] = t; }
        }
        if (k <= j) hi = j; else if (k >= i) lo = i; else break;
    }
    return a[k];
}

#include "audio.inc"

enum { LEN3 = LEN / 3, H3 = H / 3 };

typedef struct receiver {
    /* tables */
    rfft_t rlen, rper, rlow;
    float *low3;              /* a window at a third of the rate */
    fft_t f120;               /* for the values' shapes at a third of the rate (see synth3) */
    cpx pre4[H3 / 2], post4[H3 / 2];
    float win3[2 * H3];
    cpx g1[NB], gF[NB], gG[NB];   /* what each value is multiplied by: nothing, the audio path, the same a quarter turn on */
    float up[3][10], down[UPN], dcorr[NB], lp30[37];
    fft_t fnf, f480, fcn, fng;   /* fnf: only while the tables are made */
    cpx *filt3[2];            /* the first two for averages of 8 samples */
    cpx *filt[2];             /* low-passes: 12 and 60 Hz; only while the tables are made */
    int flen[2];
    cpx *pwave;               /* spectrum of the pilots' phase over one period */
    float pwave_ms;
    cpx *shape[NSHAPE];       /* over LEN/2 + 1 frequencies */
    int bin[NB], rank[NBANK];
    const float *bw[NBANK], *bu[NBANK];
    float hann480[480], hann1920[1920], prior[NB], q;
    uint8_t fre[NB], pilot[NB], both[NB];  /* to be solved for; pilot; either */
    /* stream */
    cpx *buf, *cln;           /* as received; with bursts of noise bridged */
    uint8_t *mk;              /* samples of a burst */
    long base, have, cap, done, upto;  /* cln is final before done, provisional up to upto */
    long next_search, tried;
    int locked;
    float now, usual;         /* how well the pilots fit in the last step, and normally */
    int gone;                 /* steps without a signal */
    int mute, over, proven, fresh; float vol;                /* see gate() */
    long ended;               /* where the last lock was lost */
    /* lock */
    int pol, first, tries, low, seen, solved;
    double ppm, fref, fat, rate, t0;
    long fr;
    double path[NSHAPE], pA[NSHAPE][NSHAPE], pb[NSHAPE];
    float quick, pc, pv;
    float x[WIN][NB], snr[WIN][NB];
    float cn0, blanked;
    double due;               /* where in the stream the next frame to be heard starts; < 0: no matter */
    /* work */
    cpx *w1, *w2, *w3, *w4;   /* NF each */
    cpx *z, *e, *g, *sp, *Hf;
    float *ph, *r, *tmp, *pow;
    uint8_t *bad;
    float *fcp;               /* search spectra of 80 ms each, every 20 ms, and where each starts in the stream (-1: none) */
    long fcat[FCROWS];
    int audio;                /* the stream is a radio's audio, not I/Q */
    audio_t au;
    double path0[NSHAPE], spread[NSHAPE];
    id_reader id;
    char call[12], grid[8];
    float vsnr;
} rx_t;

/* ------------------------------------------------------------- small parts */
static float median(float *a, int n) {
    float u = kth(a, n, n / 2);
    if (n & 1) return u;
    float l = a[0];
    for (int i = 1; i < n / 2; i++) if (a[i] > l) l = a[i];
    return 0.5f * (l + u);
}

/* Low-pass number f, as its transform over NF points. Uses w1 (NF long). */
static void make_filter(rx_t *r, int f, double fc, int n) {
    const fft_t *t = &r->fnf;
    double s = 0;
    double *h = malloc(sizeof(double) * (size_t)n);
    for (int i = 0; i < n; i++) {
        double a = 2 * fc / FS * (i - n / 2), c = a == 0 ? 1 : sin(M_PI * a) / (M_PI * a);
        h[i] = c * (0.5 - 0.5 * cos(2 * M_PI * i / (n - 1)));
        s += h[i];
    }
    memset(r->w1, 0, sizeof(cpx) * NF);
    for (int i = 0; i < n; i++) r->w1[i].re = (float)(h[i] / s / t->n);
    free(h);
    r->filt[f] = malloc(sizeof(cpx) * NF); r->flen[f] = n;
    fft(t, r->w1, r->filt[f], 0);
}

/* y at n positions p0, p0 + step, ...: band-limited interpolation. */
static void interpolate(const cpx *y, long ny, double p0, double step, int n, cpx *out) {
    static const float A = (float)(2 * M_PI / 17);
    float ck[16], sk[16];
    for (int k = 0; k < 16; k++) { ck[k] = cosf(A * (float)(k - 7)); sk[k] = sinf(A * (float)(k - 7)); }
    for (int i = 0; i < n; i++) {
        double p = p0 + step * i, fl = floor(p);
        long j = (long)fl;
        float f = (float)(p - fl), cf = cosf(A * f), sf = sinf(A * f), w[16], s = 0;
        if (f < 1e-6f) f = 1e-6f;
        if (f > 1 - 1e-6f) f = 1 - 1e-6f;
        for (int k = 0; k < 16; k++) {                       /* sinc times a raised cosine; common factors drop out */
            w[k] = (k & 1 ? 1.0f : -1.0f) / (f - (float)(k - 7)) * (1 + cf * ck[k] + sf * sk[k]);
            s += w[k];
        }
        cpx a = {0, 0};
        if (j >= 7 && j + 8 < ny) {
            const cpx *q = y + j - 7;
            for (int k = 0; k < 16; k++) { a.re += w[k] * q[k].re; a.im += w[k] * q[k].im; }
        } else for (int k = 0; k < 16; k++) {
            long l = j + k - 7;
            l = l < 0 ? 0 : l >= ny ? ny - 1 : l;
            a.re += w[k] * y[l].re; a.im += w[k] * y[l].im;
        }
        out[i].re = a.re / s; out[i].im = a.im / s;
    }
}

/* Noise per sample: median of the spectrum beyond 8 kHz from the middle. */
static float noise_floor(rx_t *r, const cpx *y, int n, float bad) {
    float P[480] = {0}, v[480];
    cpx a[480], b[480];
    int m = n / 480, k = 0;
    if (m < 1) return 1e-12f;
    float e = 0;
    for (int i = 0; i < 480; i++) e += r->hann480[i] * r->hann480[i];
    for (int j = 0; j < m; j++) {
        for (int i = 0; i < 480; i++) { a[i].re = y[j * 480 + i].re * r->hann480[i]; a[i].im = y[j * 480 + i].im * r->hann480[i]; }
        fft(&r->f480, a, b, 0);
        for (int i = 161; i < 320; i++) P[i] += b[i].re * b[i].re + b[i].im * b[i].im;
    }
    for (int i = 161; i < 320; i++) v[k++] = P[i];
    float f = median(v, k) / ((float)m * e) / (1 - bad);
    return f > 1e-12f ? f : 1e-12f;
}

#ifndef BLANK0
#define BLANK0 2              /* samples it skips when taking medians: of single samples, of averages of 12 */
#define BLANK1 9
#endif
/* Noise blanker: marks short bursts and bridges them with straight lines.
 * Returns the share of samples marked. */
static float blanker(rx_t *r, cpx *y, int n, uint8_t *bad) {
    const int B = 48, m = n / B;
    memset(bad, 0, (size_t)n);
    if (m < 15) return 0;
    float *a = r->tmp, *w = r->pow, mid[RXMAX / 48 + 1], lim[RXMAX / 48 + 1];
    for (int pass = 0; pass < 2; pass++) {
        int near = pass ? 15 : 5, grow = pass ? 4 : 1, nb = m - near + 1, l = near * B, until = -1;
        float k = pass ? 6.0f : 5.0f;
        if (!pass) for (int i = 0; i < n; i++) a[i] = sqrtf(y[i].re * y[i].re + y[i].im * y[i].im);
        else {                                                /* averages of 12 samples */
            double s = 0;
            for (int i = 0; i < 6; i++) s += (double)y[i].re * y[i].re + (double)y[i].im * y[i].im;
            for (int i = 0; i < n; i++) {                     /* s covers i-6 .. i+5 */
                int lo = i < 6 ? 0 : i - 6, hi = i + 6 > n ? n : i + 6;
                a[i] = (float)sqrt(s > 0 ? s / (hi - lo) : 0);
                if (i + 6 < n) s += (double)y[i + 6].re * y[i + 6].re + (double)y[i + 6].im * y[i + 6].im;
                if (i >= 6) s -= (double)y[i - 6].re * y[i - 6].re + (double)y[i - 6].im * y[i - 6].im;
            }
        }
        for (int b = 0; b < nb; b++) {
            const int by = pass ? BLANK1 : BLANK0, c = l / by; /* averages change slowly: a few tell enough */
            for (int i = 0; i < c; i++) w[i] = a[b * B + i * by];
            mid[b] = median(w, c);
            for (int i = 0; i < c; i++) w[i] = fabsf(a[b * B + i * by] - mid[b]);
            lim[b] = mid[b] + k * 1.48f * median(w, c);
        }
        for (int i = 0; i < n; i++) {
            int j = i / B - near / 2;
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
    if (!cnt || cnt > 0.4f * (float)n) { memset(bad, 0, (size_t)n); return 0; }
    for (int i = 0; i < n; i++) {
        if (!bad[i]) continue;
        int j = i;
        while (j < n && bad[j]) j++;                          /* i-1 and j are good, if they exist */
        cpx p = y[i > 0 ? i - 1 : j], q = y[j < n ? j : i - 1];
        for (int l = i; l < j; l++) {
            float f = (float)(l - i + 1) / (float)(j - i + 1);
            y[l].re = p.re + f * (q.re - p.re); y[l].im = p.im + f * (q.im - p.im);
        }
        i = j;
    }
    return (float)cnt / (float)n;
}

/* The blanker on the stream: each sample is looked at once, with CTX samples of
 * surroundings on either side, not again for every window it is part of. */
#define CTX 480
static void clean_to(rx_t *r, long s1) {
    if (s1 > r->have) s1 = r->have;
    if (s1 <= r->done || r->upto == r->have) return;
    long a = r->done - CTX < 0 ? 0 : r->done - CTX, b = r->have;
    if (b - a > RXMAX) a = b - RXMAX;
    if (a > r->done) {                                   /* too far behind: what is skipped stays as it was */
        memcpy(r->cln + r->done, r->buf + r->done, sizeof(cpx) * (size_t)(a - r->done));
        memset(r->mk + r->done, 0, (size_t)(a - r->done));
        r->done = a;
    }
    cpx *y = r->e;
    int n = (int)(b - a);
    memcpy(y, r->buf + a, sizeof(cpx) * (size_t)n);
    blanker(r, y, n, r->bad);
    memcpy(r->cln + r->done, y + (r->done - a), sizeof(cpx) * (size_t)(b - r->done));
    memcpy(r->mk + r->done, r->bad + (r->done - a), (size_t)(b - r->done));
    if (b - CTX > r->done) r->done = b - CTX;
    r->upto = b;
}


/* Sines and cosines of n angles of moderate size, eight and more at a time. */
static void sincos_all(const float *a, int n, float *s, float *c) {
    for (int i = 0; i < n; i++) {
        float x = 0.5f * (a[i] - 6.2831853f * rintf(a[i] * 0.15915494f)), y = x * x;
        float u = x * (1 + y * (-1.6666667e-1f + y * (8.3333333e-3f + y * (-1.9841270e-4f + y * (2.7557319e-6f - y * 2.5052108e-8f)))));
        float v = 1 + y * (-0.5f + y * (4.1666667e-2f + y * (-1.3888889e-3f + y * (2.4801587e-5f + y * (-2.7557319e-7f + y * 2.0876757e-9f)))));
        s[i] = 2 * u * v; c[i] = 1 - 2 * u * u;
    }
}

/* ------------------------------------------------------------------ search */
/* Power spectra of y, 1920 samples at a time, every FCHOP. y starts at sample
 * `at` of the stream. A spectrum of samples that will not change any more (before
 * `final`) is kept: the next search, 120 ms later, covers nearly the same stretch. */
static int spectra(rx_t *r, const cpx *y, int n, long at, long final, const float **row) {
    int nf = (n - 1920) / FCHOP + 1;
    for (int j = 0; j < nf; j++) {
        long pos = at + (long)j * FCHOP;
        int slot = (int)((pos / FCHOP) % FCROWS);
        float *P = r->fcp + (size_t)slot * FCW;
        row[j] = P;
        if (r->fcat[slot] == pos) continue;
        memset(r->w1, 0, sizeof(cpx) * FCN);
        for (int i = 0; i < 1920; i++) { r->w1[i].re = y[j * FCHOP + i].re * r->hann1920[i]; r->w1[i].im = y[j * FCHOP + i].im * r->hann1920[i]; }
        fft(&r->fcn, r->w1, r->w2, 0);
        for (int i = 0; i < FCW; i++) { cpx v = r->w2[(i - FCM - FCX + FCN) % FCN]; P[i] = v.re * v.re + v.im * v.im; }
        r->fcat[slot] = pos + 1920 <= final ? pos : -1;
    }
    return nf;
}

/* Frequency in the middle of the stretch and drift, from the carrier that is left:
 * within +-3 kHz (0) and anywhere (1). */
static void find_carrier(const float **row, int nf, float *freq, float *rate) {
    enum { M = 2 * FCM + 1 };
    static float s[M], c[M];
    static double cum[M + 1];
    const float df = (float)FS / FCN;
    float best[2] = {-1, -1};
    for (int d = -8; d <= 8; d++) {
        memset(c, 0, sizeof c);
        for (int j = 0; j < nf; j++) {
            const float *p = row[j] + FCX + (int)lrint(d * 15.0 * ((j - (nf - 1) / 2.0) * FCHOP / FS) / df);
            for (int i = 0; i < M; i++) c[i] += p[i];
        }
        cum[0] = 0;
        for (int i = 0; i < M; i++) {
            s[i] = 0;
            for (int k = i < 2 ? 0 : i - 2; k <= i + 2 && k < M; k++) s[i] += c[k] / 5;
            cum[i + 1] = cum[i] + s[i];
        }
        for (int w = 0; w < 2; w++) {                        /* near, and the whole range */
            const int m = w ? FCM : FCNEAR;
            int top = 0;
            float tv = -1;
            for (int i = FCM - m; i <= FCM + m; i++) {       /* it must stand out of its surroundings */
                int lo = i < 64 ? 0 : i - 64, hi = i + 65 > M ? M : i + 65;
                float v = s[i] * sqrtf(s[i] / (float)((cum[hi] - cum[lo]) / (hi - lo) + 1e-30));
                if (v > tv) { tv = v; top = i; }
            }
            if (s[top] > best[w]) { best[w] = s[top]; freq[w] = (float)(top - FCM) * df; rate[w] = (float)d * 15.0f; }
        }
    }
}

#define NG 4096               /* the carrier's slow part is worked out at 3 kHz */
static hit_t pilots_at(rx_t *r, const cpx *y, int n, float f0, float rate) {
    cpx *z = r->w3, *g = r->w4;
    hit_t best = {-1, 0, rate, 0, 1};
    for (int i = 0; i < n; i++) {
        double t = (i - n / 2.0) / FS, a = -2 * M_PI * (f0 * t + rate * t * t / 2);
        cpx w = {(float)cos(a), (float)sin(a)};
        z[i] = cmul(y[i], w);
    }
    /* Both carrier filters let through a few hundred Hz at most: averages of 8
     * samples (3 kHz) hold all of that, one short transform of them serves both
     * filters, and the samples between come from a curve through four points.
     * (The filters make up for what the averaging does to their band.) */
    static cpx av[NG], AV[NG];
    memset(av, 0, sizeof av);
    for (int j = 0; j < n / 8; j++) {
        cpx a = {0, 0};
        for (int i = 8 * j; i < 8 * j + 8; i++) a = cadd(a, z[i]);
        av[j] = a;
    }
    fft(&r->fng, av, AV, 0);
    for (int way = 0; way < 2; way++) {                      /* steady and fading carriers */
        static float acc[PER], c[PER], s2[PER];
        static cpx lo[NG], gl[NG];
        cpx C[PER / 2 + 1];
        for (int k = 0; k < NG; k++) lo[k] = cmul(AV[k], r->filt3[way][k]);
        fft(&r->fng, lo, gl, 1);
        const int half = r->flen[way] / 2, by = NF / NG;
        for (int i = 0; i < n; i++) {
            int p = i + half, j = p / by;
            float u = (float)(p % by) / by, u2 = u * u, u3 = u2 * u;
            float a0 = -0.5f * u3 + u2 - 0.5f * u, a1 = 1.5f * u3 - 2.5f * u2 + 1, a2 = -1.5f * u3 + 2 * u2 + 0.5f * u, a3 = 0.5f * u3 - 0.5f * u2;
            const cpx *q0 = &gl[(j - 1) & (NG - 1)], *q1 = &gl[j], *q2 = &gl[(j + 1) & (NG - 1)], *q3 = &gl[(j + 2) & (NG - 1)];
            g[i].re = a0 * q0->re + a1 * q1->re + a2 * q2->re + a3 * q3->re;
            g[i].im = a0 * q0->im + a1 * q1->im + a2 * q2->im + a3 * q3->im;
        }
        /* The phase the carrier leaves, folded over one period of the pilots.
         * Its slow part needs no filter: the pilots have nothing below 400 Hz,
         * and the match below is against them alone. */
        memset(acc, 0, sizeof acc);
        for (int i = 0; i < n; i++) acc[i % PER] += z[i].im * g[i].re - z[i].re * g[i].im;
        rfft(&r->rper, acc, C);
        for (int i = 0; i <= PER / 2; i++) { cpx p = {r->pwave[i].re, -r->pwave[i].im}; C[i] = cmul(C[i], p); }
        irfft(&r->rper, C, c);
        double sum = 0;
        int top = 0;
        for (int i = 0; i < PER; i++) { s2[i] = c[i] * c[i]; if (s2[i] > c[top] * c[top]) top = i; }
        const int low = PER * 9 / 10;
        kth(s2, PER, low);
        for (int i = 0; i < low; i++) sum += s2[i];
        float scale = 1.0f / ((float)sqrt(sum / low) * 1.27f + 1e-30f);
        float a = fabsf(c[(top + PER - 1) % PER]), b = fabsf(c[top]), d = fabsf(c[(top + 1) % PER]);
        if (b * scale > best.score) {
            best.score = b * scale;
            best.start = top + 0.5 * (a - d) / (a - 2 * b + d - 1e-12f);
            best.pol = c[top] > 0 ? 1 : -1;
        }
    }
    best.freq = f0 - rate * (float)n / 2 / FS;
    return best;
}

/* Both ranges, the better fit wins: another station's carrier further out must
 * not hide us, and one of our own sidebands must not pass for us. */
static hit_t acquire(rx_t *r, const cpx *y, int n, long at) {
    float f[2] = {0, 0}, d[2] = {0, 0};
    const float *row[FCROWS];
    int nf = spectra(r, y, n, at, r->base + r->done, row);
    find_carrier(row, nf, f, d);
    hit_t a = pilots_at(r, y, n, f[0], d[0]);
    if (f[1] == f[0] && d[1] == d[0]) return a;
    hit_t b = pilots_at(r, y, n, f[1], d[1]);
    return b.score > a.score ? b : a;
}

/* Best result over the stretches of signal that end at `end`. */
static int look(rx_t *r, long end, hit_t *h, long *at) {
    for (int s = 0; s < 2; s++) {
        long n = (SEARCH[s] + 1) * H, a = end - n;
        if (a < r->base) break;
        cpx *y = r->e;                                       /* scratch, RXMAX long */
        if (r->audio) {
            memcpy(y, r->buf + (a - r->base), sizeof(cpx) * (size_t)n);
            *h = acquire_audio(&r->au, &r->rper, y, (int)n);
        } else {
            clean_to(r, end - r->base);
            memcpy(y, r->cln + (a - r->base), sizeof(cpx) * (size_t)n);
            *h = acquire(r, y, (int)n, a);
        }
        if (h->score >= THRESHOLD) { h->start += (double)a; *at = a; return 1; }
    }
    return 0;
}

static double freq_at(const rx_t *r, double at) { return r->fref + r->rate * (at - r->fat) / FS; }

static void start(escher_t *m, long end, const hit_t *h, long at) {
    rx_t *r = m->rx;
    r->locked = 1; r->pol = h->pol; r->ppm = 0;
    r->fref = h->freq; r->fat = (double)at; r->rate = h->rate;
    r->t0 = h->start - PER;
    double from = (double)(at + 10 > end - (WIN + 2) * H ? at + 10 : end - (WIN + 2) * H);
    r->fr = (long)ceil((from - r->t0) / H);
    r->solved = 0; r->first = 1; r->tries = 0; r->low = 0; r->seen = 0;
    for (int i = 0; i < NSHAPE; i++) { r->path0[i] = 0; r->spread[i] = r->audio ? AUDIO_SPREAD[i] : SPREAD[i]; }
    if (r->audio) { audio_path(r->path0, (int)h->freq); r->fref = 0; }
    memcpy(r->path, r->path0, sizeof r->path); memset(r->pA, 0, sizeof r->pA); memset(r->pb, 0, sizeof r->pb);
    for (int i = 0; i < NSHAPE; i++) r->pA[i][i] = 1 / (r->spread[i] * r->spread[i]);
    r->quick = 6; r->pc = r->pv = 0; r->fresh = 1;
    id_reset(&r->id);
}

/* ------------------------------------------------------------------- track */
/* One window of I/Q at the frame times, tuned to zero, into z and bad. */
static void window(rx_t *r, float *s2) {
    double step = 1 + r->ppm, p0 = r->t0 + (double)r->fr * H * step - (double)r->base, a = p0 + LO * step, b = p0 + HI * step;
    long s0 = (long)a - 400, s1 = (long)b + 400;
    if (s0 < 0) s0 = 0;
    if (s1 > r->have) s1 = r->have;
    int n = (int)(s1 - s0);
    if (r->audio) {
        audio_t *q = &r->au;
        /* Both bands lie below 3 kHz: every third sample holds all of them. */
        interpolate(r->buf + s0, n, a - (double)s0, 3 * step, HI3 - LO3, r->z + LO3);
        if (r->first) q->level = loudness(q, r->z + LO3, HI3 - LO3, QUIET3);
        float g = (float)r->pol / q->level;
        memset(q->p0, 0, sizeof(float) * LEN3); memset(q->b0, 0, sizeof(float) * LEN3);
        for (int i = LO3; i < HI3; i++) { q->p0[i] = g * r->z[i].re; q->b0[i] = g * r->z[i].im; }
        r->blanked = 0; *s2 = 1;
        return;
    }
    uint8_t *bb = r->bad + LEN;                              /* marks on the stream, before resampling */
    clean_to(r, s1);
    memcpy(r->e, r->cln + s0, sizeof(cpx) * (size_t)n);
    memcpy(bb, r->mk + s0, (size_t)n);
    memset(r->z, 0, sizeof(cpx) * LEN); memset(r->bad, 0, LEN);
    interpolate(r->e, n, a - (double)s0, step, HI - LO, r->z + LO);
    int cnt = 0;
    for (int i = LO; i < HI; i++) {
        double p = p0 + i * step, t = (p + (double)r->base - r->fat) / FS, w = -2 * M_PI * (r->fref * t + r->rate * t * t / 2);
        long j = lrint(p) - s0;
        cpx c = {(float)cos(w), (float)sin(w)};
        r->bad[i] = bb[j < 0 ? 0 : j >= n ? n - 1 : j];
        cnt += r->bad[i];
        r->z[i] = cmul(r->z[i], c);
        if (r->pol < 0) r->z[i].im = -r->z[i].im;
    }
    long a0 = (long)(LO + r->t0 + (double)r->fr * H - (double)r->base);
    a0 = (a0 < 0 ? 0 : a0) - s0;
    if (a0 < 0) a0 = 0;
    r->blanked = (float)cnt / (HI - LO);
    *s2 = noise_floor(r, r->e + a0, n - (int)a0 < HI - LO ? n - (int)a0 : HI - LO, r->blanked);
}

/* Solve A x = b, A symmetric positive definite, small. */
static void solve(double A[NSHAPE][NSHAPE], const double *b, double *x) {
    double L[NSHAPE][NSHAPE] = {{0}}, y[NSHAPE];
    for (int i = 0; i < NSHAPE; i++) {
        for (int j = 0; j <= i; j++) {
            double s = A[i][j];
            for (int k = 0; k < j; k++) s -= L[i][k] * L[j][k];
            L[i][j] = i == j ? sqrt(s > 1e-12 ? s : 1e-12) : s / L[j][j];
        }
        y[i] = b[i];
        for (int k = 0; k < i; k++) y[i] -= L[i][k] * y[k];
        y[i] /= L[i][i];
    }
    for (int i = NSHAPE - 1; i >= 0; i--) {
        x[i] = y[i];
        for (int k = i + 1; k < NSHAPE; k++) x[i] -= L[k][i] * x[k];
        x[i] /= L[i][i];
    }
}

static double turning(const cpx *g, int k) {
    double re = 0, im = 0;
    for (int i = k; i < NCAR; i++) { re += g[i].re * g[i - k].re + g[i].im * g[i - k].im; im += g[i].im * g[i - k].re - g[i].re * g[i - k].im; }
    return atan2(im, re) / (2 * M_PI * k * DEC / FS);
}

/* ----------------------------------------------- one window of radio audio
 * All of it at every third sample, 8 kHz.
 * Phase that the values make behind the path, and the way back; the path is
 * folded into the values' shapes (see fold). */
static void synth3(const rx_t *r, const cpx *g, float x[WIN][NB], float *p);
static void analyse3(const rx_t *r, const cpx *g, const float *p, const uint8_t *which, float v[WIN][NB]);
static void model(escher_t *m, float x[WIN][NB], float *p) {
    const float gain = (float)sqrt((double)H / NB);
    synth3(m->rx, m->rx->gF, x, p);
    for (int i = 0; i < LEN3; i++) p[i] *= gain;
}
static void back(escher_t *m, const float *p, const uint8_t *which, float v[WIN][NB]) {
    const float gain = 3 * (float)sqrt((double)H / NB);     /* 3: a third of the samples */
    analyse3(m->rx, m->rx->gF, p, which, v);
    for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) v[t][k] *= gain;
}

/* Clicks: below its threshold an FM radio slips whole turns of phase. Finds
 * them in e (our band, radians) and writes what they add to our band and to
 * the band above into k and kb. which: values whose slots are left out of it.
 * lim0: median noise. */
static void unclick(escher_t *m, const float *e, const uint8_t *which, const float *h2, float lim0) {
    rx_t *r = m->rx;
    audio_t *a = &r->au;
    const float gain2 = (float)H / NB;
    double E = 0;
    int cnt = 0;
    for (int k = 0; k <= LEN3 / 2; k++) {
        a->T[k] = cmul(a->click[k], r->Hf[k]);
        E += (k == 0 || k == LEN3 / 2 ? 1.0 : 2.0) * (a->T[k].re * a->T[k].re + a->T[k].im * a->T[k].im) / LEN3;
    }
    if (which) { for (int k = 0; k < NB; k++) cnt += which[k]; E *= 1 - cnt * SLOT; }
    rfft(&r->rlow, e, a->E);
    memset(a->K, 0, sizeof(cpx) * (LEN3 / 2 + 1));
    const float lim = 0.5f + 6 * lim0 / (float)(3 * E);  /* 3 E: as counted over all samples */
    for (int round = 0; round < ROUNDS; round++) {
        for (int k = 0; k <= LEN3 / 2; k++) { a->V[k] = csub(a->E[k], cmul(a->K[k], a->T[k])); }
        if (which) {                                         /* take out what lies in those slots */
            float v[WIN][NB];
            irfft(&r->rlow, a->V, a->t);
            back(m, a->t, which, v);
            for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) v[t][k] /= h2[k] * gain2;
            model(m, v, a->t);
            rfft(&r->rlow, a->t, r->sp);
            for (int k = 0; k <= LEN3 / 2; k++) a->V[k] = csub(a->V[k], r->sp[k]);
        }
        for (int k = 0; k <= LEN3 / 2; k++) { cpx c = {a->T[k].re / (float)E, -a->T[k].im / (float)E}; a->V[k] = cmul(a->V[k], c); }
        irfft(&r->rlow, a->V, a->c);                         /* 1 where there is a click */
        float top = 0;
        for (int i = 0; i < LEN3; i++) {
            if (i < LO3 || i >= HI3 || a->n0[i] < 0.05f) a->c[i] = 0;        /* so little noise makes no clicks */
            else if (fabsf(a->c[i]) > top) top = fabsf(a->c[i]);
        }
        float need = 0.5f * top > lim ? 0.5f * top : lim;
        int found = 0;
        for (int i = LO3; i < HI3; i++) {
            float c = fabsf(a->c[i]);
            if (c <= need) continue;
            int ok = 1;
            for (int j = i - 8; j <= i + 8; j++) if (fabsf(a->c[j]) > c) { ok = 0; break; }
            if (ok) {                                        /* where between the samples */
                const float p = fabsf(a->c[i - 1]), d = fabsf(a->c[i + 1]), sg = a->c[i] > 0 ? 1.0f : -1.0f;
                float f = 0.5f * (p - d) / (p - 2 * c + d - 1e-12f * c);
                f = f > 0.5f ? 0.5f : f < -0.5f ? -0.5f : f;
                const double w = -2 * M_PI * ((double)i + f) / LEN3;   /* its spectrum, exactly there */
                float ur[8], ui[8];                          /* eight turning side by side */
                for (int j = 0; j < 8; j++) { ur[j] = sg * (float)cos(w * j); ui[j] = sg * (float)sin(w * j); }
                const float wr = (float)cos(8 * w), wi = (float)sin(8 * w);
                for (int k = 0; k < LEN3 / 2; k += 8)
                    for (int j = 0; j < 8; j++) {
                        a->K[k + j].re += ur[j]; a->K[k + j].im += ui[j];
                        const float t = ur[j] * wr - ui[j] * wi; ui[j] = ur[j] * wi + ui[j] * wr; ur[j] = t;
                    }
                a->K[LEN3 / 2].re += ur[0]; a->K[LEN3 / 2].im += ui[0];
                found = 1;
            }
        }
        if (!found) break;
    }
    for (int k = 0; k <= LEN3 / 2; k++) a->V[k] = cmul(a->K[k], a->T[k]);
    irfft(&r->rlow, a->V, a->k);
    for (int k = 0; k <= LEN3 / 2; k++) a->V[k] = cmul(a->K[k], cmul(a->clickab[k], r->Hf[k]));
    irfft(&r->rlow, a->V, a->kb);
}

/* What each sample is worth once the clicks are out: one over its noise. Not
 * all of a click's own noise is gone then. */
static void worth(audio_t *a) {
    for (int i = 0; i < LEN3; i++) a->t[i] = a->b0[i] - a->kb[i];
    noise_at(a->t, 1, LEN3, QUIET3, a->w);
    for (int i = 0; i < LEN3; i++) a->w[i] = i < LO3 || i >= HI3 ? 0 : 1 / (a->w[i] + a->n0[i] + FLOOR);
}

/* The values of one window, into x, snr and, for the pilots, the correction v
 * that is left. Returns the pilots' own reading in heard. */
static void solve_audio(escher_t *m, const float *h2, float v[WIN][NB], float heard[WIN][NB]) {
    rx_t *r = m->rx;
    audio_t *a = &r->au;
    const float gain2 = (float)H / NB;
    static float pil[WIN][NB], x[WIN][NB], g[WIN][NB], d[WIN][NB], q[WIN][NB], s[WIN][NB], D[WIN][NB];
    uint8_t all[NB];
    memset(all, 1, sizeof all); memset(pil, 0, sizeof pil);
    for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) { x[t][k] = r->fre[k] ? r->x[t][k] : 0; if (r->pilot[k]) pil[t][k] = r->x[t][k]; }
    noise_at(a->b0, 1, LEN3, QUIET3, a->n0);
    memcpy(a->t, a->n0, sizeof(float) * LEN3);
    const float lim0 = median(a->t, LEN3);

    /* To see whether the pilots are really there: nothing assumed about them. */
    unclick(m, a->p0, r->both, h2, lim0);
    worth(a);
    float top = 0;
    for (int i = LO3; i < HI3; i++) if (a->w[i] > top) top = a->w[i];
    for (int i = 0; i < LEN3; i++) a->e[i] = (a->p0[i] - a->k[i]) * a->w[i] / top;
    back(m, a->e, r->pilot, heard);

    model(m, pil, a->ours_p);
    const int steps = r->solved ? 3 : 6;
    for (int pass = 0; pass < 3; pass++) {                   /* at first the voice is not known yet */
        if (pass) model(m, x, a->c);
        for (int i = 0; i < LEN3; i++) a->e[i] = i < LO3 || i >= HI3 ? 0 : a->p0[i] - a->ours_p[i] - (pass ? a->c[i] : 0);
        unclick(m, a->e, pass ? NULL : r->fre, h2, lim0);
        worth(a);
        float wf[WIN + 1] = {0};
        for (int i = LO3; i < HI3; i++) wf[i / H3] += a->w[i];
        for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) {
            r->snr[t][k] = gain2 * (wf[t] + wf[t + 1]) / (2 * H3) * h2[k];
            D[t][k] = r->fre[k] ? 1 / (1 / r->prior[k] + r->snr[t][k]) : 0;
        }
        /* least squares by conjugate gradients */
        model(m, x, a->c);
        for (int i = 0; i < LEN3; i++) a->e[i] = a->w[i] * (a->p0[i] - a->k[i] - a->ours_p[i] - a->c[i]);
        back(m, a->e, r->fre, g);
        double rs = 0;
        for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) {
            g[t][k] -= r->fre[k] ? x[t][k] / r->prior[k] : 0;
            d[t][k] = s[t][k] = D[t][k] * g[t][k]; rs += (double)g[t][k] * s[t][k];
        }
        for (int it = 0; it < steps; it++) {
            model(m, d, a->c);
            for (int i = 0; i < LEN3; i++) a->e[i] = a->w[i] * a->c[i];
            back(m, a->e, r->fre, q);
            double dq = 1e-30, old = rs + 1e-30;
            for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) if (r->fre[k]) { q[t][k] += d[t][k] / r->prior[k]; dq += (double)d[t][k] * q[t][k]; }
            float al = (float)(rs / dq);
            rs = 0;
            for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) {
                x[t][k] += al * d[t][k]; g[t][k] -= al * q[t][k];
                s[t][k] = D[t][k] * g[t][k]; rs += (double)g[t][k] * s[t][k];
            }
            float be = (float)(rs / old);
            for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) d[t][k] = s[t][k] + be * d[t][k];
        }
    }
    model(m, x, a->c);
    for (int i = 0; i < LEN3; i++) a->e[i] = a->w[i] * (a->p0[i] - a->k[i] - a->ours_p[i] - a->c[i]);
    back(m, a->e, all, v);
    /* What is left in the empty slots tells how noisy it really is. */
    float o[WIN + 1] = {0};
    double sw = 0;
    for (int t = 1; t < WIN - 1; t++) {
        int n = 0;
        for (int k = 0; k < NB; k++) if (!r->both[k]) { float u = r->snr[t][k]; o[t] += v[t][k] * v[t][k] / (u > 1e-3f ? u : 1e-3f); n++; }
        o[t] /= (float)n;
    }
    for (int t = 0; t < WIN; t++) {
        float u = t > 0 && t < WIN - 1 ? (o[t - 1] + o[t] + o[t + 1]) / 3 : 1;
        a->extra[t] = u > 1 ? u : 1;
    }
    for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) r->x[t][k] = x[t][k] + pil[t][k];
    for (int i = LO3; i < HI3; i++) sw += a->w[i];
    r->cn0 = 10 * log10f((float)(sw / (HI3 - LO3)) * FS + 1e-9f);
}

/* The values' shapes at every third sample, through the audio path.
 * Each value keeps to its own narrow band, so the path does to it what it does
 * at that one frequency: a gain and a turn of phase, one complex number a
 * value. Against filtering the whole signal this is off by -38 dB on average
 * with the path at the limits allowed, and by nothing with a flat path.
 *
 * A frame of values with these numbers makes the phase
 *     p[n] = win[n] Re sum_k x[k] g[k] exp(j 2 pi (K + 1/2)(n + 120 + 1/6) / 480),   K = KLOW + k,
 * which is a cosine and a sine transform of 240 points (DCT-IV), each by way
 * of a complex FFT of 120. The 1/6 (the shapes are sampled between our
 * samples) is a turn of phase per value and is kept in g. */
static void dct4(const rx_t *r, const float *a, float *d) {
    cpx t[H3 / 2], y[H3 / 2];
    for (int n = 0; n < H3 / 2; n++) { const cpx c = {a[2 * n], a[H3 - 1 - 2 * n]}; t[n] = cmul(c, r->pre4[n]); }
    fft(&r->f120, t, y, 0);
    for (int k = 0; k < H3 / 2; k++) { const cpx c = cmul(y[k], r->post4[k]); d[2 * k] = c.re; d[H3 - 1 - 2 * k] = -c.im; }
}

static void fold(rx_t *r, float *h2) {
    for (int k = 0; k < NB; k++) {
        double a = 0, b = 0;
        for (int i = 0; i < NSHAPE; i++) { a += r->path[i] * r->shape[i][r->bin[k]].re; b += r->path[i] * r->shape[i][r->bin[k]].im; }
        const float amp = (float)exp(a);
        const cpx g = {amp * (float)cos(b), amp * (float)sin(b)};
        r->gF[k] = cmul(g, r->g1[k]);
        r->gG[k].re = -r->gF[k].im; r->gG[k].im = r->gF[k].re;
        h2[k] = amp * amp;
    }
}

/* The phase that frames of values make, at every third sample, and the way back. */
static void synth3(const rx_t *r, const cpx *g, float x[WIN][NB], float *p) {
    enum { M = H3, h = H3 / 2 };
    float a[M], b[M], d[M], e[M];
    memset(p, 0, sizeof(float) * LEN3);
    memset(a, 0, sizeof a); memset(b, 0, sizeof b);
    for (int t = 0; t < WIN; t++) {
        int any = 0;
        for (int k = 0; k < NB; k++) { const float c = x[t][k]; any |= c != 0; a[KLOW + k] = c * g[k].re; b[M - 1 - KLOW - k] = c * g[k].im; }
        if (!any) continue;
        dct4(r, a, d); dct4(r, b, e);
        for (int i = 1; i < M; i += 2) e[i] = -e[i];
        float *q = p + t * H3;
        const float *w = r->win3;
        for (int i = 0; i < h; i++) q[i] += w[i] * (d[h + i] - e[h + i]);
        for (int i = 0; i < M; i++) q[h + i] -= w[h + i] * (d[M - 1 - i] + e[M - 1 - i]);
        for (int i = 0; i < h; i++) q[h + M + i] += w[h + M + i] * (e[i] - d[i]);
    }
}
static void analyse3(const rx_t *r, const cpx *g, const float *p, const uint8_t *which, float v[WIN][NB]) {
    enum { M = H3, h = H3 / 2 };
    float fc[M], fs[M], c[M], s[M];
    for (int t = 0; t < WIN; t++) {
        const float *q = p + t * H3, *w = r->win3;
        /* the sine's fold is written back to front, which the transform wants */
        for (int i = 0; i < h; i++) { const float u = w[i] * q[i], z = w[h + M + i] * q[h + M + i]; fc[h + i] = u; fs[h - 1 - i] = u; fc[i] = -z; fs[M - 1 - i] = -z; }
        for (int i = 0; i < M; i++) { const float u = w[h + i] * q[h + i]; fc[M - 1 - i] -= u; fs[i] += u; }
        dct4(r, fc, c); dct4(r, fs, s);
        for (int k = 0; k < NB; k++) {
            const int K = KLOW + k;
            v[t][k] = which[k] ? g[k].re * c[K] - g[k].im * (K & 1 ? -s[K] : s[K]) : 0;
        }
    }
}

/* From every third sample to all of them, LO..HI, and what goes with it the
 * other way: low-pass, every third sample, times 3. */
static void up3(const rx_t *r, const float *p, float *out) {
    for (int i = LO; i < HI; i++) {
        const float *q = p + i / 3 - 4, *w = r->up[i % 3];
        float a = 0;
        for (int u = 0; u < 10; u++) a += w[u] * q[u];
        out[i] = a;
    }
}
static void down3(const rx_t *r, const float *in, float *out) {
    memset(out, 0, sizeof(float) * LEN3);
    for (int j = UPN / 6 + 1; j < LEN3 - UPN / 6 - 1; j++) out[j] = dot(r->down, in + 3 * j - UPN / 2, UPN);
}

/* One step for the values of a window of I/Q, by least squares, from what is
 * left (r3: at every third sample). All values together, with conjugate
 * gradients: in a fade the signal's strength changes within a frame, and then
 * every value leaks into its neighbours. Each on its own, they would not
 * settle on a strong signal. */
static void improve(escher_t *m, float s2, float mu, const float *r3) {
    rx_t *r = m->rx;
    static float g[WIN][NB], d[WIN][NB], q[WIN][NB], s[WIN][NB], D[WIN][NB], dx[WIN][NB], w3[LEN3], p3[LEN3];
    const float gain = (float)sqrt((double)H / NB);
    double rs = 0;
    memset(dx, 0, sizeof dx);
    /* The weights are needed only roughly: the phase reaches little above 2 kHz
     * and the carrier changes slowly, so a third of the rate will do. */
    for (int j = 0; j < LEN3; j++) {
        float a = 0;
        for (int i = 3 * j - 1; i <= 3 * j + 1; i++) {
            if (i < LO || i >= HI || r->bad[i]) continue;
            cpx c = r->g[i];
            a += (c.re * c.re + c.im * c.im) * 2 / s2;
        }
        w3[j] = a * gain * gain;                             /* a third of the sum, times 3 for the samples left out */
    }
    analyse3(r, r->gF, r3, r->fre, g);
    for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) {
        D[t][k] = r->fre[k] ? 1 / (1 / r->prior[k] + r->snr[t][k]) : 0;
        g[t][k] = r->fre[k] ? gain * g[t][k] - r->x[t][k] / r->prior[k] : 0;
        d[t][k] = s[t][k] = D[t][k] * g[t][k]; rs += (double)g[t][k] * s[t][k];
    }
    const double enough = 0.03 * rs;
    for (int i = 0; i < JOINT && rs > enough; i++) {
        synth3(r, r->gF, d, p3);
        for (int j = 0; j < LEN3; j++) p3[j] *= w3[j];
        analyse3(r, r->gF, p3, r->fre, q);
        double dq = 1e-30, old = rs + 1e-30;
        for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) if (r->fre[k]) { q[t][k] += d[t][k] / r->prior[k]; dq += (double)d[t][k] * q[t][k]; }
        float al = (float)(rs / dq);
        rs = 0;
        for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) if (r->fre[k]) {
            dx[t][k] += al * d[t][k]; g[t][k] -= al * q[t][k];
            s[t][k] = D[t][k] * g[t][k]; rs += (double)g[t][k] * s[t][k];
        }
        float be = (float)(rs / old);
        for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) if (r->fre[k]) d[t][k] = s[t][k] + be * d[t][k];
    }
    for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) if (r->fre[k]) r->x[t][k] += mu * dx[t][k];
}

/* Solves one window. Returns 2: frames received (in x and snr), 1: the signal
 * is there but too weak, frames skipped, 0: nothing, start again. */
static int track(escher_t *m) {
    rx_t *r = m->rx;
    static const float hzs = (float)(2 * M_PI / FS);
    const float gain = (float)sqrt((double)H / NB);          /* values to radians, 1 rad rms */
    float s2, h2[NB], v[WIN][NB], dv[WIN][NB], off[WIN][NB], wt[WIN][NB];
    cpx ed[NCAR], gd[NCAR];
    static float coef_re[NBANK][NCAR], coef_im[NBANK][NCAR];
    float *x0 = &r->x[0][0];

again:
    window(r, &s2);
    if (!r->solved) memset(r->x, 0, sizeof r->x);
    else {
        memmove(x0, x0 + STEP * NB, sizeof(float) * (WIN - STEP) * NB);
        memset(x0 + (WIN - STEP) * NB, 0, sizeof(float) * STEP * NB);
    }
    for (int t = 0; t < WIN; t++) for (int i = 0; i < NP; i++) r->x[t][PB[i]] = m->pil[(r->fr + t) % SUP][i];
    static float p3[LEN3], r3[LEN3];
    if (r->audio) {
        for (int k = 0; k <= LEN3 / 2; k++) {                /* for the clicks, which are wide */
            float a = 0, b = 0;
            for (int i = 0; i < NSHAPE; i++) { a += (float)r->path[i] * r->shape[i][k].re; b += (float)r->path[i] * r->shape[i][k].im; }
            a = expf(a);
            r->Hf[k].re = a * cosf(b); r->Hf[k].im = a * sinf(b);
        }
    }
    fold(r, h2);

    static float heard[WIN][NB];
    int iters = r->audio ? 0 : r->solved ? PASSES : 14;
    if (r->audio) { solve_audio(m, h2, v, heard); for (int t = 0; t < WIN; t++) for (int k = 0; k < NB; k++) v[t][k] /= gain; }
    for (int it = 0; it < iters; it++) {
        synth3(r, r->gF, r->x, p3);
        up3(r, p3, r->ph);
        static float sn[LEN], cs[LEN];
        for (int i = LO; i < HI; i++) r->ph[i] *= gain;
        sincos_all(r->ph + LO, HI - LO, sn + LO, cs + LO);
        for (int i = LO; i < HI; i++) {
            cpx c = {cs[i], sn[i]}, cc = {c.re, -c.im};
            if (it && r->bad[i]) r->z[i] = cmul(r->g[i], c);  /* what should have been there */
            r->e[i] = cmul(r->z[i], cc);
        }
        double p = 0;
        for (int j = 0; j < NCAR; j++) {
            cpx s = {0, 0};
            for (int i = 0; i < DEC; i++) s = cadd(s, r->e[LO + j * DEC + i]);
            ed[j].re = s.re / DEC; ed[j].im = s.im / DEC;
            p += ed[j].re * ed[j].re + ed[j].im * ed[j].im;
        }
        float nv = s2 / DEC, pw = (float)(p / NCAR) - nv;
        if (pw < 0.05f * nv) pw = 0.05f * nv;
        /* The carrier, by the smoother that explains it best. */
        double best = 0;
        int bb = 0;
        float er[NCAR], ei[NCAR];
        for (int j = 0; j < NCAR; j++) { er[j] = ed[j].re; ei[j] = ed[j].im; }
        for (int b = 0; b < NBANK; b++) {
            double ll = 0;
            for (int i = 0; i < r->rank[b]; i++) {
                const float *u = r->bu[b] + i * NCAR;
                float a = r->bw[b][i] * pw, lam = a + nv, cr = dot(u, er, NCAR), ci = dot(u, ei, NCAR);
                ll -= (double)(cr * cr + ci * ci) * (1.0 / lam - 1.0 / nv) + log(lam / nv);
                coef_re[b][i] = cr * a / lam; coef_im[b][i] = ci * a / lam;
            }
            if (b && ll <= best) continue;
            best = ll; bb = b;
        }
        float gr[NCAR] = {0}, gi[NCAR] = {0};
        for (int i = 0; i < r->rank[bb]; i++) {
            const float *u = r->bu[bb] + i * NCAR, cr = coef_re[bb][i], ci = coef_im[bb][i];
            for (int j = 0; j < NCAR; j++) { gr[j] += cr * u[j]; gi[j] += ci * u[j]; }
        }
        for (int j = 0; j < NCAR; j++) { gd[j].re = gr[j]; gd[j].im = gi[j]; }
        float scale = it == 0 && !r->solved ? 1.6487213f : 1.0f; /* the modulation takes part of the carrier away */
        for (int i = 0; i < HI - LO; i++) {
            float a = ((float)i + 0.5f) / DEC - 0.5f;
            int j = a < 0 ? 0 : (int)a;
            if (j > NCAR - 2) j = NCAR - 2;
            a = a < 0 ? 0 : a - (float)j > 1 ? 1 : a - (float)j;
            r->g[LO + i].re = scale * (gd[j].re + a * (gd[j + 1].re - gd[j].re));
            r->g[LO + i].im = scale * (gd[j].im + a * (gd[j + 1].im - gd[j].im));
        }
        float wf[WIN + 1] = {0};
        memset(r->r, 0, sizeof(float) * LEN);
        for (int i = LO; i < HI; i++) {
            if (r->bad[i]) continue;
            cpx g = r->g[i], e = r->e[i];
            wf[i / H] += (g.re * g.re + g.im * g.im) * 2 / s2;
            r->r[i] = (g.re * e.im - g.im * e.re) * 2 / s2;
        }
        down3(r, r->r, r3);
        if (it == iters - 1) analyse3(r, r->gF, r3, r->both, v);  /* what is left for the pilots, further down */
        for (int t = 0; t < WIN; t++)
            for (int k = 0; k < NB; k++) r->snr[t][k] = gain * gain * (wf[t] + wf[t + 1]) / (2 * H) * h2[k];
        improve(m, s2, it < iters - 3 ? 0.6f : 1.0f, r3);
    }
    int n0 = r->solved ? WIN - 1 - STEP : 1, n1 = WIN - 1;   /* frames that are new here */
    double slope = 0;
    if (!r->audio) {
        double pg = 0;
        for (int j = 0; j < NCAR; j++) pg += gd[j].re * gd[j].re + gd[j].im * gd[j].im;
        /* The fit takes some noise for signal: 700 Hz of it, measured from 27
         * to 37 dB-Hz, steady and fading. Nothing below 20 dB-Hz is shown. */
        float s = (float)(pg / NCAR) / s2 * FS - 700;
        r->cn0 = 10 * log10f(s > 100 ? s : 100);
        /* Tuning error: over 40 ms for precision, over 5 ms to know which turn. */
        slope = turning(gd, 40);
        slope += 25.0 * rint((turning(gd, 5) - slope) / 25.0);
    }

    /* Are the pilots there? Asked without using the solution. */
    float c = 0, vv = 0;
    if (r->audio) {
        for (int t = n0; t < n1; t++)
            for (int i = 0; i < NP; i++) { float a = heard[t][PB[i]]; c += a * r->x[t][PB[i]]; vv += a * a; }
    } else {
        /* The carrier as it is below 30 Hz, from averages over 1 ms with lines
         * between them; the phase around it, against the pilots. */
        enum { NAV = LEN / DEC, NLP = 37 };
        static cpx c1[NAV + NLP], c2[NAV + 1];
        double pz = 0;
        memset(c1, 0, sizeof c1);
        for (int j = LO / DEC; j < HI / DEC; j++) {
            cpx a = {0, 0};
            for (int i = j * DEC; i < (j + 1) * DEC; i++) {
                float b = -hzs * (float)(slope * i);
                cpx w = {cosf(b), sinf(b)};
                r->w3[i] = cmul(r->z[i], w);
                a = cadd(a, r->w3[i]);
                pz += r->z[i].re * r->z[i].re + r->z[i].im * r->z[i].im;
            }
            c1[j + NLP / 2].re = a.re / DEC; c1[j + NLP / 2].im = a.im / DEC;
        }
        for (int j = 0; j < NAV; j++) {
            cpx a = {0, 0};
            for (int i = 0; i < NLP; i++) { a.re += r->lp30[i] * c1[j + i].re; a.im += r->lp30[i] * c1[j + i].im; }
            c2[j] = a;
        }
        c2[NAV] = c2[NAV - 1];
        float k = 1.0f / ((float)(pz / LEN) + 1e-30f);
        memset(r->tmp, 0, sizeof(float) * LEN);
        for (int i = LO; i < HI; i++) {
            float a = ((float)i + 0.5f) / DEC - 0.5f;
            int j = (int)a;
            a -= (float)j;
            cpx g = {c2[j].re + a * (c2[j + 1].re - c2[j].re), c2[j].im + a * (c2[j + 1].im - c2[j].im)};
            r->tmp[i] = k * (r->w3[i].im * g.re - r->w3[i].re * g.im);
        }
        down3(r, r->tmp, r3);
        analyse3(r, r->g1, r3, r->pilot, dv);
        for (int t = n0; t < n1; t++)
            for (int i = 0; i < NP; i++) { float a = dv[t][PB[i]]; c += a * r->x[t][PB[i]]; vv += a * a; }
    }
    if (r->tries == 0 || !r->first) { float k = (float)pow(0.85, PART); r->pc = k * r->pc + c; r->pv = k * k * r->pv + vv; }
    float pr = r->pc / sqrtf(r->pv + 1e-12f);
    {
        float q = r->solved ? (float)PART : 1, k = powf(0.5f, q);
        r->quick = k * r->quick + (1 - k) * c / sqrtf(q * vv + 1e-12f);
        r->now = c / sqrtf(vv + 1e-12f);
    }

    /* Timing, shown by the pilots only. */
    static float along[WIN][NB];
    {                                                        /* how fast the phase moves: from the samples either side */
        synth3(r, r->gF, r->x, p3);
        r3[0] = r3[LEN3 - 1] = 0;
        for (int j = 1; j < LEN3 - 1; j++) r3[j] = (p3[j + 1] - p3[j - 1]) / 6;
        analyse3(r, r->gF, r3, r->pilot, dv);
        for (int t = 0; t < WIN; t++) for (int i = 0; i < NP; i++) dv[t][PB[i]] *= 3 * r->dcorr[PB[i]] / h2[PB[i]];
    }
    double num = 0, den = 1e-9;
    for (int t = 0; t < WIN; t++)
        for (int i = 0; i < NP; i++) {
            int k = PB[i];
            float sn = r->snr[t][k];
            off[t][k] = gain * v[t][k] / (sn > 1e-3f ? sn : 1e-3f);
            wt[t][k] = sn / (1 + 0.3f * sn);
            if (t < 1 || t >= WIN - 1) continue;
            num += dv[t][k] * off[t][k] * wt[t][k];
            den += dv[t][k] * dv[t][k] * wt[t][k];
        }
    double tau = num / den, rel = den / (den + 10);
    tau = tau > 2 ? 2 : tau < -2 ? -2 : tau;
    if (!r->first && r->quick > 2) {                         /* the transmitter's audio path, the same way */
        static float V[NSHAPE][WIN][NB];
        double keep = pow(++r->seen * PART > 12 ? 0.97 : 0.85, PART);
        {                                                    /* a path's bends change little from one value to the next */
            analyse3(r, r->gF, p3, r->pilot, along);
            for (int s = 0; s < 3; s++) for (int t = 0; t < WIN; t++) for (int i = 0; i < NP; i++) { int k = PB[i]; V[s][t][k] = 3 * r->shape[s][r->bin[k]].re * along[t][k] / h2[k]; }
            synth3(r, r->gG, r->x, p3);
            analyse3(r, r->gF, p3, r->pilot, along);
            for (int s = 3; s < NSHAPE; s++) for (int t = 0; t < WIN; t++) for (int i = 0; i < NP; i++) { int k = PB[i]; V[s][t][k] = 3 * r->shape[s][r->bin[k]].im * along[t][k] / h2[k]; }
        }
        for (int i = 0; i < NSHAPE; i++) {
            r->pb[i] *= keep;
            for (int j = 0; j < NSHAPE; j++) { double p0 = i == j ? 1 / (r->spread[i] * r->spread[i]) : 0; r->pA[i][j] = p0 + keep * (r->pA[i][j] - p0); }
        }
        for (int t = n0; t < n1; t++)
            for (int q = 0; q < NP; q++) {
                int k = PB[q];
                double o = off[t][k] - tau * dv[t][k];
                for (int i = 0; i < NSHAPE; i++) o += (r->path[i] - r->path0[i]) * V[i][t][k];
                for (int i = 0; i < NSHAPE; i++) {
                    r->pb[i] += V[i][t][k] * wt[t][k] * o;
                    for (int j = 0; j < NSHAPE; j++) r->pA[i][j] += V[i][t][k] * wt[t][k] * V[j][t][k];
                }
            }
        solve(r->pA, r->pb, r->path);
        for (int i = 0; i < NSHAPE; i++) { double a = 2.5 * r->spread[i]; r->path[i] = r->path0[i] + (r->path[i] > a ? a : r->path[i] < -a ? -a : r->path[i]); }
    }
    r->t0 -= (r->first ? 0.9 : 1 - pow(0.6, PART)) * rel * tau;
    if (!r->first) {                                         /* sample clock */
        double k = -0.04 * PART * PART * tau * rel / (STEP * H);
        r->ppm += k;
        r->ppm = r->ppm > 2e-4 ? 2e-4 : r->ppm < -2e-4 ? -2e-4 : r->ppm;
        r->t0 -= k * ((double)r->fr + WIN / 2.0) * H;
    }
    r->fref += r->pol * (r->first ? 0.6 : 1 - pow(0.6, PART)) * slope;
    double here = r->t0 + ((double)r->fr + WIN / 2.0) * H;
    r->fref = freq_at(r, here); r->fat = here;
    r->rate += 0.04 * PART * PART * r->pol * slope * FS / (STEP * H);
    r->rate = r->rate > 200 ? 200 : r->rate < -200 ? -200 : r->rate;

    if (r->first && r->tries < 3 && pr >= 4.0f) { r->tries++; r->solved = 0; goto again; }
    r->low = pr < 3.5f || r->quick < 0.7f ? r->low + 1 : 0;
    int fresh = !r->solved;
    long end = (long)(r->t0 + (double)(r->fr + WIN) * H * (1 + r->ppm));
    if ((fresh && pr < 4.6f) || r->low * STEP >= 16) {
        r->locked = 0;
        if (!fresh) r->ended = end;
        r->next_search = end > r->tried + EVERY * H ? end : r->tried + EVERY * H;
        return 0;
    }
    if ((pr < 5.0f || r->quick < 2.0f) && !fresh) {          /* fading, or somebody else now? */
        hit_t h;
        long at;
        if (look(r, end, &h, &at)) {
            double d = fmod((h.start - r->t0) * (1 - r->ppm), PER);
            if (d < 0) d += PER;
            if ((d < PER - d ? d : PER - d) > (r->audio ? 30 : 8) || (!r->audio && fabs(h.freq - freq_at(r, (double)at)) > 60)) {
                r->tried = end;
                start(m, end, &h, at);
                return 0;
            }
        }
    }
    r->solved = 1; r->first = 0;
    r->fr += STEP;
    return r->low == 0 ? 2 : 1;
}

/* -------------------------------------------------------------- open, push */
static void rx_open(escher_t *m, const float *p, const int32_t *rank) {
    rx_t *r = m->rx = calloc(1, sizeof *r);
    rfft_init(&r->rlen, LEN); rfft_init(&r->rper, PER); rfft_init(&r->rlow, LEN3);
    r->low3 = calloc(LEN3, sizeof(float));
    fft_init(&r->f120, H3 / 2);
    for (int n = 0; n < H3 / 2; n++) {
        const double u = -M_PI * (4 * n + 1) / (4.0 * H3), w = -M_PI * n / H3;
        r->pre4[n].re = (float)cos(u); r->pre4[n].im = (float)sin(u); r->post4[n].re = (float)cos(w); r->post4[n].im = (float)sin(w);
    }
    for (int n = 0; n < 2 * H3; n++) r->win3[n] = (float)(sin(M_PI * (3 * n + 0.5) / (2 * H)) * sqrt(2.0 / H));
    for (int k = 0; k < NB; k++) {
        const double u = -2 * M_PI * (KLOW + k + 0.5) / (3.0 * 2 * H3);
        r->g1[k].re = (float)cos(u); r->g1[k].im = (float)sin(u);
        double w = 2 * M_PI * (KLOW + k + 0.5) * 3 / (2.0 * H);
        r->dcorr[k] = (float)(w / sin(w));
    }
    {                                                        /* 30 Hz low-pass at 1 kHz */
        double h[37], sum = 0;
        for (int i = 0; i < 37; i++) {
            double a = 2 * 30.0 / (FS / DEC) * (i - 18), c = a == 0 ? 1 : sin(M_PI * a) / (M_PI * a);
            h[i] = c * (0.5 - 0.5 * cos(2 * M_PI * (i + 1) / 38)); sum += h[i];
        }
        for (int i = 0; i < 37; i++) r->lp30[i] = (float)(h[i] / sum);
    }
    {                                                        /* a sinc under a Kaiser window, 7.0: images 65 dB down */
        double h[UPN], sum = 0;
        for (int i = 0; i < UPN; i++) {
            double x = (i - UPN / 2) / 3.0, y = 2.0 * i / (UPN - 1) - 1, a = 7.0 * sqrt(1 - y * y), i0 = 1, term = 1;
            for (int j = 1; j < 40; j++) { term *= (a / 2 / j) * (a / 2 / j); i0 += term; }
            h[i] = (x == 0 ? 1 : sin(M_PI * x) / (M_PI * x)) * i0; sum += h[i];
        }
        for (int i = 0; i < UPN; i++) r->down[i] = (float)(3 * h[i] / sum);
        for (int ph = 0; ph < 3; ph++) for (int u = 0; u < 10; u++) { int j = ph + 26 - 3 * u; r->up[ph][u] = j >= 0 && j < UPN ? r->down[j] : 0; }
    }
    fft_init(&r->fnf, NF); fft_init(&r->f480, 480); fft_init(&r->fcn, FCN); fft_init(&r->fng, NG);
    r->fcp = malloc(sizeof(float) * FCROWS * FCW);
    cpx **q[5] = {&r->e, &r->z, &r->g, &r->sp, &r->Hf};      /* e: a stretch searched; the others: one window */
    r->w1 = calloc(NF, sizeof(cpx)); r->w2 = calloc(FCN, sizeof(cpx)); r->w3 = calloc(RXMAX, sizeof(cpx)); r->w4 = calloc(RXMAX, sizeof(cpx));
    for (int i = 0; i < 5; i++) *q[i] = calloc(i ? LEN : RXMAX, sizeof(cpx));
    r->ph = calloc(LEN, sizeof(float)); r->r = calloc(LEN, sizeof(float)); r->tmp = calloc(RXMAX, sizeof(float)); r->pow = calloc(RXMAX, sizeof(float));
    r->bad = calloc(RXMAX + LEN, 1);
    make_filter(r, 0, 12, 2401); make_filter(r, 1, 60, 601);
    for (int w = 0; w < 2; w++) {
        r->filt3[w] = malloc(sizeof(cpx) * NG);
        for (int k = 0; k < NG; k++) {
            const int q = k < NG / 2 ? k : k - NG;
            double re = 0, im = 0;                           /* what a sum of 8 does at this frequency */
            for (int i = 0; i < 8; i++) { re += cos(2 * M_PI * q * i / NF); im += sin(2 * M_PI * q * i / NF); }
            const double u = re * re + im * im;
            const cpx c = {(float)(8 * re / u), (float)(-8 * im / u)};
            r->filt3[w][k] = cmul(r->filt[w][q < 0 ? NF + q : q], c);
        }
    }
    free(r->filt[0]); free(r->filt[1]); r->filt[0] = r->filt[1] = NULL; fft_free(&r->fnf);    /* the long tables have done their work */
    free(r->w1); r->w1 = calloc(FCN, sizeof(cpx));
    for (int b = 0; b < NBANK; b++) { r->rank[b] = rank[b]; r->bw[b] = take(&p, (size_t)rank[b]); r->bu[b] = take(&p, (size_t)rank[b] * NCAR); }
    for (int i = 0; i < 480; i++) r->hann480[i] = (float)(0.5 - 0.5 * cos(2 * M_PI * i / 479));
    for (int i = 0; i < 1920; i++) r->hann1920[i] = (float)(0.5 - 0.5 * cos(2 * M_PI * i / 1919));

    /* one period of the phase the pilots alone make */
    float *pw = calloc(PER, sizeof(float));
    double ms = 0;
    for (int j = 0; j < SUP; j++)
        for (int i = 0; i < NP; i++)
            for (int n = 0; n < 2 * H; n++) pw[(j * H + n) % PER] += m->pil[j][i] * m->basis[PB[i] * 2 * H + n];
    for (int i = 0; i < PER; i++) ms += pw[i] * pw[i];
    r->pwave_ms = (float)(ms / PER);
    r->pwave = malloc(sizeof(cpx) * (PER / 2 + 1));
    rfft(&r->rper, pw, r->pwave);
    free(pw);

    /* ways to bend the signal: level, tilt, low-end loss; phase: constant, low end, top end */
    double fp[NP], ff = 0, a[3] = {0, 0, 0};
    for (int i = 0; i < NP; i++) {
        double f = fp[i] = (KLOW + PB[i] + 0.5) * FS / (2.0 * H) / 1000;
        ff += f * f; a[0] += f; a[1] += 1; a[2] += f * f * f * f;
    }
    for (int s = 0; s < NSHAPE; s++) r->shape[s] = calloc(LEN / 2 + 1, sizeof(cpx));
    for (int k = 0; k <= LEN / 2; k++) {
        double f = k * (double)FS / LEN / 1000;
        f = f < 0.25 ? 0.25 : f > 2.6 ? 2.6 : f;
        r->shape[0][k].re = 1; r->shape[1][k].re = (float)log(f); r->shape[2][k].re = (float)(1 / (f * f) - 1);
        r->shape[3][k].im = (float)(1 - f * a[0] / ff); r->shape[4][k].im = (float)(1 / f - f * a[1] / ff); r->shape[5][k].im = (float)(f * f * f - f * a[2] / ff);
    }
    audio_open(&r->au, &r->rlen, &r->rper, r->pwave, r->shape);
    r->q = (float)(NV - NDATA) / USED;
    for (int k = 0; k < NB; k++) { r->bin[k] = (int)rint((KLOW + k + 0.5) * (WIN + 1) / 2.0); r->prior[k] = r->q; }
    for (int i = 0; i < NP; i++) r->pilot[PB[i]] = 1;
    for (int i = 0; i < NV; i++) r->fre[m->vb[i]] = m->used[i];
    for (int i = 0; i < NDATA; i++) { r->fre[m->vb[DATA[i]]] = 1; r->prior[m->vb[DATA[i]]] = 1; }
    for (int k = 0; k < NB; k++) r->both[k] = r->pilot[k] || r->fre[k];
    escher_rx_reset(m);
}

static void rx_close(escher_t *m) {
    rx_t *r = m->rx;
    rfft_free(&r->rlen); rfft_free(&r->rper); rfft_free(&r->rlow); free(r->low3); fft_free(&r->f120); fft_free(&r->f480); fft_free(&r->fcn); fft_free(&r->fng);
    audio_close(&r->au);
    free(r->filt3[0]); free(r->filt3[1]);
    for (int i = 0; i < NSHAPE; i++) free(r->shape[i]);
    free(r->pwave); free(r->w1); free(r->w2); free(r->w3); free(r->w4);
    free(r->z); free(r->e); free(r->g); free(r->sp); free(r->Hf);
    free(r->fcp); free(r->ph); free(r->r); free(r->tmp); free(r->pow); free(r->bad); free(r->buf); free(r->cln); free(r->mk); free(r);
}

/* The lock is kept for most of a second after the signal goes, as it may only
 * be fading, but the decoder makes voice-like sounds out of noise. So the sound
 * is turned off once the pilots are gone (a bare carrier has none either) or
 * the values drown in noise, for long enough: a word in a short fade is still
 * worth hearing. A signal that was strong does not need as long, nor does a new
 * lock that may be a mistake. A transmission ends with 300 ms of no sound at
 * all, far below what any microphone gives: pilots that go after that mean that
 * it is over. snr: of the values, mean log10. */
#define SURE 6                /* steps of 2 frames; a step of the tracker counts for STEP / 2 */
#define SURE_STRONG 4
#define SURE_NEW 3
#define SURE_OVER 2
#define NOTHING 1e-9f         /* mean square */
static void gate(rx_t *r, int got, float snr, float *out, int n) {
    int gone = got != 2 || r->quick < 1.5f || r->now < 0.5f * r->usual || snr < -0.3f;
    int sure = r->proven < 4 ? SURE_NEW : r->usual > 3.8f ? SURE_STRONG : SURE;
    float e = 0;
    for (int i = 0; i < n; i++) e += out[i] * out[i];
    if (n && e < NOTHING * (float)n) r->over = 1;
    else if (!gone && r->gone == 0) r->over = 0;
    if (r->over) sure = SURE_OVER;
    const int u = STEP / 2;
    if (gone) r->gone = r->gone + u < SURE ? r->gone + u : SURE;
    else {
        /* a new lock's first look is at half a second, which may be the end of the last transmission */
        if (!r->fresh) r->gone = r->gone > 2 * u ? r->gone - 2 * u : 0;
        r->usual += (1 - powf(0.9f, (float)u)) * (r->now - r->usual); r->proven += u;
    }
    r->fresh = 0;
    if (r->gone >= sure && !r->mute) { r->mute = 1; r->gone = SURE; }
    else if (r->gone <= 2 && !(r->over && gone)) r->mute = 0;
    const float to = r->mute ? 0 : 1, by = 1.0f / HOP;       /* over 10 ms */
    for (int i = 0; i < n; i++) {
        r->vol = r->vol < to ? (r->vol + by < to ? r->vol + by : to) : (r->vol - by > to ? r->vol - by : to);
        out[i] *= r->vol;
    }
}

void escher_rx_reset(escher_t *m) {
    rx_t *r = m->rx;
    r->base = r->have = r->done = r->upto = 0; r->locked = 0; r->tried = 0; r->ended = -(SEARCH[1] + WIN) * H;
    r->next_search = (SEARCH[0] + 1) * H;
    for (int i = 0; i < FCROWS; i++) r->fcat[i] = -1;
    r->call[0] = r->grid[0] = 0;
    id_reset(&r->id);
    audio_reset(&r->au);
    dec_reset(m);
}

static int receive(escher_t *m, const float *in, int n, float *out, int audio) {
    rx_t *r = m->rx;
    int nout = 0, room = ESCHER_RX_MAX_OUT(n) - STEP * ESCHER_SPEECH_FRAME;
    if (r->audio != audio) { r->audio = audio; escher_rx_reset(m); }
    if (r->have + n > r->cap) {
        r->cap = r->have + n + RXMAX;
        r->buf = realloc(r->buf, sizeof(cpx) * (size_t)r->cap); r->cln = realloc(r->cln, sizeof(cpx) * (size_t)r->cap); r->mk = realloc(r->mk, (size_t)r->cap);
    }
    if (audio) r->have += audio_front(&r->au, in, n, r->buf + r->have);
    else { memcpy(r->buf + r->have, in, sizeof(cpx) * (size_t)n); r->have += n; }
    long now = r->base + r->have;
    for (;;) {
        if (!r->locked) {
            if (r->next_search > now) break;
            hit_t h;
            long at, end = r->next_search;
            r->tried = end;
            if (look(r, end, &h, &at)) { start(m, end, &h, at); dec_reset(m); r->due = -1; r->usual = 2; r->over = r->proven = 0;
                r->mute = end - r->ended < (SEARCH[1] + WIN) * H; r->gone = r->mute ? SURE : 0; r->vol = r->mute ? 0 : 1; }
            else r->next_search += EVERY * H;
            continue;
        }
        if (r->t0 + (double)(r->fr + WIN) * H * (1 + r->ppm) + 20 > (double)now) break;
        int heard = !r->first, got = track(m);
        if (got == 0 && (r->locked || !heard)) continue;     /* locked anew: the sound goes on. A false start: nothing to end */
        long f0 = r->fr - STEP + WIN - 1 - STEP;             /* number of the first frame handed over */
        float sum = 0;
        int said = nout;
        /* After a new lock in the middle of things the frames may overlap the
         * last ones heard, or leave a hole: keep the sound on time. */
        double from = r->t0 + (double)f0 * H * (1 + r->ppm);
        int late = got && r->due >= 0 ? (int)lrint((r->due - from) / H) : 0, t0 = late > 0 ? (late < STEP ? late : STEP) : 0;
        if (late < -8) late = -8;
        for (; late < 0; late++) {
            float v[NV] = {0}, csi[NC];
            for (int i = 0; i < NC; i++) csi[i] = -2;
            if (nout + ESCHER_SPEECH_FRAME <= room) nout += escher_decode_frame(m, v, csi, out + nout);
        }
        if (late < STEP) r->due = from + STEP * H * (1 + r->ppm);
        float vs[STEP][NV] = {{0}}, cs[STEP][NC];
        int nd = 0;
        for (int t = 0; t < STEP; t++) {
            float *v = vs[nd], *csi = cs[nd];
            memset(v, 0, sizeof vs[0]);
            for (int i = 0; i < NC; i++) csi[i] = -2;
            if (got == 2) {
                const float *x = r->x[WIN - 1 - STEP + t], *s = r->snr[WIN - 1 - STEP + t];
                float b[NDATA], bc[NDATA];
                for (int i = 0; i < NV; i++) v[i] = x[m->vb[i]];
                for (int i = 0; i < NC; i++) {
                    float a = r->q * 0.5f * (s[m->vb[2 * i]] + s[m->vb[2 * i + 1]]);
                    if (audio) a /= r->au.extra[WIN - 1 - STEP + t];
                    csi[i] = log10f(a < 1e-2f ? 1e-2f : a > 1e4f ? 1e4f : a);
                    sum += csi[i];
                }
                if (m->tap) m->tap(m->tap_ctx, r->t0 + (double)(f0 + t) * H * (1 + r->ppm), f0 + t, v, csi);
                for (int i = 0; i < NDATA; i++) { b[i] = v[DATA[i]]; bc[i] = csi[DATA[i] / 2]; v[DATA[i]] = 0; }
                id_push(&r->id, f0 + t, b, bc);
            }
            /* too weak, or gone: the decoder is told that it knows nothing */
            if (t >= t0 && nout + (nd + 1) * ESCHER_SPEECH_FRAME <= room) nd++;
        }
        if (nd) nout += decode_frames(m, vs[0], cs[0], nd, out + nout);
        gate(r, got, sum / (STEP * NC), out + said, nout - said);
        if (got == 2) r->vsnr = 10 * sum / (STEP * NC);
        if (r->id.found && r->id.call[0]) { memcpy(r->call, r->id.call, sizeof r->call); memcpy(r->grid, r->id.grid, sizeof r->grid); }
    }
    long keep = now - (SEARCH[1] + 8) * H;
    if (r->locked) { long k = (long)(r->t0 + (double)r->fr * H * (1 + r->ppm)) - 100; if (k < keep) keep = k; }
    if (keep > r->base) {
        long d = keep - r->base;
        memmove(r->buf, r->buf + d, sizeof(cpx) * (size_t)(r->have - d));
        memmove(r->cln, r->cln + d, sizeof(cpx) * (size_t)(r->have - d)); memmove(r->mk, r->mk + d, (size_t)(r->have - d));
        r->have -= d; r->base = keep;
        r->done = r->done > d ? r->done - d : 0; r->upto = r->upto > d ? r->upto - d : 0;
    }
    return nout;
}

int escher_rx(escher_t *m, const float *iq, int n, float *out) { return receive(m, iq, n, out, 0); }
int escher_rx_audio(escher_t *m, const float *audio, int n, float *out) { return receive(m, audio, n, out, 1); }

void escher_rx_status(const escher_t *m, escher_status_t *st) {
    const rx_t *r = m->rx;
    memset(st, 0, sizeof *st);
    st->sync = r->locked && !r->first;
    memcpy(st->callsign, r->call, sizeof st->callsign); memcpy(st->grid, r->grid, sizeof st->grid);
    if (!st->sync) return;
    st->blanked = (int)(1000 * r->blanked); st->cn0_db = r->cn0; st->value_snr_db = r->vsnr;
    st->freq_offset = (float)freq_at(r, (double)(r->base + r->have));
}

void escher_rx_tap(escher_t *m, escher_tap_fn fn, void *ctx) { m->tap = fn; m->tap_ctx = ctx; }

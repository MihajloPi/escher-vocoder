/* The receiver's input from an ordinary FM radio's loudspeaker. Included by
 * rx.inc. The radio's de-emphasis turns frequency back into phase, so between
 * 300 Hz and 3 kHz its audio is the signal's phase, at some volume and perhaps
 * upside down. There is no carrier to follow then, and the rest is a linear
 * problem. How noisy each moment is, is heard just above our signal: the stream
 * holds our band (re) and the band just above it (im) in place of I/Q. */
#define NFIR 301
#define QUIET 361             /* samples over which the noise is measured (15 ms) */
#define QUIET3 121            /* the same at every third sample */
#define FLOOR 1e-3f           /* the least noise there can be, against the signal's 1 rad */
#define SLOT 0.0057f          /* share of a click's energy in one value's slot */
#define ROUNDS 6              /* of looking for clicks */
#define NLOW 4                /* guesses at the radio's low cut */
static const float LOWCUT[NLOW] = {0.3f, 0.75f, 1.25f, 1.8f};
static const double AUDIO_SPREAD[NSHAPE] = {0.4, 0.2, 0.08, 0.4, 0.3, 0.04};

typedef struct {
    float ours[NFIR], above[NFIR], hist[2 * NFIR];
    int nh, skip;
    float inband, level;
    cpx *wave[NLOW];          /* the pilots' phase behind each of the low cuts */
    cpx *click, *clickab;     /* what one whole turn of phase does to the two bands */
    cpx *T, *E, *K, *V;
    float *sum1, *p0, *b0, *n0, *k, *kb, *e, *w, *ours_p, *c, *t;
    float extra[WIN];
} audio_t;

static void audio_path(double *path, int k) {
    memset(path, 0, sizeof(double) * NSHAPE);
    path[2] = -0.04; path[4] = LOWCUT[k]; path[5] = -0.02;
}

static void make_band(float *h, double lo, double hi) {
    double g[NFIR], re = 0, im = 0;
    for (int i = 0; i < NFIR; i++) {
        int k = i - NFIR / 2;
        double v = k ? (sin(2 * M_PI * hi / FS * k) - sin(2 * M_PI * lo / FS * k)) / (M_PI * k) : 2 * (hi - lo) / FS;
        g[i] = v * (0.5 - 0.5 * cos(2 * M_PI * i / (NFIR - 1)));
        re += g[i] * cos(M_PI * (lo + hi) / FS * k); im -= g[i] * sin(M_PI * (lo + hi) / FS * k);
    }
    for (int i = 0; i < NFIR; i++) h[i] = (float)(g[i] / sqrt(re * re + im * im));
}

static void audio_reset(audio_t *a) {
    memset(a->hist, 0, sizeof a->hist);
    a->nh = 0; a->skip = NFIR / 2;
}

static void audio_open(audio_t *a, const rfft_t *rlen, const rfft_t *rper, const cpx *pwave, cpx *const *shape) {
    float **f[10] = {&a->c, &a->t, &a->p0, &a->b0, &a->n0, &a->k, &a->kb, &a->e, &a->w, &a->ours_p};
    cpx **q[6] = {&a->click, &a->clickab, &a->T, &a->E, &a->K, &a->V};
    for (int i = 0; i < 10; i++) *f[i] = calloc(i < 2 ? RXMAX : LEN / 3, sizeof(float));   /* the last eight: a window at a third of the rate */
    for (int i = 0; i < 6; i++) *q[i] = calloc(LEN / 2 + 1, sizeof(cpx));
    make_band(a->ours, 230, 2240); make_band(a->above, 2350, 2850);
    double sa = 0, so = 0;
    for (int i = 0; i < NFIR; i++) { so += a->ours[i] * a->ours[i]; sa += a->above[i] * a->above[i]; }
    a->inband = (float)so;
    for (int i = 0; i < NFIR; i++) a->above[i] /= (float)sqrt(sa);
    for (int s = 0; s < 2; s++) {
        memset(a->t, 0, sizeof(float) * LEN);
        memcpy(a->t, s ? a->above : a->ours, sizeof(float) * NFIR);
        rfft(rlen, a->t, a->V);
        cpx *c = s ? a->clickab : a->click;
        for (int k = 1; k <= LEN / 2; k++) c[k].im = -(float)(LEN / 3) / (float)k * sqrtf(a->V[k].re * a->V[k].re + a->V[k].im * a->V[k].im);
    }
    for (int j = 0; j < NLOW; j++) {
        double p[NSHAPE];
        audio_path(p, j);
        a->wave[j] = calloc(PER / 2 + 1, sizeof(cpx));
        for (int k = 0; k <= PER / 2; k++) {                 /* the path, read off at this frequency */
            double x = (double)k * LEN / PER, v[2] = {0, 0}, u[2] = {0, 0};
            int i = (int)x;
            if (i > LEN / 2 - 1) i = LEN / 2 - 1;
            for (int s = 0; s < NSHAPE; s++) { v[0] += p[s] * shape[s][i].re; v[1] += p[s] * shape[s][i].im; u[0] += p[s] * shape[s][i + 1].re; u[1] += p[s] * shape[s][i + 1].im; }
            double l = v[0] + (x - i) * (u[0] - v[0]), ph = v[1] + (x - i) * (u[1] - v[1]);
            cpx g = {(float)(exp(l) * cos(ph)), (float)(exp(l) * sin(ph))};
            a->wave[j][k] = cmul(pwave[k], g);
        }
    }
    (void)rper;
    audio_reset(a);
}

static void audio_close(audio_t *a) {
    float *f[10] = {a->p0, a->b0, a->n0, a->k, a->kb, a->e, a->w, a->ours_p, a->c, a->t};
    cpx *q[6] = {a->click, a->clickab, a->T, a->E, a->K, a->V};
    for (int i = 0; i < 10; i++) free(f[i]);
    for (int i = 0; i < 6; i++) free(q[i]);
    for (int i = 0; i < NLOW; i++) free(a->wave[i]);
}

/* n samples of audio -> the two bands. Returns how many came out. */
static int audio_front(audio_t *a, const float *x, int n, cpx *out) {
    int k = 0;
    for (int i = 0; i < n; i++) {
        a->hist[a->nh] = a->hist[a->nh + NFIR] = x[i];
        a->nh = (a->nh + 1) % NFIR;
        if (a->skip) { a->skip--; continue; }
        out[k].re = dot(a->ours, a->hist + a->nh, NFIR);
        out[k++].im = dot(a->above, a->hist + a->nh, NFIR);
    }
    return k;
}

/* Noise around each sample: squares of the band above, smoothed by a raised
 * cosine, which a sum and a turning sum do in one go. */
static void noise_at(const float *b, int stride, int n, int quiet, float *out) {
    const int m = quiet / 2;
    const double th = 2 * M_PI / (quiet + 1), cr = cos(th), ci = sin(th), er = cos(th * (quiet + 1)), ei = sin(th * (quiet + 1));
    double s = 0, o = 0, re = 0, im = 0, ore = 0, oim = 0;
    for (int i = -m; i < n; i++) {                           /* window i-m .. i+m, weights 1 - cos(th * (1 .. quiet)) */
        double in = i + m < n ? (double)b[(i + m) * stride] * b[(i + m) * stride] : 0, one = i + m < n, r;
        double gone = i - m - 1 >= 0 ? (double)b[(i - m - 1) * stride] * b[(i - m - 1) * stride] : 0, left = i - m - 1 >= 0;
        s += in - gone; o += one - left;
        /* the oldest had weight angle th; everything turns back by one step, the new one enters at th * quiet */
        re -= gone * cr; im -= gone * ci; ore -= left * cr; oim -= left * ci;
        r = re * cr + im * ci; im = im * cr - re * ci; re = r;
        r = ore * cr + oim * ci; oim = oim * cr - ore * ci; ore = r;
        double qr = er * cr + ei * ci, qi = ei * cr - er * ci;
        re += in * qr; im += in * qi; ore += one * qr; oim += one * qi;
        if (i >= 0) { double v = (s - re) / (o - ore); out[i] = v > 0 ? (float)v : 0; }
    }
}

/* Of the signal itself, RMS, in n samples of the stream. Uses t and c. */
static float loudness(audio_t *a, const cpx *y, int n, int quiet) {
    double all = 0, p = 0, q = 0, se = 0;
    noise_at(&y[0].im, 2, n, quiet, a->t);
    for (int i = 0; i < n; i++) all += (double)y[i].re * y[i].re + (double)a->t[i] * a->t[i];
    float lo = (float)(1e-9 * all / n + 1e-30);
    for (int i = 0; i < n; i++) a->c[i] = a->t[i] + lo;
    float u = kth(a->c, n, n / 10);
    for (int i = 0; i < n; i++) {                            /* the clean moments count */
        double e = (a->t[i] + lo + u) / u;
        e = 1 / (e * e);
        se += e; p += e * y[i].re * y[i].re; q += e * a->t[i];
    }
    p /= se; q = p - a->inband * q / se;
    return (float)sqrt((q > 0.1 * p ? q : 0.1 * p) + 1e-30);
}

static hit_t acquire_audio(audio_t *a, const rfft_t *rper, const cpx *y, int n) {
    static float acc[PER], c[PER], s2[PER];
    static cpx A[PER / 2 + 1], C[PER / 2 + 1];
    hit_t best = {-1, 0, 0, 0, 1};
    float lv = loudness(a, y, n, QUIET);
    memset(acc, 0, sizeof acc);
    for (int i = 0; i < n; i++) acc[i % PER] += y[i].re / lv / (a->t[i] / (lv * lv) + FLOOR);
    rfft(rper, acc, A);
    for (int j = 0; j < NLOW; j++) {
        for (int i = 0; i <= PER / 2; i++) { cpx p = {a->wave[j][i].re, -a->wave[j][i].im}; C[i] = cmul(A[i], p); }
        irfft(rper, C, c);
        double sum = 0;
        int top = 0;
        const int low = PER * 9 / 10;
        for (int i = 0; i < PER; i++) { s2[i] = c[i] * c[i]; if (s2[i] > c[top] * c[top]) top = i; }
        kth(s2, PER, low);
        for (int i = 0; i < low; i++) sum += s2[i];
        float scale = 1.0f / ((float)sqrt(sum / low) * 1.27f + 1e-30f), p = fabsf(c[(top + PER - 1) % PER]), q = fabsf(c[top]), d = fabsf(c[(top + 1) % PER]);
        if (q * scale > best.score) {
            best.score = q * scale;
            best.start = top + 0.5 * (p - d) / (p - 2 * q + d - 1e-12f * q);
            best.pol = c[top] > 0 ? 1 : -1;
            best.freq = (float)j;                            /* not a frequency here: which low cut */
        }
    }
    return best;
}

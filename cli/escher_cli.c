/* Escher on files, for tests. Everything is raw 32-bit float:
 * speech at 16 kHz, deviation in Hz and I/Q pairs at 24 kHz.
 *   escher tx WEIGHTS speech.f32 deviation.f32 [CALL [GRID]]
 *   escher rx WEIGHTS iq.f32 speech.f32 [values.f32]
 *   escher rxaudio WEIGHTS audio.f32 speech.f32 [values.f32]
 * The last one takes an ordinary FM radio's loudspeaker audio, at 24 kHz.
 * values.f32 gets 134 numbers per frame received: where it starts in the
 * stream, its number, 88 values, 44 log10 SNRs. */
#include "escher.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void tap(void *f, double at, long n, const float *v, const float *c) {
    float a[2] = {(float)at, (float)n};
    fwrite(a, 4, 2, f); fwrite(v, 4, 88, f); fwrite(c, 4, 44, f);
}

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: escher tx|rx|rxaudio WEIGHTS IN OUT ...\n"); return 1; }
    escher_t *e = escher_open(argv[2]);
    FILE *in = fopen(argv[3], "rb"), *out = fopen(argv[4], "wb");
    if (!e || !in || !out) { fprintf(stderr, "cannot open the files\n"); return 1; }
    size_t k;
    if (!strcmp(argv[1], "tx")) {
        float x[480], d[ESCHER_TX_END_MAX];
        if (argc > 5 && escher_tx_set_id(e, argv[5], argc > 6 ? argv[6] : "")) fprintf(stderr, "callsign or grid not understood\n");
        while ((k = fread(x, 4, 480, in)) > 0) fwrite(d, 4, (size_t)escher_tx(e, x, (int)k, d), out);
        fwrite(d, 4, (size_t)escher_tx_end(e, d), out);
    } else {
        enum { N = 1440 };
        static float iq[2 * N], y[ESCHER_RX_MAX_OUT(N)];
        FILE *vf = argc > 5 ? fopen(argv[5], "wb") : NULL;
        if (vf) escher_rx_tap(e, tap, vf);
        const int audio = !strcmp(argv[1], "rxaudio");
        escher_status_t s = {0}, p = {0};
        long at = 0;
        clock_t t0 = clock(), worst = 0;
        while ((k = fread(iq, audio ? 4 : 8, N, in)) > 0) {
            clock_t a = clock();
            int n = audio ? escher_rx_audio(e, iq, (int)k, y) : escher_rx(e, iq, (int)k, y);
            a = clock() - a;
            if (a > worst) worst = a;
            fwrite(y, 4, (size_t)n, out);
            at += (long)k;
            escher_rx_status(e, &s);
            if (s.sync != p.sync || strcmp(s.callsign, p.callsign))
                fprintf(stderr, "%.2f s: %s, C/N0 %.1f dB-Hz, %+.0f Hz, values %.1f dB, %s %s\n", (double)at / 24000, s.sync ? "locked" : "searching", s.cn0_db, s.freq_offset, s.value_snr_db, s.callsign, s.grid);
            p = s;
        }
        double sec = (double)(clock() - t0) / CLOCKS_PER_SEC;
        fprintf(stderr, "%.1fx real time, longest step %.0f ms\n", (double)at / 24000 / sec, 1000.0 * (double)worst / CLOCKS_PER_SEC);
        if (vf) fclose(vf);
    }
    fclose(in); fclose(out); escher_close(e);
    return 0;
}

/* Simulated VHF/UHF radio link and ordinary narrow FM voice, for the test app.
 * Not part of the Escher library. MIT license. */
#ifndef RADIOSIM_H
#define RADIOSIM_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct radiosim radiosim_t;
typedef struct {
    float cn0_db;     /* signal power over noise density, dB-Hz */
    float tuning_hz;
    float fade_hz;    /* Rayleigh fading with this much Doppler, 0 = steady */
    int hills;        /* slow level changes, 6 dB rms */
    int gaps;         /* 200 ms without signal, every second */
    int noise;        /* 0 plain, 1 ignition (50 pulses/s), 2 power line */
} radiosim_set_t;

/* Two links opened with the same seed and run with the same settings fade alike. */
radiosim_t *radiosim_open(unsigned seed);
void radiosim_close(radiosim_t *s);
/* n I/Q pairs at 24 kHz and level 1, in place. */
void radiosim_run(radiosim_t *s, const radiosim_set_t *set, float *iq, int n);
/* Level in dB at -12 kHz ... +12 kHz of 2048 I/Q pairs, 512 points; a steady carrier of level 1 is at 0. */
void radiosim_spectrum(const float *iq, float *db);

/* Ordinary FM voice: 300-3000 Hz, pre-emphasis, limiter, peak deviation in Hz
 * (5000 as usual on 2 m, 2500 for 12.5 kHz channels); the receiver has a 15 or
 * 12 kHz wide filter, discriminator and de-emphasis. */
typedef struct fmvoice fmvoice_t;
fmvoice_t *fmvoice_open(float deviation);
void fmvoice_close(fmvoice_t *f);
/* n speech samples at 16 kHz (n even) -> 3 * n / 2 I/Q pairs at 24 kHz */
void fmvoice_tx(fmvoice_t *f, const float *speech, int n, float *iq);
/* n I/Q pairs (a multiple of 3) -> 2 * n / 3 speech samples. flat = 1: no
 * de-emphasis, what any FM signal sounds like on a receiver's data output. */
void fmvoice_rx(fmvoice_t *f, const float *iq, int n, float *speech, int flat);

/* The loudspeaker output of an ordinary FM radio, at 24 kHz: 12 kHz channel
 * filter, discriminator, de-emphasis, 300 Hz low cut, 3 kHz high cut. */
typedef struct fmradio fmradio_t;
fmradio_t *fmradio_open(void);
void fmradio_close(fmradio_t *f);
void fmradio_rx(fmradio_t *f, const float *iq, int n, float *audio);

#ifdef __cplusplus
}
#endif
#endif

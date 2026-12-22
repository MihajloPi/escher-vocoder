/* Simulated VHF/UHF radio link and ordinary narrow FM voice, for the test app.
 * Not part of the Escher library. MIT license. */
#ifndef ESCHER_INCLUDE_RADIOSIM_H_
#define ESCHER_INCLUDE_RADIOSIM_H_

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RadioSim RadioSim;
typedef struct {
  float cn0_db; /* signal power over noise density, dB-Hz */
  float tuning_hz;
  float fade_hz; /* Rayleigh fading with this much Doppler, 0 = steady */
  int hills;     /* slow level changes, 6 dB rms */
  int gaps;      /* 200 ms without signal, every second */
  int noise;     /* 0 plain, 1 ignition (50 pulses/s), 2 power line */
} RadioSimSettings;

/* Two links opened with the same seed and run with the same settings fade
 * alike. */
RadioSim* RadioSimOpen(unsigned seed);
void RadioSimClose(RadioSim* s);
/* n I/Q pairs at 24 kHz and level 1, in place. */
void RadioSimRun(RadioSim* s, const RadioSimSettings* set, float* iq, int n);
/* Level in dB at -12 kHz ... +12 kHz of 2048 I/Q pairs, 512 points; a steady
 * carrier of level 1 is at 0. */
void RadioSimSpectrum(const float* iq, float* db);

/* Ordinary FM voice: 300-3000 Hz, pre-emphasis, limiter, peak deviation in Hz
 * (5000 as usual on 2 m, 2500 for 12.5 kHz channels); the receiver has a 15 or
 * 12 kHz wide filter, discriminator and de-emphasis. */
typedef struct FmVoice FmVoice;
FmVoice* FmVoiceOpen(float deviation);
void FmVoiceClose(FmVoice* f);
/* n speech samples at 16 kHz (n even) -> 3 * n / 2 I/Q pairs at 24 kHz */
void FmVoiceTx(FmVoice* f, const float* speech, int n, float* iq);
/* n I/Q pairs (a multiple of 3) -> 2 * n / 3 speech samples. flat = 1: no
 * de-emphasis, what any FM signal sounds like on a receiver's data output. */
void FmVoiceRx(FmVoice* f, const float* iq, int n, float* speech, int flat);

/* The loudspeaker output of an ordinary FM radio, at 24 kHz: 12 kHz channel
 * filter, discriminator, de-emphasis, 300 Hz low cut, 3 kHz high cut. */
typedef struct FmRadio FmRadio;
FmRadio* FmRadioOpen(void);
void FmRadioClose(FmRadio* f);
void FmRadioRx(FmRadio* f, const float* iq, int n, float* audio);
#ifdef __cplusplus
}
#endif
#endif  // ESCHER_INCLUDE_RADIOSIM_H_

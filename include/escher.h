/* Escher: neural digital voice for VHF and UHF, constant envelope.
 * Plain C99, no dependencies beyond libm. MIT license.
 *
 * Speech is 16 kHz mono float in +-1. The signal is FM: the transmitter gives
 * the frequency deviation in Hz at 24 kHz, the receiver takes I/Q at 24 kHz.
 */
#ifndef ESCHER_INCLUDE_ESCHER_H_
#define ESCHER_INCLUDE_ESCHER_H_

#ifdef __cplusplus
extern "C" {
#endif

enum { kEscherSpeechRate = 16000 };
enum { kEscherSignalRate = 24000 };
enum { kEscherSpeechFrame = 480 }; /* speech samples per frame (30 ms) */
enum { kEscherSignalFrame = 720 }; /* signal samples per frame */

typedef struct Escher Escher;

/* Load a weights file (weights/escher.bin). NULL on failure. */
Escher* EscherOpen(const char* weights_path);
void EscherClose(Escher* e);

/* ---- transmit ---- */
/* Callsign and grid locator (4 or 6 characters) sent beside the voice; NULL or
 * "" sends none. Returns 0, or -1 if they cannot be packed. */
int EscherTxSetId(Escher* e, const char* callsign, const char* grid);
void EscherTxReset(Escher* e);
/* Feed speech, get the deviation in Hz. Any n; out needs room for
 * 3 * n / 2 + 720 samples. Returns the number of samples written. */
int EscherTx(Escher* e, const float* speech, int n, float* deviation);
/* End of transmission: sends what is left, then a moment of silence so that
 * the receiver gets the last word out. out needs room for
 * kEscherTxEndMax samples. */
enum { kEscherTxEndMax = (12 * 720) };
int EscherTxEnd(Escher* e, float* deviation);
/* For an I/Q transmitter or a simulation: deviation -> n I/Q pairs of level 1.
 * *phase is kept by the caller, 0 at the start. */
void EscherFm(const float* deviation, int n, double* phase, float* iq);

/* ---- receive ---- */
typedef struct {
  int sync; /* 1 while locked to a signal */
  /* parts per 1000 of the samples thrown away as bursts of noise */
  int blanked;
  float cn0_db;       /* signal power over noise density, dB-Hz */
  float freq_offset;  /* Hz */
  float value_snr_db; /* how clean the voice values are believed to be */
  char callsign[12];  /* last callsign read, "" if none */
  char grid[8];
} EscherStatus;

void EscherRxReset(Escher* e);
/* Feed n I/Q pairs, get speech. Returns the number of speech samples written
 * (0 while unlocked). When a signal ends the lock is kept for up to a second or
 * so, with silence as the speech. out needs room for ESCHER_RX_MAX_OUT(n)
 * samples. */
#define ESCHER_RX_MAX_OUT(n) (2 * (n) + 24000)
int EscherRx(Escher* e, const float* iq, int n, float* out);
/* The same from the loudspeaker (or headphone) audio of an ordinary FM radio,
 * n samples at 24 kHz, at any volume and either way up. Weak signals need I/Q:
 * this way takes a signal some 6 dB stronger, more in fading. Changing from one
 * to the other starts the receiver anew. */
int EscherRxAudio(Escher* e, const float* audio, int n, float* out);
void EscherRxStatus(const Escher* e, EscherStatus* st);

/* ---- for tests ---- */
/* One 480-sample speech frame -> 88 voice values, as the network gives them. */
void EscherEncodeFrame(Escher* e, const float* speech480, float* v88);
/* 88 received values + 44 log10 SNR -> speech. Returns samples written (0 or
 * more, up to 480). */
int EscherDecodeFrame(Escher* e, const float* v88, const float* csi44,
                      float* out);
/* on = 0: no random phases in the decoder, which makes it repeatable. */
void EscherDecoderNoise(Escher* e, int on);
/* Calls fn for every frame received: where it starts in the stream, its
 * number, its 88 values and 44 log10 SNRs (values NULL: frame not received). */
typedef void (*EscherTapFn)(void* ctx, double at, long frame, const float* v88,
                            const float* csi44);
void EscherRxTap(Escher* e, EscherTapFn fn, void* ctx);

#ifdef __cplusplus
}
#endif
#endif  // ESCHER_INCLUDE_ESCHER_H_

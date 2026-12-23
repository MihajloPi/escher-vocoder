# Using Escher in your own program

Everything is in `c/escher.h`: one opaque handle, a transmitter, a receiver and
their status. This guide covers adding the library to a program (in more ways, with
complete build files, in [library.md](library.md)), every function,
the rules for threads and memory, complete transmit and receive loops, real-time
audio, and how to connect real transmitters and receivers.

- [In one page](#in-one-page)
- [Adding it to a program](#adding-it-to-a-program)
- [Rules](#rules)
- [API reference](#api-reference)
- [Transmitting](#transmitting)
- [Receiving from I/Q](#receiving-from-iq)
- [Receiving from an FM radio's audio](#receiving-from-an-fm-radios-audio)
- [Real time](#real-time)
- [Tests and measurements](#tests-and-measurements)
- [Troubleshooting](#troubleshooting)
- [On the air](#on-the-air)

For what happens inside, see [how_it_works.md](how_it_works.md).

## In one page

| | |
|---|---|
| Speech | 16,000 samples a second, mono float, within ±1 |
| Transmitter output | FM deviation in Hz, 24,000 samples a second |
| Receiver input | I/Q pairs, interleaved floats, 24,000 pairs a second, any level; or an FM radio's audio at 24,000 samples a second |
| Receiver output | speech, 16,000 samples a second |
| Frame | 30 ms = 480 speech samples = 720 signal samples |
| Weights | `weights/escher.bin`, or the smaller `weights/escher_lite.bin`; each end may use either |
| Memory | about 69 MB per `escher_t`, 21 MB with Escher Lite |

```c
escher_t *e = escher_open("escher.bin");

escher_tx_reset(e);                                   /* before each transmission */
escher_tx_set_id(e, "W1AW", "FN31");
n = escher_tx(e, speech, count, deviation);           /* as often as you like */
n = escher_tx_end(e, deviation);                      /* at the end: send this too */

escher_rx_reset(e);                                   /* after transmitting or retuning */
n = escher_rx(e, iq, pairs, speech_out);              /* as the I/Q comes */
escher_rx_status(e, &status);                         /* lock, signal, callsign */

escher_close(e);
```

## Adding it to a program

### The files

Add `c/escher.c`, `c/escher.h`, `c/rx.inc`, `c/audio.inc` and `c/ident.inc`. Only
`escher.c` is compiled; it includes the three `.inc` files. Nothing else is needed:
plain C99 and the C maths library. A C++ program can include `escher.h` as it is.

`c/radiosim.c` and `c/radiosim.h` (a simulated radio link and ordinary FM) are not
part of the library. Add them only if you want to simulate.

### Compiler flags

**Always compile `escher.c` with optimisation and fast maths, in debug builds too.**
Without them the networks are several times slower and the receiver will not keep
up with real time.

| Compiler | Flags |
|---|---|
| GCC, Clang | `-O3 -ffast-math -std=c99`, link `-lm` |
| Visual Studio | `/O2 /fp:fast /Drestrict=__restrict` (MSVC's C compiler knows `restrict` only as `__restrict`) |

With GCC and Clang the inner product uses vector extensions; with Visual Studio on
x86 it uses SSE. The results are the same. `-march=native` (or `/arch:AVX2`) helps a
little more if the program only runs on the machine that built it.

### With CMake

The repository's `CMakeLists.txt` provides the targets `escher::escher` (the library)
and `escher::radiosim` (the simulation). They are always built optimised, whatever the
configuration. As a dependency it builds only the library:

```cmake
add_subdirectory(escher-vocoder)
target_link_libraries(my_program PRIVATE escher::escher)
```

FetchContent, an installed package (`find_package(escher)`), pkg-config, Visual
Studio projects, C++ and other languages: see [library.md](library.md).

### The weights

Ship `weights/escher.bin` (16.9 MB) with your program and give its path to
`escher_open`. It is read once, into memory; the file is not needed afterwards.
`escher_open` uses `fopen`: on Windows, give it a path that the C library can open
(the desktop app sets the UTF-8 code page in its manifest for this).

For a small processor, ship `weights/escher_lite.bin` (Escher Lite, 4.6 MB) instead.
Nothing else changes: the two files send the same signal, so the two ends may use
different ones. The quality of each pairing is in the
[README](../README.md#escher-lite-the-same-signal-on-a-small-processor).

## Rules

1. **One `escher_t` belongs to one thread at a time.** The transmitter and the
   receiver share working memory, so not even those two may run at the same time on
   the same `escher_t`. For full duplex, open two.
2. **One receiver at a time per process.** Some of the receiver's working memory
   is shared between all `escher_t` (static). Two transmitters in two threads, each
   on its own `escher_t`, are fine; one transmitter and one receiver in two threads,
   each on its own `escher_t`, are fine too. Several receivers, each on its own
   `escher_t`, called in turn from one thread are fine as well: the shared memory is
   only scratch within a call.
3. **Not on the real-time audio thread.** The receiver works in lumps: every 120 ms
   of signal it solves a window, which took up to about 50 ms on a 2018 desktop CPU
   (on average much less). Run it on a thread of its own
   and keep speech queued ahead of the loudspeaker (see [Real time](#real-time)).
4. **Resets.** Call `escher_tx_reset` before each transmission and
   `escher_rx_reset` after transmitting or after changing frequency, so that old
   signal is not mixed with new.
5. **The same signal at both ends.** Stations understand each other when their
   weights have the same signal number (Escher 1 now); the code's own version
   does not matter. See
   [Weights and compatibility](../README.md#weights-and-compatibility).

## API reference

### Constants

| Name | Value | Meaning |
|---|---|---|
| `ESCHER_SPEECH_RATE` | 16000 | speech samples per second |
| `ESCHER_SIGNAL_RATE` | 24000 | signal samples (deviation, I/Q pairs, radio audio) per second |
| `ESCHER_SPEECH_FRAME` | 480 | speech samples per 30 ms frame |
| `ESCHER_SIGNAL_FRAME` | 720 | signal samples per frame |
| `ESCHER_TX_END_MAX` | 8640 | room `escher_tx_end` needs |
| `ESCHER_RX_MAX_OUT(n)` | 2n + 24000 | room the receivers need for n input samples |

### Opening and closing

```c
escher_t *escher_open(const char *weights_path);
void escher_close(escher_t *e);
```

`escher_open` reads the weights file and prepares everything: about 0.1 s on a
desktop computer. It returns NULL if the file cannot be opened, is not an Escher
weights file of version 2, or is shorter than its header says. `escher_close(NULL)`
does nothing.

### Transmitter functions

```c
int  escher_tx_set_id(escher_t *e, const char *callsign, const char *grid);
void escher_tx_reset(escher_t *e);
int  escher_tx(escher_t *e, const float *speech, int n, float *deviation);
int  escher_tx_end(escher_t *e, float *deviation);
void escher_fm(const float *deviation, int n, double *phase, float *iq);
```

**`escher_tx_set_id`** sets the callsign and Maidenhead grid locator (4 or 6
characters) sent beside the voice, every 2.4 s. Letters in either case. `NULL` or
`""` as the callsign sends none (the grid alone cannot be sent). Returns 0, or −1 if
they cannot be packed, and then sends none. What fits: one or two characters, a
digit, and up to three letters (`W1AW`, `YT1GS`, `2E0ABC`), but not four letters
after the digit or a slash (`W1AW/P`). It may be called at any time, also during a
transmission; it takes effect from the next frame and stays set across
`escher_tx_reset`.

**`escher_tx_reset`** starts a new transmission: clears the encoder's history,
the speech not yet sent, the filters and the frame count (so the pilot pattern and
callsign block start from the beginning).

**`escher_tx`** takes `n` speech samples, any number at a time, and writes the
deviation in Hz for every complete frame it now has: 720 samples per 480 speech
samples. Leftover samples are kept for the next call. Returns the number of
deviation samples written; `deviation` needs room for `3 * n / 2 + 720`. If every
call since the reset gave a multiple of 480 samples, it returns exactly `3 * n / 2`.

**`escher_tx_end`** finishes a transmission: it pads the last frame with silence and
adds 10 frames (300 ms) of complete silence, which tell the receiver that this is
the end and let it get the last word out. Returns the number of samples written,
at most `ESCHER_TX_END_MAX` (up to 11 frames). **Always send this**, or the last
word is lost and the receiver takes longer to go quiet.

**`escher_fm`** turns deviation into I/Q of level 1, for an I/Q transmitter or a
simulation: `n` deviation samples in, `n` pairs (`2n` floats) out. Keep `*phase` from
call to call (0 at the start); it stays within ±π.

### Receiver functions

```c
void escher_rx_reset(escher_t *e);
int  escher_rx(escher_t *e, const float *iq, int n, float *out);
int  escher_rx_audio(escher_t *e, const float *audio, int n, float *out);
void escher_rx_status(const escher_t *e, escher_status_t *st);
```

**`escher_rx_reset`** forgets the stream, the lock and the callsign read.

**`escher_rx`** takes `n` I/Q pairs (`2n` floats, I first), any number at a time,
and returns the number of speech samples written to `out`. It returns 0 while
there is no signal, and otherwise speech in lumps of 1920 samples (four frames) after
each 120 ms of signal. Right after a lock it catches up on the half second before
it, so the first call that returns speech may return more, and so may a call given
a long stretch of signal at once.
`out` needs room for `ESCHER_RX_MAX_OUT(n)` samples. When a signal ends, the lock is
held for up to a second or so (it may be a fade) with silence as the speech.

**`escher_rx_audio`** is the same for an ordinary FM radio's loudspeaker or headphone
audio: `n` samples at 24 kHz. Switching between `escher_rx` and `escher_rx_audio`
resets the receiver.

**`escher_rx_status`** fills in:

| Field | Meaning |
|---|---|
| `int sync` | 1 while locked to a signal (confirmed: not on the first, unproven window) |
| `int blanked` | parts per 1000 of the samples the noise blanker threw away (I/Q only) |
| `float cn0_db` | signal power over noise density, dB-Hz. From I/Q within about 1 dB, from 20 dB-Hz up; from radio audio a rough estimate |
| `float freq_offset` | how far the signal is off tune, Hz, now (I/Q only; 0 from radio audio) |
| `float value_snr_db` | how clean the voice values are believed to be, dB: 10 × mean log10 SNR of the values handed over |
| `char callsign[12]`, `char grid[8]` | the last callsign and grid read, `""` if none. Kept after the signal goes, until `escher_rx_reset` |

When `sync` is 0, only the callsign and grid are filled in; the rest is 0.

### Functions for tests

```c
void escher_encode_frame(escher_t *e, const float *speech480, float *v88);
int  escher_decode_frame(escher_t *e, const float *v88, const float *csi44, float *out);
void escher_decoder_noise(escher_t *e, int on);
typedef void (*escher_tap_fn)(void *ctx, double at, long frame, const float *v88, const float *csi44);
void escher_rx_tap(escher_t *e, escher_tap_fn fn, void *ctx);
```

**`escher_encode_frame`**: one 480-sample frame through the encoder, 88 values out
(44 pairs; only the first of each pair is sent). Uses and updates the transmitter's
encoder state.

**`escher_decode_frame`**: 88 values and 44 log10 SNRs (−2 … 4; −2 = nothing known)
through the decoder. Returns the number of speech samples written: 480, except 0
for the first frame after a reset, as the decoder's window fills. Uses and updates
the receiver's decoder state. Together the two let you test the networks without a
signal: encode, add noise, decode.

**`escher_decoder_noise(e, 0)`** turns off the random phases in the decoder's
noise part, which makes its output repeatable; `1` turns them back on (the default).

**`escher_rx_tap`** calls `fn` for every frame the receiver hands to the decoder,
from inside `escher_rx`: where in the stream it starts (in signal samples since the
last reset), its number, its 88 values (the empty slots and the two data slots
included) and the 44 log10 SNRs. A `NULL` values pointer would mean a frame not
received; the code now calls it for received frames only. `NULL` as `fn` turns it off.
`escher rx ... values.f32` in the command-line tool writes exactly this.

## Transmitting

### Preparing the speech

- **16 kHz, mono, float within ±1.** Resample from 48 or 44.1 kHz with a proper
  resampler (one with a low-pass filter); do not drop samples.
- **Level.** The transmitted power does not depend on it, but the encoder works on
  log spectra and was trained on speech at normal levels. The voices in `app/voices`
  are at about −28 dBFS rms with peaks near −10 dBFS; speech in that region is safe.
  Do not let it clip.
- **No processing.** No pre-emphasis, compressor, limiter or tone controls: the
  encoder expects plain speech, and a transmitter's audio processing does not apply
  to this signal. Background noise is fine (training included noise and rooms).
- **No noise gate that gives complete silence.** 300 ms of complete silence is
  how the end of a transmission is marked; a gate that silences the pauses between
  words makes the receiver mute early. A gate that only turns the level down is
  harmless.

### A transmit loop

```c
#include "escher.h"
#include <stdio.h>

/* Speech from `in` (raw float, 16 kHz) to deviation in `out` (raw float, 24 kHz). */
int transmit(escher_t *e, FILE *in, FILE *out) {
    float speech[480], dev[3 * 480 / 2 + 720], tail[ESCHER_TX_END_MAX];
    size_t k;
    escher_tx_reset(e);
    if (escher_tx_set_id(e, "W1AW", "FN31PR") != 0) fprintf(stderr, "callsign not sent\n");
    while ((k = fread(speech, sizeof(float), 480, in)) > 0) {
        int n = escher_tx(e, speech, (int)k, dev);
        fwrite(dev, sizeof(float), (size_t)n, out);
    }
    fwrite(tail, sizeof(float), (size_t)escher_tx_end(e, tail), out);
    return 0;
}
```

In a live program, call `escher_tx` with whatever the sound card gives (say 10 or
20 ms at a time); the deviation comes out in steps of 720 samples.

### Into a transmitter

**FM modulator that takes frequency samples** (SDR transmitters with an FM block,
many radio chips, a GNU Radio FM modulator): the deviation is what it wants, in Hz.
Scale so that 3,600 Hz fits within its range. At another sample rate, resample the
deviation (24 kHz to 48 kHz is a simple 1:2 with a good low-pass). If it takes
8-bit samples, carry the rounding error on to the next sample (error feedback), so
that the noise of the rounding does not land in Escher's band.

**I/Q transmitter**: `escher_fm` gives I/Q of constant level at 24 kHz; resample to
the transmitter's rate and send it at the carrier frequency.

**An FM radio's audio input.** The signal is frequency, flat from 400 Hz to 2 kHz,
so it needs an input that changes the frequency in proportion to the voltage
without pre-emphasis, limiter or filters in between: on many radios the data or
"9600 baud" input. Set the level so that 3.5 kHz peak deviation is reached and not
exceeded. The receiver learns a little tilt and filtering of the transmitter's
audio path from the pilots, but the microphone input, with pre-emphasis and a
limiter, has not been tested and is not expected to work well.

**Deviation.** Half the intended deviation costs about 6 dB of range. 1.7 times too
much does no harm to reception; twice too much breaks reception from I/Q and also
widens the signal beyond its channel.

**The stream may not slip.** Escher keeps time by its own frames. If the
transmitter pauses (an underrun of the sound card or SDR buffer), leave out as many
samples as the pause lasted, rather than delaying everything after it. A hole of
0.3 ms is harmless; everything after it coming 0.3 ms late, again and again, is not.

**Sample clock.** Tested to 50 parts per million off; the receiver follows up to
±200 ppm.

**Keying.** Start sending the moment the transmitter is keyed and steady: the
signal carries the pilots even in silence. The receiver needs about half a second
of signal to find it, but then decodes from about half a second before the moment
it found it, so a transmission that starts with speech loses little. Send the
output of `escher_tx_end` before unkeying.

## Receiving from I/Q

1. **24,000 complex samples a second.** From an SDR, filter and decimate to
   24 kHz complex. Keep the full ±12 kHz: that is what lets it find signals up to
   8.5 kHz off tune and follow Doppler. The level does not matter (the receiver
   measures everything relative to the noise), but it must not clip, and an AGC
   that changes the level quickly looks like fading to the receiver.
2. **Feed it as it comes**, any number of pairs at a time:
   `n = escher_rx(e, iq, pairs, out)`, with room for `ESCHER_RX_MAX_OUT(pairs)` in `out`.
3. **Play what comes out as it is.** No squelch, de-emphasis or filter: the
   receiver mutes itself when the signal goes. Do not add a mute that acts on a
   short drop in signal: in weak, fading signals that takes away words.
4. **Show the status** a few times a second: `escher_rx_status`.
5. **After transmitting or retuning**, `escher_rx_reset`.

```c
#include "escher.h"
#include <stdio.h>
#include <string.h>

/* I/Q from `in` (raw float pairs, 24 kHz) to speech in `out` (raw float, 16 kHz). */
int receive(escher_t *e, FILE *in, FILE *out) {
    enum { N = 1440 };                                     /* 60 ms at a time */
    static float iq[2 * N], speech[ESCHER_RX_MAX_OUT(N)];
    escher_status_t st, last = {0};
    size_t k;
    escher_rx_reset(e);
    while ((k = fread(iq, 2 * sizeof(float), N, in)) > 0) {
        int n = escher_rx(e, iq, (int)k, speech);
        fwrite(speech, sizeof(float), (size_t)n, out);
        escher_rx_status(e, &st);
        if (st.sync != last.sync || strcmp(st.callsign, last.callsign))
            fprintf(stderr, "%s  %.0f dB-Hz  %+.0f Hz  %s %s\n", st.sync ? "locked" : "searching",
                    st.cn0_db, st.freq_offset, st.callsign, st.grid);
        last = st;
    }
    return 0;
}
```

**Reading the status.** `cn0_db` is the signal's strength independently of
bandwidth (subtract 41 dB for the SNR in 12.5 kHz). In the measurements in the
README, speech is rough at 31 dB-Hz (PESQ 1.6), good from about 40 dB-Hz (2.4) and
hardly improves above about 46 dB-Hz (2.6). `freq_offset` shows how far off tune the signal is: it is followed
up to ±8.5 kHz, but a receiver tuned closer leaves more room for Doppler and drift.
`blanked` above a few parts per 1000 means impulse noise is being taken out.

## Receiving from an FM radio's audio

When there is no SDR, `escher_rx_audio` takes the audio of an ordinary FM receiver,
tuned to the signal:

- the **loudspeaker or headphone** output, which has the radio's de-emphasis: that
  is what the receiver expects. A flat data output (discriminator, "9600 baud") is not;
- **squelch open**, noise reduction, tone controls and any voice processing off;
- any volume that does not clip, either polarity;
- resampled to 24 kHz mono (from 48 kHz, 2:1 with a low-pass).

It needs about 6 dB more signal than I/Q, more in fading, and has only been tested
with simulated radios (`fmradio_rx` in `c/radiosim.c` is the radio it was tested
with: 12 kHz channel filter, discriminator, de-emphasis, 300 Hz low cut, 3 kHz high cut).
The status has no frequency offset and only a rough `cn0_db`.

## Real time

A live program has three clocks: the sound card or SDR delivering samples, Escher
working in lumps, and the loudspeaker taking samples. The desktop app
(`desktop/engine.cpp`) is a complete example; the Mac app (`app/Engine.swift`) does
the same in Swift. The pattern:

```
audio input callback ──► ring buffer ──► worker thread ──► ring buffer ──► audio output callback
   (real-time thread,                  (escher_tx/escher_rx,               (real-time thread,
    never blocks)                       may take 30-90 ms at times)          never blocks)
```

- **Rings, not locks, between the audio threads and the worker.** A ring with one
  writer and one reader and atomic indices (`desktop/ring.h`) never makes the audio
  thread wait.
- **Keep speech queued ahead of the loudspeaker.** The receiver hands over 120 ms at
  a time, and a step can take longer than usual. Start
  playing once 120 ms are queued (the apps keep 120 to 160 ms), play silence when the
  queue runs dry and start again once it has filled. If the queue grows beyond a
  few hundred ms (the sound card's clock is slower than the SDR's), drop the oldest.
- **Let the worker wait on the output.** The desktop app's worker only produces
  more while less than 160 ms is queued for the loudspeaker, so the delay stays
  short.
- **Threads with a large stack.** The receiver keeps some large arrays on the
  stack. The default stack of a secondary thread is 512 KB on macOS; give the worker
  4 to 8 MB (`pthread_attr_setstacksize`, or the stack size of `CreateThread`).
- **Priority.** Give the worker a high priority (Windows
  `THREAD_PRIORITY_ABOVE_NORMAL`, macOS `QOS_CLASS_USER_INTERACTIVE`).

**Speed.** One core, receiving / transmitting: Apple M5 Max 20 / 60 times real time,
Escher Lite 50 / 350; AMD Ryzen 5 2600 (2018) 7 / 11, Escher Lite 16 / 90. The
receiver's slowest single step on the Ryzen was about 50 ms. `c/speed_test.c` measures
your machine.

## Tests and measurements

- **Simulate** with `c/radiosim.h`: `radiosim_run` adds noise at a given C/N0,
  mistuning, Rayleigh fading, slow level changes, dropouts and impulse noise to I/Q
  of level 1; `fmvoice_tx`/`fmvoice_rx` are ordinary FM voice for comparison;
  `fmradio_rx` is an FM radio's loudspeaker output. Two `radiosim_t` opened with the
  same seed and run with the same settings fade alike, for a fair comparison.
- **The networks alone:** `escher_encode_frame`, noise of your own, `escher_decode_frame`,
  with `escher_decoder_noise(e, 0)` for repeatable output.
- **What the receiver saw:** `escher_rx_tap`, or `escher rx ... values.f32` from the
  command line.
- **End to end:** `escher-desktop --selftest` runs 10 seconds of speech through the
  transmitter, the simulated link and the receiver and checks lock, callsign and
  speech level. The settings come from the `ESCHER_*` environment variables
  ([desktop_app.md](desktop_app.md#command-line-and-environment)).
- `tools/quality.py` and `tools/gain.py` measure speech quality (PESQ, STOI) against
  signal strength ([building.md](building.md#python-tools)).

## Troubleshooting

| What happens | Why, and what to do |
|---|---|
| `escher_open` returns NULL | wrong path; a weights file from another version; a truncated download (it must be 16,923,472 bytes) |
| Never locks, strong signal | not 24 kHz complex; I and Q not interleaved; clipping; more than 8.5 kHz off tune; deviation far too high (twice too much breaks I/Q reception) |
| Never locks from radio audio | squelch closed; radio's noise reduction or voice processing on; flat data output instead of loudspeaker audio; signal too weak (needs about 6 dB more than I/Q) |
| Locks, but the speech is garbled at a strong signal | the transmitter's stream slips (underruns); speech at the wrong sample rate; pre-emphasis or a limiter in the transmitter's audio path; different weights at the two ends |
| Speech stutters | the receiver runs on the audio thread, or the queue ahead of the loudspeaker is too short; the computer is too slow (see Speed) |
| The last word is cut off | `escher_tx_end` not sent |
| Mutes between words | a noise gate before the transmitter making complete silence |
| No callsign shown | not in the form that can be packed (`escher_tx_set_id` returned −1); a weak signal needs a few 2.4 s blocks |
| Old callsign still shown | it is kept until `escher_rx_reset` |
| Crash in a thread | the thread's stack is too small (macOS: 512 KB by default); or two receivers at once |

## On the air

In many countries amateur transmissions may not hide their meaning. Escher is
publicly documented (this repository, its source and its weights), but make sure that
this is enough under the rules where you transmit. Identify as your licence requires:
the callsign sent beside the voice is a convenience and may not count as
identification on its own.

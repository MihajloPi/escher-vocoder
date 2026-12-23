# Escher v1.0

by Pieter Ibelings (N4IP) and Claude

**E**nvelope-**S**teady **C**ontinuous-p**H**ase **E**ncoded **R**adio.

Neural digital voice for VHF and UHF radio. Speech goes out as a
constant-envelope signal that an FM transmitter can send, and comes back as
16 kHz speech, at signal levels where ordinary FM is only noise.
It is made to sound like the person talking, without the robotic, buzzy sound
common in digital vocoders.

Escher is based on [**Mondrian**](https://github.com/ibelinp/mondrian-vocoder), its sister for HF and SSB radios.

<img src="docs/icon.png" width="140" alt="Escher icon: an FM wave of constant height">

## Hear it

[![Spectrograms of the original, ordinary FM and Escher](docs/demo.png)](https://ibelinp.github.io/escher-vocoder-demo/)

Click the picture to play the video and samples on the [listening page](https://ibelinp.github.io/escher-vocoder-demo/) (GitHub
does not play them here). The video is 31 seconds ([file](docs/demo.mp4)): the original, then ordinary FM, then
Escher, with the same transmitter power and the same noise (37 dB-Hz: in a 12.5
kHz channel the noise is 2.5 times as strong as the signal). The FM has the usual
5 kHz deviation.

| | Original | Ordinary FM | Escher |
|---|---|---|---|
| Low-voiced man, 37 dB-Hz | [WAV](docs/audio/low_voiced_man_original.wav) | [WAV](docs/audio/low_voiced_man_37dB_fm.wav) | [WAV](docs/audio/low_voiced_man_37dB_escher.wav) |
| Low-voiced man, 34 dB-Hz | | [WAV](docs/audio/low_voiced_man_34dB_fm.wav) | [WAV](docs/audio/low_voiced_man_34dB_escher.wav) |
| Japanese woman, 37 dB-Hz | [WAV](docs/audio/japanese_woman_original.wav) | [WAV](docs/audio/japanese_woman_37dB_fm.wav) | [WAV](docs/audio/japanese_woman_37dB_escher.wav) |
| Japanese woman, 34 dB-Hz | | [WAV](docs/audio/japanese_woman_34dB_fm.wav) | [WAV](docs/audio/japanese_woman_34dB_escher.wav) |

Neither voice was used in training. The radio link is simulated; the codec is the
C library in this repository. Sources: [app/voices](app/voices/README.md).

## What it does

![Speech quality against signal strength](docs/quality.png)

| Signal over noise density | Escher, from I/Q | Escher, from an FM radio's loudspeaker | FM, 5 kHz deviation | FM, 2.5 kHz |
|---|---|---|---|---|
| 31 dB-Hz | 1.60 | no reception | noise | noise |
| 34 | 1.98 | no reception | noise | noise |
| 37 | 2.23 | no reception | noise | noise |
| 40 | 2.44 | 1.18 | 1.12 | 1.08 |
| 43 | 2.50 | 2.35 | 1.13 | 1.11 |
| 46 | 2.58 | 2.55 | 1.29 | 1.22 |
| 49 | 2.59 | 2.56 | 1.59 | 1.41 |
| 52 | 2.58 | 2.60 | 1.77 | 1.53 |
| 60 | 2.61 | 2.58 | 2.10 | 1.86 |

PESQ, mean of 10 speakers, steady signal, same transmitter power, simulated. FM
at 5 kHz is what most 2 m and 70 cm radios send; 2.5 kHz is for 12.5 kHz
channels. PESQ also counts against FM that its audio stops at 3 kHz. The I/Q
column was checked with real radio chips over a cable, from 28 to 60 dB-Hz:
within 0.05.

- **Two receivers for one signal.** From I/Q for the best range, or from the
  loudspeaker audio of an ordinary FM radio when there is no SDR.
- **Finds and follows the signal by itself:** up to 8.5 kHz off tune, sliding up to
  400 Hz per second, in fading up to 120 Hz (mobile and aircraft).
- **Noise blanker** for ignition and power line noise.
- **Callsign and grid locator** are sent beside the voice, every 2.4 seconds.
- **Plain C99, no dependencies,** one weights file: 17 MB, or 4.6 MB for [Escher Lite](#escher-lite-the-same-signal-on-a-small-processor).

## Measured on the bench, against RADE BBFM and FM

![Speech quality of Escher, RADE BBFM and FM against signal strength](docs/compare/pesq.png)

Escher, [RADE BBFM](https://freedv.org/rade-bbfm/) and ordinary FM with the same carrier
power, from a Rohde & Schwarz SMCV100B through a 30 dB attenuator and cable into an Icom
IC-R8600 (points, with 95 % confidence intervals), and simulated (lines). Steady signal and
Rayleigh fading at 25 Hz; received from I/Q (SDR) and through an FM radio's discriminator.

Signal needed for less than 20 % of words wrong (Whisper speech recogniser), measured by
cable:

| Receiver | System | Steady | Fading 25 Hz |
|---|---|---|---|
| SDR (I/Q) | **Escher** | **33.0 dB-Hz** (−134.8 dBm) | **37.2 dB-Hz** (−130.6 dBm) |
| | RADE BBFM, its own sync | 40.7 (−127.1) | 44.1 (−123.7) |
| | RADE BBFM, ideal sync | 38.2 (−129.6) | 40.8 (−127.0) |
| FM radio | **Escher** | **41.4** (−126.4) | **43.6** (−124.2) |
| | RADE BBFM, its own sync | 42.5 (−125.3) | 46.0 (−121.8) |
| | FM, 5 kHz deviation | 48.8 (−119.0) | over 55 |

dBm at the input of this receiver (noise figure 6.2 dB). "Ideal sync" is told the signal's
timing and tuning, which no real receiver knows. On strong signals RADE BBFM scores higher
PESQ, about 2.7 against 2.5, but PESQ is known to judge neural vocoders unreliably: in a
first blind listening test at 55 dB-Hz, Escher was preferred in 13 of 20 pairs (one
listener). Escher is the larger of the two: about 15 million weights against 2.7 million,
and about 10 times the processing to receive, still only a twentieth of one core of a recent
Mac. Method, word errors, impairments, the listening test, processing and limits:
[docs/comparison.md](docs/comparison.md).

## Escher Lite: the same signal on a small processor

Escher Lite is a second, smaller pair of networks for the same signal on the air. It is meant
for small processors. You choose the size by the weights file you load; the C library is the same.

| Weights file | Transmitter | Receiver | File size |
|---|---|---|---|
| `weights/escher.bin` | 4.1 M weights | 11.1 M weights | 17 MB |
| `weights/escher_lite.bin` | 0.4 M weights | 2.6 M weights | 4.6 MB |

**Mix and match.** Both sizes send and receive the same signal, so any station understands any
other: a Lite handheld can talk to a full Escher station and back, with nothing to set. The
receiver decides most of the sound; the Lite transmitter costs almost nothing.

### Quality for each pairing

![Speech quality over signal strength for each pairing](docs/lite/pesq.png)

PESQ against the original recording, simulated channel, received from I/Q, six voices kept out
of training (higher is better):

| Transmitter → receiver | 60 dB-Hz | 43 | 37 | 34 | 31 | 43, fading 13 Hz |
|---|---|---|---|---|---|---|
| Escher → Escher | 2.60 | 2.45 | 2.24 | 2.00 | 1.63 | 2.44 |
| Lite → Escher | 2.59 | 2.42 | 2.21 | 1.98 | 1.58 | 2.40 |
| Escher → Lite | 2.35 | 2.28 | 2.14 | 1.86 | 1.53 | 2.23 |
| **Lite → Lite** | 2.35 | 2.28 | 2.12 | 1.90 | 1.51 | 2.27 |
| RADE BBFM, ideal sync | 2.46 | 2.28 | 1.23 | 1.07 | 1.04 | 1.65 |

Lite is about the size of RADE BBFM. On strong signals the two score alike; on weak and fading
signals Lite keeps working where RADE BBFM stops, as full Escher does.

### Processing

One core of an Apple M5 Max, this C library, milliseconds of processing per second of speech:

| | Escher | Lite | Lite needs |
|---|---|---|---|
| Transmit, the network | 15.2 | 2.0 | about 1/8 |
| Receive, the network | 42.6 | 8.6 | about 1/5 |
| Receive, all of it, signal locked | 50.6 | 19.9 | about 2/5 |
| Searching for a signal | 20.5 | 20.3 | the same |
| Memory | 69 MB | 21 MB | about 1/3 |

Listen, at the same signal as the samples at the top of this page:

| | Escher | Escher Lite |
|---|---|---|
| Low-voiced man, 37 dB-Hz | [WAV](docs/audio/low_voiced_man_37dB_escher.wav) | [WAV](docs/audio/low_voiced_man_37dB_lite.wav) |
| Low-voiced man, 34 dB-Hz | [WAV](docs/audio/low_voiced_man_34dB_escher.wav) | [WAV](docs/audio/low_voiced_man_34dB_lite.wav) |
| Japanese woman, 37 dB-Hz | [WAV](docs/audio/japanese_woman_37dB_escher.wav) | [WAV](docs/audio/japanese_woman_37dB_lite.wav) |
| Japanese woman, 34 dB-Hz | [WAV](docs/audio/japanese_woman_34dB_escher.wav) | [WAV](docs/audio/japanese_woman_34dB_lite.wav) |

## The signal

| | |
|---|---|
| Envelope | constant, so any FM power amplifier can send it at full power |
| Occupied bandwidth (99%) | 6.1 kHz |
| Power outside 12.5 kHz | -50 dB |
| Power in the next 12.5 kHz channel | -74 dB |
| Deviation | 3.5 kHz peak, 1.04 kHz rms |
| Audio band of the drive | 400 to 2,067 Hz |
| Frame | 30 ms: 44 voice values, 12 pilots, 2 data bits |
| Delay, mouth to ear | 278 ms, without sound cards, radios and computing |

![Transmitted spectrum](docs/spectrum.png)

There is no bitstream and no conventional speech codec. A neural encoder turns
speech into 44 numbers every 30 ms, those numbers steer the phase of the
transmitter, and a neural decoder turns what is received back into speech. Weak
signals make the voice rougher little by little instead of cutting it off.

![Block diagram: the encoder and decoder are neural networks; modulation, search, tracking and the noise blanker are fixed signal processing](docs/blocks.png)

## Use it

```c
#include "escher.h"

escher_t *e = escher_open("weights/escher.bin");

/* transmit: 16 kHz speech in, FM deviation in Hz out, 24,000 a second */
escher_tx_set_id(e, "W1AW", "FN31");
int n = escher_tx(e, speech, 480, deviation);

/* receive: 24 kHz I/Q in, 16 kHz speech out */
int m = escher_rx(e, iq, 1440, speech_out);
```

Compile `c/escher.c` with `-O3 -ffast-math` and link the maths library. See
[docs/using_escher.md](docs/using_escher.md) for buffers, threads, sample rates
and how to drive an FM transmitter.

On files, from the command line:

```
make -C c
build/escher tx weights/escher.bin speech.f32 deviation.f32 W1AW FN31
build/escher rx weights/escher.bin iq.f32 speech.f32
build/escher rxaudio weights/escher.bin audio.f32 speech.f32
```

One core of an Apple M5 Max receives at about 20 times real time and transmits
at about 60 times, with 69 MB of memory. With `weights/escher_lite.bin` it receives
at about 50 times real time and transmits at about 350 times, with 21 MB.

**Mac app:** `app/build.sh weights/escher.bin` builds `build/Escher.app`.
It sends your voice or a recording through a simulated radio link, next to
ordinary FM, with sliders for signal strength, tuning and fading, and switches
for Escher or Escher Lite at each end.

## Weights and compatibility

**Current: Escher v1.0** (signal Escher 1, weights 1.0)

| Signal | Weights | Date | File | Works with |
|---|---|---|---|---|
| Escher 1 | 1.0 | 19 December 2026 | [`weights/escher.bin`](weights/escher.bin) | every station using Escher 1 |

Stations can talk to each other when the signal number is the same:

- **The weights number after the point** changes when the receiving side gets
  better and the signal stays the same. Old and new still work together.
- **The signal number** changes when old and new no longer understand each other.
- The version of the app or the library says nothing about this.

Programs should show the signal number to the user. The weights file does not hold
these numbers; its SHA-256 tells which one it is:

```
22f1fe8cf3c6b863cb18235bbdb233d34abbe9fc511cccb31574963e088a02d7  weights 1.0
```

Escher is still young: the signal and the weights may change, and any change that
breaks compatibility gets a new signal number.

## What is here

| Path | What |
|---|---|
| `c/` | the library (`escher.h`, `escher.c`), a command-line tool, a simulated radio link |
| `weights/escher.bin` | the trained networks, 8-bit |
| `weights/escher_lite.bin` | the smaller networks of Escher Lite, 8-bit |
| `app/` | the Mac app |
| `docs/using_escher.md` | how to put Escher in your own program |
| `tools/quality.py`, `tools/make_demo.py` | make the graphs, numbers and samples on this page |
| `tools/gain.py` | measures the gain over ordinary FM in dB |

The training code is not included. Nothing here needs it: the C library and the weights
are all it takes to send and receive.

## RADE for FM radios

[**RADE over Baseband FM**](https://freedv.org/rade-bbfm/) (BBFM), by David Rowe and Tibor Bece, is an earlier
neural voice mode for FM radios. Like Escher it sends values without fixed levels instead
of bits. It works through the modulator and demodulator of existing FM radios, and has
been shown on two commercial UHF radios; its authors report intelligible speech down to
-127 dBm.

Escher can also receive from an FM radio's loudspeaker, but reaches furthest from I/Q,
where it does not need the FM demodulator, which fails on weak signals. The two are
compared [above](#measured-on-the-bench-against-rade-bbfm-and-fm) and in
[docs/comparison.md](docs/comparison.md).
More in [their paper](https://arxiv.org/abs/2509.17286).

## Mondrian, its sister for HF

Escher is based on [Mondrian](https://github.com/ibelinp/mondrian-vocoder) and uses the same kind of speech networks. Mondrian
spreads the voice over 47 carriers in an SSB channel; Escher puts it in the phase of one
carrier of constant strength, which is what FM transmitters need.
[Hear Mondrian](https://ibelinp.github.io/mondrian-vocoder-demo/).

## Credits

Escher shares its speech networks with [Mondrian](https://github.com/ibelinp/mondrian-vocoder), a neural voice mode for HF, and
builds on the idea of FreeDV RADE by David Rowe and Jean-Marc Valin. D. Rowe and
T. Bece have described a version of RADE for FM land mobile radio
([arXiv:2509.17286](https://arxiv.org/abs/2509.17286)).

The decoder builds voiced speech from harmonics and noise (R. McAulay and T.
Quatieri, 1986; X. Serra and J. Smith, 1990; DDSP, J. Engel et al., 2020), and
training uses discriminators in the style of HiFi-GAN (J. Kong et al., 2020).

**Training speech.** Three public collections, all [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/): LibriSpeech
(V. Panayotov et al., 2015), the CSTR VCTK Corpus 0.92 (J. Yamagishi, C. Veaux and K.
MacDonald, University of Edinburgh, 2019) and FLEURS (A. Conneau et al., 2022). The
recordings were converted to 16 kHz, selected, and in part altered with simulated
microphones, rooms, speech processors and noise.

## License

The code and the weights are MIT, see [LICENSE](LICENSE). The voice recordings in
`app/voices` and `docs`, also inside the video, are [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); who made them and what was
changed is in [app/voices](app/voices/README.md).

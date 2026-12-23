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

Escher is a vocoder and a modem in one. There is no bitstream and no
conventional speech codec in between: a neural encoder turns speech into 44
numbers every 30 ms, those numbers steer the phase of the transmitter directly,
and a neural decoder turns whatever the receiver recovers, noise and all, back
into speech. A weak signal therefore makes the voice rougher little by little
instead of cutting it off, the way a digital mode with error correction does.

![Block diagram: the encoder and decoder are neural networks; modulation, search, tracking and the noise blanker are fixed signal processing](docs/blocks.png)

## Contents

- [Hear it](#hear-it)
- [What it does](#what-it-does)
- [Measured on the bench, against RADE BBFM and FM](#measured-on-the-bench-against-rade-bbfm-and-fm)
- [The signal](#the-signal)
- [Quick start](#quick-start)
- [Documentation](#documentation)
- [Weights and compatibility](#weights-and-compatibility)
- [What is here](#what-is-here) and [On the air](#on-the-air)
- [RADE for FM radios](#rade-for-fm-radios) and [Mondrian, its sister for HF](#mondrian-its-sister-for-hf)
- [Credits](#credits) and [License](#license)

## Hear it

[![Spectrograms of the original, ordinary FM and Escher](docs/demo.png)](https://ibelinp.github.io/escher-vocoder-demo/)

Click the picture to play the video and samples on the [listening page](https://ibelinp.github.io/escher-vocoder-demo/) (GitHub
does not play them here). The video is 31 seconds ([file](docs/demo.mp4)): the
original, then ordinary FM, then Escher, with the same transmitter power and the
same noise (37 dB-Hz: in a 12.5 kHz channel the noise is 2.5 times as strong as the
signal). The FM has the usual 5 kHz deviation.

| | Original | Ordinary FM | Escher |
|---|---|---|---|
| Low-voiced man, 37 dB-Hz | [WAV](docs/audio/low_voiced_man_original.wav) | [WAV](docs/audio/low_voiced_man_37dB_fm.wav) | [WAV](docs/audio/low_voiced_man_37dB_escher.wav) |
| Low-voiced man, 34 dB-Hz | | [WAV](docs/audio/low_voiced_man_34dB_fm.wav) | [WAV](docs/audio/low_voiced_man_34dB_escher.wav) |
| Japanese woman, 37 dB-Hz | [WAV](docs/audio/japanese_woman_original.wav) | [WAV](docs/audio/japanese_woman_37dB_fm.wav) | [WAV](docs/audio/japanese_woman_37dB_escher.wav) |
| Japanese woman, 34 dB-Hz | | [WAV](docs/audio/japanese_woman_34dB_fm.wav) | [WAV](docs/audio/japanese_woman_34dB_escher.wav) |

Neither voice was used in training. The radio link is simulated; the codec is the
C library in this repository. Sources: [desktop_desktop_app/voices](desktop_desktop_app/voices/README.md).
The samples are made by `scripts/make_demo.py` ([building.md](docs/building.md#python-tools)).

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

PESQ (wideband, 1 to 4.5, higher is better), mean of 10 speakers, steady signal,
same transmitter power, simulated. FM at 5 kHz is what most 2 m and 70 cm radios
send; 2.5 kHz is for 12.5 kHz channels. PESQ also counts against FM that its audio
stops at 3 kHz. The I/Q column was checked with real radio chips over a cable,
from 28 to 60 dB-Hz: within 0.05.

**Reading dB-Hz.** C/N0, signal power over noise power in 1 Hz, is the one
number that describes a link independently of bandwidth. Subtract 41 dB for the
signal-to-noise ratio in a 12.5 kHz channel: 37 dB-Hz is −4 dB, 43 dB-Hz is +2 dB.
On a receiver with a 5 dB noise figure, 37 dB-Hz is about 0.06 µV at 50 Ω and
43 dB-Hz about 0.11 µV.

- **Two receivers for one signal.** From I/Q, for the best range, or from the
  loudspeaker audio of an ordinary FM radio when there is no SDR.
- **Finds and follows the signal by itself:** up to 8.5 kHz off tune, sliding up
  to 400 Hz per second, in fading up to 120 Hz (mobile and aircraft), with a sample
  clock tested to 50 ppm off.
- **Noise blanker** for ignition and power line noise.
- **Callsign and grid locator** are sent beside the voice, every 2.4 seconds, with
  a CRC so that noise is never shown as a callsign.
- **Ends cleanly.** The end of a transmission is marked in the signal, and the
  receiver goes quiet instead of turning noise into speech-like sounds.
- **Plain C99, no dependencies,** one weights file: 17 MB, or 4.6 MB for
  [Escher Lite](#escher-lite-the-same-signal-on-a-small-processor).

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
| Power outside 12.5 kHz | −50 dB |
| Power in the next 12.5 kHz channel | −74 dB |
| Deviation | 3.5 kHz peak, 1.04 kHz rms |
| Audio band of the drive | 400 to 2,067 Hz |
| Frame | 30 ms: 44 voice values, 12 pilots, 2 data bits |
| Delay, mouth to ear | 278 ms, without sound cards, radios and computing |

![Transmitted spectrum](docs/spectrum.png)

How all of this works, from the speech analysis to the receiver's tracking loops,
is in [docs/how_it_works.md](docs/how_it_works.md).

## Quick start

### Build

You need CMake 3.20 or later and a C/C++ compiler. On Linux the desktop app also
needs the X11 and OpenGL headers (`sudo apt install xorg-dev libgl1-mesa-dev` on
Debian and Ubuntu).

```sh
cmake -B build
cmake --build build --config Release
ctest --test-dir build -C Release      # ten seconds of speech through the whole chain
```

This builds three things: the library, the `escher` command-line tool and the
desktop app. For each platform, the build options and offline builds, see
[docs/building.md](docs/building.md).

### Try it in the desktop app

Run `build/escher-desktop` (Windows, Linux) or `build/EscherDesktop.app` (macOS)
and press **Space**. A voice goes through Escher's transmitter, a simulated radio
link and Escher's receiver, next to ordinary FM at the same power. Turn the signal
down, add fading, mistune it, switch between Escher and FM, or talk into the
microphone (use headphones). See [docs/desktop_app.md](docs/desktop_app.md).

### Use it on files

```sh
build/escher tx weights/escher.bin speech.f32 deviation.f32 W1AW FN31   # speech -> FM deviation
build/escher rx weights/escher.bin iq.f32 speech.f32                     # I/Q -> speech
build/escher rxaudio weights/escher.bin audio.f32 speech.f32             # FM radio audio -> speech
```

Raw 32-bit float files: speech at 16 kHz, deviation, I/Q and radio audio at
24 kHz. How to make and play them, and a complete round trip through simulated
noise, is in [docs/command_line.md](docs/command_line.md).

### Use it in your program

```c
#include "escher.h"

Escher *e = EscherOpen("weights/escher.bin");          /* NULL if it cannot be read */

/* transmit: 16 kHz speech in, FM deviation in Hz out, 24,000 a second */
float deviation[3 * 480 / 2 + 720];
EscherTxSetId(e, "W1AW", "FN31");
int n = EscherTx(e, speech, 480, deviation);              /* 720 per 480 speech samples */
/* ...and at the end of the transmission: */
float tail[kEscherTxEndMax];
int t = EscherTxEnd(e, tail);

/* receive: 24 kHz I/Q in, 16 kHz speech out */
float out[ESCHER_RX_MAX_OUT(1440)];
int m = EscherRx(e, iq, 1440, out);                      /* 0 while there is no signal */

EscherClose(e);
```

Compile `src/escher.c` with `-O3 -ffast-math` and link the maths library, or link
`escher::escher` from CMake (`add_subdirectory`, FetchContent or
`find_package(escher)`); pkg-config, Visual Studio, C++ and Python are in
[docs/library.md](docs/library.md). The full guide to the API, with buffers, threads,
real-time loops, sample rates and how to drive a real transmitter and receiver,
is [docs/using_escher.md](docs/using_escher.md).

### Speed

One core, times real time:

| | Escher, receive | transmit | Lite, receive | transmit |
|---|---|---|---|---|
| Apple M5 Max | 20 | 60 | 50 | 350 |
| AMD Ryzen 5 2600 (2018) | 7 | 11 | 16 | 90 |

Escher takes 69 MB of memory, Lite 21 MB.

## Documentation

| Guide | For |
|---|---|
| [docs/how_it_works.md](docs/how_it_works.md) | the vocoder, the signal, the receiver, the callsign channel, the weights file |
| [docs/comparison.md](docs/comparison.md) | Escher, RADE BBFM and FM measured on the bench and in simulation |
| [docs/library.md](docs/library.md) | programmers: getting the library into a project: CMake, pkg-config, Visual Studio, C++, Python |
| [docs/using_escher.md](docs/using_escher.md) | programmers: the C API, real-time use, transmitters and receivers |
| [docs/command_line.md](docs/command_line.md) | the `escher` tool: file formats, conversions, a full round trip |
| [docs/desktop_app.md](docs/desktop_app.md) | the desktop app: every control, the panels, options, troubleshooting |
| [docs/building.md](docs/building.md) | building on Windows, macOS and Linux; CMake options; the Python tools |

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

The library and the apps have version numbers of their own (this one is 0.1.5); they
say nothing about who can talk to whom.

## What is here

| Path | What |
|---|---|
| `include/escher.h`, `src/escher.c` | the library; `escher.c` includes `rx.inc` (receiver), `audio.inc` (receiver for FM radio audio) and `ident.inc` (callsign) |
| `src/escher_cli.c` | the command-line tool |
| `src/speed_test.c` | times the parts of the library on your machine |
| `include/radiosim.h`, `src/radiosim.c` | a simulated VHF/UHF link and ordinary FM voice, for tests; not part of the library |
| `weights/escher.bin` | the trained networks, 8-bit |
| `weights/escher_lite.bin` | the smaller networks of Escher Lite, 8-bit |
| `CMakeLists.txt`, `cmake/` | builds all of it; the CMake package and pkg-config file for installing the library |
| `Makefile` | builds the command-line tool with `make`, without CMake |
| `desktop_app/` | the desktop app for Windows, macOS and Linux (C++, Dear ImGui, miniaudio) |
| `desktop_app/macos/` | the Mac app (SwiftUI) |
| `desktop_app/voices/` | the voices that both apps play |
| `docs/` | the guides above, and the pictures, video and samples on this page |
| `scripts/make_demo.py`, `scripts/quality.py` | make the samples, numbers and graphs on this page |
| `scripts/gain.py` | measures the gain over ordinary FM in dB |

The training code is not included. Nothing here needs it: the C library and the
weights are all it takes to send and receive.

## On the air

In many countries amateur transmissions may not hide their meaning. Escher is
described in full here and in the source, but make sure that this is enough where
you transmit before you go on the air.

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

The desktop app uses [Dear ImGui](https://github.com/ocornut/imgui) (docking branch),
[GLFW](https://www.glfw.org) and [miniaudio](https://miniaud.io), and the
Roboto and Cousine fonts that come with Dear ImGui (Apache 2.0).

## License

The code and the weights are MIT, see [LICENSE](LICENSE). The voice recordings in
`desktop_app/voices` and `docs`, also inside the video, are [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); who made them and what was
changed is in [desktop_desktop_app/voices](desktop_desktop_app/voices/README.md).

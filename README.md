# Escher

by Pieter Ibelings (N4IP) and Claude

**E**nvelope-**S**teady **C**ontinuous-p**H**ase **E**ncoded **R**adio.

Neural digital voice for VHF and UHF radio. Speech goes out as a
constant-envelope signal that an ordinary FM transmitter can send, and comes back
as 16 kHz speech, at signal levels where ordinary FM is only noise.

<img src="docs/icon.png" width="140" alt="Escher icon: an FM wave of constant height">

Escher is a vocoder and a modem in one. There is no bitstream and no
conventional speech codec in between: a neural encoder turns speech into 44
numbers every 30 ms, those numbers steer the phase of the transmitter directly,
and a neural decoder turns whatever the receiver recovers, noise and all, back
into speech. A weak signal therefore makes the voice rougher little by little
instead of cutting it off, the way a digital mode with error correction does.

## Contents

- [Hear it](#hear-it)
- [What it does](#what-it-does)
- [The signal](#the-signal)
- [Quick start](#quick-start)
- [Documentation](#documentation)
- [What is here](#what-is-here)
- [Version and compatibility](#version-and-compatibility)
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
C library in this repository. Sources: [app/voices](app/voices/README.md).
The samples are made by `tools/make_demo.py` ([building.md](docs/building.md#python-tools)).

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
- **Plain C99, no dependencies,** one 17 MB weights file.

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

escher_t *e = escher_open("weights/escher.bin");          /* NULL if it cannot be read */

/* transmit: 16 kHz speech in, FM deviation in Hz out, 24,000 a second */
float deviation[3 * 480 / 2 + 720];
escher_tx_set_id(e, "W1AW", "FN31");
int n = escher_tx(e, speech, 480, deviation);              /* 720 per 480 speech samples */
/* ...and at the end of the transmission: */
float tail[ESCHER_TX_END_MAX];
int t = escher_tx_end(e, tail);

/* receive: 24 kHz I/Q in, 16 kHz speech out */
float out[ESCHER_RX_MAX_OUT(1440)];
int m = escher_rx(e, iq, 1440, out);                      /* 0 while there is no signal */

escher_close(e);
```

Compile `c/escher.c` with `-O3 -ffast-math` and link the maths library, or link
`escher::escher` from CMake (`add_subdirectory`, FetchContent or
`find_package(escher)`); pkg-config, Visual Studio, C++ and Python are in
[docs/library.md](docs/library.md). The full guide to the API, with buffers, threads,
real-time loops, sample rates and how to drive a real transmitter and receiver,
is [docs/using_escher.md](docs/using_escher.md).

### Speed

One core of an Apple M5 Max receives at about 11 times real time and transmits
at about 60 times, with 72 MB of memory. One core of an AMD Ryzen 5 2600 (2018)
receives at about 3.4 times real time and transmits at about 11 times.

## Documentation

| Guide | For |
|---|---|
| [docs/how_it_works.md](docs/how_it_works.md) | the vocoder, the signal, the receiver, the callsign channel, the weights file |
| [docs/library.md](docs/library.md) | programmers: getting the library into a project: CMake, pkg-config, Visual Studio, C++, Python |
| [docs/using_escher.md](docs/using_escher.md) | programmers: the C API, real-time use, transmitters and receivers |
| [docs/command_line.md](docs/command_line.md) | the `escher` tool: file formats, conversions, a full round trip |
| [docs/desktop_app.md](docs/desktop_app.md) | the desktop app: every control, the panels, options, troubleshooting |
| [docs/building.md](docs/building.md) | building on Windows, macOS and Linux; CMake options; the Python tools |

## What is here

| Path | What |
|---|---|
| `c/escher.h`, `c/escher.c` | the library; `escher.c` includes `rx.inc` (receiver), `audio.inc` (receiver for FM radio audio) and `ident.inc` (callsign) |
| `c/escher_cli.c` | the command-line tool |
| `c/radiosim.h`, `c/radiosim.c` | a simulated VHF/UHF link and ordinary FM voice, for tests; not part of the library |
| `weights/escher.bin` | the trained networks, 8-bit |
| `CMakeLists.txt`, `cmake/` | builds all of it; the CMake package and pkg-config file for installing the library |
| `desktop/` | the desktop app for Windows, macOS and Linux (C++, Dear ImGui, miniaudio) |
| `app/` | the Mac app (SwiftUI), and the voices that both apps play |
| `docs/` | the guides above, and the pictures, video and samples on this page |
| `tools/make_demo.py`, `tools/quality.py` | make the samples, numbers and graphs on this page |
| `tools/gain.py` | measures the gain over ordinary FM in dB |

The training code is not included. Nothing here needs it: the C library and the
weights are all it takes to send and receive.

## Version and compatibility

This is version 0.1. **Both ends need the same weights file**: the weights define
the signal as much as the code does. A later version may change the signal or the
weights so that it no longer works with this one.

In many countries amateur transmissions may not hide their meaning. Escher is
described in full here and in the source, but make sure that this is enough where
you transmit before you go on the air.

## Credits

Escher shares its speech networks with Mondrian, a neural voice mode for HF, and
builds on the idea of FreeDV RADE by David Rowe and Jean-Marc Valin. D. Rowe and
T. Bece have described a version of RADE for FM land mobile radio
(arXiv:2509.17286).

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
`app/voices` and `docs`, also inside the video, are [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); who made them and what was
changed is in [app/voices](app/voices/README.md).

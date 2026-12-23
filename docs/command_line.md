# The `escher` command-line tool

`escher` runs the transmitter and the receiver on files: the shortest way to try
Escher on your own recordings, to process an SDR recording, or to script tests.
Its source, `src/escher_cli.c`, is also the shortest example of the library in use.

- [Build](#build)
- [Commands](#commands)
- [File formats](#file-formats)
- [Converting files](#converting-files)
- [A complete round trip](#a-complete-round-trip)
- [From an SDR recording](#from-an-sdr-recording)
- [From an FM radio's audio](#from-an-fm-radios-audio)
- [What the receiver saw: values.f32](#what-the-receiver-saw-valuesf32)

## Build

```sh
cmake -B build -DESCHER_BUILD_DESKTOP=OFF        # the tool alone needs only a C compiler
cmake --build build --config Release
```

The tool is `build/escher` (`build\escher.exe` on Windows). Building everything
(without `-DESCHER_BUILD_DESKTOP=OFF`) gives the same tool. More in
[building.md](building.md).

## Commands

```
escher tx      WEIGHTS speech.f32    deviation.f32 [CALL [GRID]]
escher rx      WEIGHTS iq.f32        speech.f32    [values.f32]
escher rxaudio WEIGHTS audio.f32     speech.f32    [values.f32]
```

`WEIGHTS` is `weights/escher.bin`, or `weights/escher_lite.bin` for Escher Lite.

**`tx`** reads speech and writes the FM deviation of the whole transmission,
including the end (`EscherTxEnd`: 300 ms of silence that marks the end). `CALL`
and `GRID` are sent beside the voice; if they cannot be packed it says
`callsign or grid not understood` and sends none (see
[how_it_works.md](how_it_works.md#callsign-and-grid) for what fits). The output has
720 samples for every 480 of speech, plus up to 11 frames for the end.

**`rx`** reads I/Q and writes speech. **`rxaudio`** reads an ordinary FM radio's
loudspeaker audio instead of I/Q. Both write nothing while there is no signal, so
the speech file is shorter than the input when there is noise before or after
the signal. On the terminal (standard error) they report every change of lock and
every new callsign, then the speed:

```
0.66 s: locked, C/N0 45.2 dB-Hz, -0 Hz, values 16.0 dB,
1.74 s: locked, C/N0 45.1 dB-Hz, -0 Hz, values 15.8 dB, W1AW FN31
8.3x real time, longest step 46 ms
```

The time is how far into the file; `values` is how clean the received voice
values are (`value_snr_db` in [using_escher.md](using_escher.md#receiver-functions)). The
optional `values.f32` records what the receiver handed to the decoder (below).

The tool exits with 1 and a message if it is called wrongly or cannot open the
weights or a file.

## File formats

All files are **raw 32-bit floats, little-endian, no header**:

| File | Rate | Content |
|---|---|---|
| `speech.f32` (in and out) | 16,000 samples a second | mono speech within ±1 |
| `deviation.f32` | 24,000 samples a second | FM deviation in Hz, up to about ±3,500 |
| `iq.f32` | 24,000 pairs a second | I, Q, I, Q, … any level that is not clipped |
| `audio.f32` | 24,000 samples a second | an FM radio's loudspeaker audio, any level |

## Converting files

With [ffmpeg](https://ffmpeg.org) (`f32le` is raw little-endian float):

```sh
# any audio file -> speech.f32 (16 kHz mono)
ffmpeg -i recording.wav -ac 1 -ar 16000 -f f32le speech.f32

# speech.f32 -> WAV to listen to
ffmpeg -f f32le -ar 16000 -ac 1 -i speech_out.f32 speech_out.wav

# a stereo I/Q WAV (left I, right Q), e.g. a baseband recording -> iq.f32 at 24 kHz
ffmpeg -i baseband.wav -ar 24000 -f f32le iq.f32

# an FM radio's audio, recorded through a sound card -> audio.f32
ffmpeg -i radio.wav -ac 1 -ar 24000 -f f32le audio.f32
```

With [SoX](https://sourceforge.net/projects/sox/):

```sh
sox recording.wav -r 16000 -c 1 -e floating-point -b 32 -t raw speech.f32
sox -t raw -r 16000 -c 1 -e floating-point -b 32 speech_out.f32 speech_out.wav
```

Or with Python and numpy: `np.fromfile("speech.f32", np.float32)` reads one,
`x.astype(np.float32).tofile("speech.f32")` writes one. For I/Q,
`iq[0::2] + 1j * iq[1::2]` gives complex samples.

`ffmpeg` also writes the WAV files back as float; add `-c:a pcm_s16le` for 16-bit.

## A complete round trip

Speech → Escher → a noisy, mistuned radio link → Escher → speech, with nothing but
the tool, ffmpeg and this Python script (numpy), which plays the radio link: it
turns deviation into I/Q, mistunes it, adds a second of noise before and after, and
adds noise at the strength you give in dB-Hz.

`channel.py`:

```python
"""deviation.f32 -> iq.f32 through a noisy radio link.
usage: python channel.py deviation.f32 iq.f32 CN0_dBHz [TUNING_Hz]"""
import sys
import numpy as np

FS = 24000
dev = np.fromfile(sys.argv[1], np.float32).astype(np.float64)
cn0 = float(sys.argv[3])
tuning = float(sys.argv[4]) if len(sys.argv) > 4 else 0.0

t = np.arange(len(dev)) / FS
signal = np.exp(1j * (2 * np.pi * np.cumsum(dev) / FS + 2 * np.pi * tuning * t))   # level 1
silence = np.zeros(FS, complex)                                                      # a second of no signal
x = np.concatenate([silence, signal, silence])

sd = np.sqrt(FS / 10 ** (cn0 / 10) / 2)          # noise per component for this C/N0
rng = np.random.default_rng(1)
x = x + sd * (rng.standard_normal(len(x)) + 1j * rng.standard_normal(len(x)))

iq = np.empty(2 * len(x), np.float32)
iq[0::2], iq[1::2] = x.real, x.imag
iq.tofile(sys.argv[2])
```

Then:

```sh
ffmpeg -i my_voice.wav -ac 1 -ar 16000 -f f32le speech.f32
build/escher tx weights/escher.bin speech.f32 deviation.f32 W1AW FN31
python channel.py deviation.f32 iq.f32 37 2000        # 37 dB-Hz, 2 kHz off tune
build/escher rx weights/escher.bin iq.f32 heard.f32
ffmpeg -f f32le -ar 16000 -ac 1 -i heard.f32 heard.wav
```

Try 43 (good), 37 (the demo on the README), 34 and 31 dB-Hz (rough). In a 12.5 kHz
channel the SNR is 41 dB lower: 37 dB-Hz is −4 dB. For fading, impulse noise and
ordinary FM to compare with, use the simulation in `include/radiosim.h` (as
`scripts/make_demo.py` does) or the desktop app.

## From an SDR recording

The receiver wants complex samples at 24 kHz, with the signal within ±8.5 kHz of
the middle. Most SDR programs can record the baseband (I/Q) as a stereo WAV or a raw
file; record at least 48 kHz wide around the signal, then convert as above. From an
RTL-SDR, for example:

```sh
rtl_sdr -f 145500000 -s 240000 -g 30 capture.u8                    # unsigned 8-bit I/Q at 240 kHz
sox -t raw -r 240000 -e unsigned-integer -b 8 -c 2 capture.u8 \
    -t raw -r 24000 -e floating-point -b 32 -c 2 iq.f32            # filtered down to 24 kHz
build/escher rx weights/escher.bin iq.f32 heard.f32
```

SoX resamples I and Q with the same low-pass filter, which is what complex
resampling needs. The level does not matter, but the recording must not clip:
lower the SDR's gain if it does.

## From an FM radio's audio

Record the radio's loudspeaker or headphone output (squelch open, noise reduction
and tone controls off), at any sample rate, and give it to `rxaudio`:

```sh
ffmpeg -i radio.wav -ac 1 -ar 24000 -f f32le audio.f32
build/escher rxaudio weights/escher.bin audio.f32 heard.f32
```

It needs about 6 dB more signal than I/Q. See
[using_escher.md](using_escher.md#receiving-from-an-fm-radios-audio).

## What the receiver saw: values.f32

With a fourth file name, `rx` and `rxaudio` write 134 floats for every frame they
handed to the decoder:

| Floats | Content |
|---|---|
| 1 | where the frame starts in the input, in samples at 24 kHz |
| 1 | the frame's number: up by one per frame, counted anew at each lock |
| 88 | the received voice slots: the 44 voice values in the even places, the empty slots (0) in the odd ones, except places 21 and 33, which hold the two callsign bits |
| 44 | log10 of the SNR of each pair, −2 to 4 |

```python
import numpy as np
v = np.fromfile("values.f32", np.float32).reshape(-1, 134)
at, frame, values, csi = v[:, 0], v[:, 1], v[:, 2:90], v[:, 90:]
print("mean SNR %.1f dB" % (10 * csi.mean()))
```

The 44 voice values of frame *f* are `values[f, 0::2]`. Comparing them with what the
encoder sent (`EscherEncodeFrame` on the same speech) shows the noise on each value.

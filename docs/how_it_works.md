# How Escher works

This is a walk through the whole chain, from a microphone at one end to a
loudspeaker at the other, with the numbers the code uses. Nothing here is needed
to *use* Escher (for that, see [using_escher.md](using_escher.md)), but it explains
why the rules there are what they are, and what the receiver is doing when it says
`LOCKED`.

Source files: `c/escher.c` (networks, transmitter, open and close), `c/rx.inc`
(receiver), `c/audio.inc` (receiver for an FM radio's audio), `c/ident.inc`
(callsign and grid).

- [The idea](#the-idea)
- [Rates and frames](#rates-and-frames)
- [The encoder: speech to 44 numbers](#the-encoder-speech-to-44-numbers)
- [The signal: numbers to phase](#the-signal-numbers-to-phase)
- [The receiver from I/Q](#the-receiver-from-iq)
- [The receiver from an FM radio's audio](#the-receiver-from-an-fm-radios-audio)
- [The decoder: numbers back to speech](#the-decoder-numbers-back-to-speech)
- [The end of a signal](#the-end-of-a-signal)
- [Callsign and grid](#callsign-and-grid)
- [Delay](#delay)
- [The weights file](#the-weights-file)

## The idea

Ordinary digital voice turns speech into bits with a codec, protects the bits
with error correction and sends them with a digital modulation. All three stages
have a cliff: below some signal level the bits fail together and the voice stops.

Escher has no bits. A neural **encoder** (trained together with the decoder) maps
each 30 ms of speech to 44 real numbers. These numbers are sent as they are, as
small swings of the transmitter's phase. The receiver estimates the numbers, and
how noisy each estimate is, and a neural **decoder** turns them back into speech.
Noise on the numbers becomes roughness in the voice, so quality falls gently with
the signal instead of all at once. This is the idea of FreeDV RADE; Escher applies
it to a constant-envelope signal that an FM transmitter can send.

```mermaid
flowchart LR
  A[speech<br/>16 kHz] --> B[encoder<br/>network]
  B -->|44 values<br/>per 30 ms| C[signal builder<br/>+ 12 pilots, 2 data bits]
  C -->|phase| D[FM deviation<br/>24 kHz]
  D --> E((radio link))
  E -->|I/Q or FM audio<br/>24 kHz| F[receiver:<br/>search, track,<br/>solve values]
  F -->|values + their SNR| G[decoder<br/>network]
  G --> H[speech<br/>16 kHz]
  F --> I[callsign, grid,<br/>status]
```

Why constant envelope: an FM transmitter's power amplifier runs saturated, at full
power, and cannot send a signal whose amplitude varies. Escher puts everything
into the phase, so every FM transmitter (with a suitable input, see
[using_escher.md](using_escher.md#transmitting)) can send it at full power.

## Rates and frames

| | |
|---|---|
| Speech | 16,000 samples a second, mono, within ±1 |
| Signal (deviation, I/Q, radio audio) | 24,000 samples a second |
| Frame | 30 ms: 480 speech samples, 720 signal samples |
| Values in a frame | 100 slots: 44 voice values, 12 pilots, 2 data bits, 42 empty |
| Slot frequencies | 408 to 2,058 Hz, 16.7 Hz apart |
| Pilot pattern | repeats every 16 frames (480 ms) |
| Callsign block | 160 bits, 2 per frame: every 80 frames (2.4 s) |
| Receiver step | 4 frames (120 ms), in a window of 16 frames (480 ms) |

## The encoder: speech to 44 numbers

The encoder runs once per frame on 480 speech samples (`escher_encode_frame`;
`escher_tx` collects the frames for you).

1. **Analysis.** Every 10 ms (160 samples) the last 40 ms (640 samples) are
   windowed (Hann) and transformed: 321 frequency bins, 25 Hz apart. Per bin the
   features are the log magnitude, `log(|X| + 0.01)`, and the advance of its phase
   since 10 ms earlier, less the advance the bin's own centre frequency would give,
   as a unit vector (cos, sin). That is 963 numbers per 10 ms. The phase advance
   tells the network about pitch and harmonics more precisely than magnitudes do.
2. **First stage, at 10 ms.** A convolution over the last three feature frames
   maps 963 numbers to 256. Four ConvNeXt blocks follow. Each block is a causal
   depthwise convolution over the last 7 frames, a layer norm, a two-layer
   network 256 → 768 → 256 with GELU, a learned per-channel scale and a
   residual connection. All convolutions only look back: the encoder never waits
   for future speech.
3. **Down to 30 ms.** The three 10 ms frames of a 30 ms frame are combined by a
   stride-3 convolution, then four more ConvNeXt blocks at 30 ms.
4. **Out.** A layer norm and a linear layer give 88 numbers: 44 pairs. The first
   of each pair is sent; the second slot of each pair is left empty (it is what
   the receiver uses to see how much noise there is, among other things).

The encoder has 4.1 million weights, the decoder 11.0 million and the receiver's
carrier smoothers 0.4 million: 15.5 million in all, stored as 8-bit numbers.

**Escher Lite** has the same structure with smaller networks, for the same signal: the
encoder has 0.4 million weights, and the receiving side 2.6 million. Its decoder is also
narrower at 100 frames a second (128) than at 33 (256).

**Input level.** The encoder works on log spectra, so the level of the speech
matters to what it hears, but not to how strong the signal is: the transmitter
normalises every frame. The voices that come with the apps are at about −28 dBFS
rms with peaks near −10 dBFS, and the decoder returns speech at the same level.
Speech in that region is a safe choice. Do not add pre-emphasis, compression or
a noise gate: see [using_escher.md](using_escher.md#preparing-the-speech).

## The signal: numbers to phase

Each frame fills 100 **slots**. Slot *k* is a windowed cosine at
(24.5 + *k*) × 16.67 Hz, 60 ms long (two frames), so neighbouring frames overlap by
half: it is the lapped transform (MDCT) used in audio codecs, with a sine window,
here at 24 kHz. The slots are, from 408 Hz to 2,058 Hz:

| Slots | Carry | Value |
|---|---|---|
| 5, 7, 10, 16, 19, 34, 36, 50, 58, 68, 74, 96 (492 to 2,008 Hz) | **pilots** | +1 or −1, a known pattern that repeats every 16 frames |
| 26 and 40 (842 and 1,075 Hz) | **data**: callsign and grid | +1 or −1 |
| 44 slots spread over the band | **voice values** | the encoder's outputs, scaled |
| the other 42 | nothing | 0 |

The voice values of a frame are scaled together so that their squares add up to 86,
which gives them an average power of 1.95 against the pilots' 1. The receiver
uses the same number as its prior for a voice value.

The slots are added up into the phase of the transmitter, scaled so that it swings
by about 1 radian rms. An FM modulator needs frequency, the derivative of phase,
so the transmitter outputs the phase's change per sample times 24,000 / 2π, in Hz.
That is limited to ±3 kHz and then filtered (flat to 2.7 kHz, nothing above 3.6 kHz,
121 taps) to keep the spectrum clean. The result swings up to about 3.5 kHz, 1.04 kHz
rms.

For a simulation or an I/Q transmitter, `escher_fm` integrates the deviation back
into phase and gives cos and sin of it: I/Q of constant level 1.

**What the pilots are for.** They are known to the receiver, so they show
everything the channel did: where the frames start (timing), the transmitter's
sample clock, the frequency error and its drift, which way round the spectrum is,
how the transmitter's audio path bent the signal, and whether the signal is there
at all. The empty slots show the noise.

**Why the signal keeps a carrier.** A phase swing of 1 radian rms leaves a part
of the power, about e^−1 or 37%, at the carrier frequency. The receiver uses this
left-over carrier to find the signal and to follow its phase and fading.

## The receiver from I/Q

`escher_rx` takes 24 kHz I/Q at any level. It keeps the recent stream in memory
and works in two modes: **searching** while there is no lock, and **tracking**
once it has one.

### Noise blanker

Ignition and power line noise come as short bursts far above the noise. Before
anything else, the incoming signal goes through a blanker in two passes. Each sample
is cleaned once, as it arrives, looking at 20 ms on either side of it; the search and
every window then work on the cleaned stream:

1. sample magnitudes against a running median plus 5 times the (scaled) median
   deviation, in 2 ms blocks with a neighbourhood of 10 ms;
2. averages of 12 samples against the same with 6 times the deviation over 30 ms,
   which catches longer, weaker bursts.

Marked samples, widened a little, are bridged by straight lines between the good
samples on either side; later the tracking loop replaces them by what the signal
should have been. If more than 40% of a stretch would be marked, it is not
blanked at all (that is not bursts, it is just noise). The share of blanked
samples is shown as `blanked` in the status.

### Search

Every 120 ms of new signal, the receiver looks at the last 630 ms, and if nothing
is found there, at the last 1.23 s.

1. **Carrier.** The stretch is cut into 80 ms pieces every 40 ms, each transformed
   (3.1 Hz resolution). For each of 17 drift rates from −120 to +120 Hz per second,
   the power is added up along the slanted line that a drifting carrier would
   follow. The strongest peak that also stands out from its surroundings (±200 Hz)
   is the carrier candidate. This is done twice, within ±3 kHz and within
   ±8.5 kHz, so that another station's carrier further out cannot hide a nearby
   Escher signal.
2. **Pilots.** For each candidate, the stretch is tuned to zero, the carrier is
   followed by a narrow filter (12 Hz for a steady signal, and again with 60 Hz for
   fading), and the phase relative to the carrier is taken. That phase is folded
   over 480 ms, the pilots' period, and correlated with the phase the pilots alone
   would make. The highest peak, measured against the spread of the other 90% of
   the correlation, is the **score**. A score of 5.6 or more is a signal. Where
   the peak lies gives the frame timing to a fraction of a sample, and its sign
   says whether the spectrum is inverted (I and Q swapped).

Of the candidates, the better score wins: one of Escher's own sidebands must not
pass for its carrier.

### Tracking

Once locked, the receiver solves a **window** of 16 frames (480 ms) every 4 frames
(120 ms). Each window starts from the previous one's answer, moved on by 4 frames,
so most of the work is refining what is already nearly known.

1. **Prepare.** The window's samples are taken at the estimated frame timing and
   sample clock (band-limited interpolation), tuned by the estimated frequency
   and drift, blanked samples marked.
2. **Solve, 4 passes (14 for a new lock).** Each pass:
   - builds the phase that the current estimate of the values would make, through
     the estimated audio path of the transmitter (below);
   - takes that phase away from the received signal: what is left is the carrier
     with its fading, plus noise;
   - averages the carrier down to 1 kHz (450 points over the window) and smooths
     it with one of five learned **carrier smoothers**. They are low-rank models
     of what a carrier can do in 450 ms, from steady (rank 6) to fast fading
     (rank 450), and the one that best explains what was received is used. They
     are part of the weights file;
   - measures what phase error is left and improves all the voice and data values
     of the window together, each weighed against its prior: a regularised least
     squares step, solved by up to 5 steps of conjugate gradients. Solving them
     together matters in a fade, where the signal's strength changes within a frame
     and every value leaks into its neighbours; one at a time, they would not
     settle on a strong fading signal. The inner steps work at a third of the
     sample rate, as the phase reaches little above 2 kHz and the carrier changes
     slowly, while the error they aim at is still taken at the full rate. Each
     value's **SNR** follows from the strength of the carrier at that moment and
     the gain of the audio path at that slot's frequency.
3. **Measure.** From the solved carrier: C/N0 (corrected for the 700 Hz of noise
   the fit takes for signal; nothing under 20 dB-Hz is shown), and the frequency
   error, from how far the carrier turns in 40 ms (precise) and in 5 ms (to know
   which turn). From the pilots: the timing error.
4. **Follow.** Loops with gentle gains update the frame timing, the sample clock
   (up to ±200 ppm), the frequency and its drift (up to ±200 Hz per second).
5. **Learn the transmitter's audio path.** A real transmitter's audio stages tilt
   and bend the signal. The receiver models that with six shapes: overall level,
   tilt, loss at the low end, and in phase a constant, a low-end and a top-end
   term. While the signal is good, the pilots' errors are used to estimate these
   six numbers slowly, each kept near zero by a prior and within limits.
6. **Check.** The pilots are read once more, independently of the solution, and
   compared with the known pattern. A slow and a quick running measure of how
   well they fit decide the rest:
   - a new lock whose pilots do not confirm it is dropped at once;
   - a lock whose pilots stay weak for 480 ms is lost, and the search starts again;
   - while the pilots are weak, a search runs alongside. If it finds a signal at
     another timing (more than 8 samples off) or another frequency (more than 60 Hz
     off), that is another station, or the same one again after a gap, and the
     receiver locks to it.
7. **Hand over.** The four frames before the last of the window (so with one frame
   still after them) go to the decoder with their SNRs. If the window was too weak,
   the decoder is told that it knows nothing about these frames. After a new lock
   in the middle of a transmission, frames are dropped or silent frames inserted
   so that the speech stays on time.

`escher_rx_status` reports `sync` once the first window is confirmed, and the
values measured in step 3. `value_snr_db` is 10 times the mean log10 SNR of the
values handed over: how clean the decoder's input is.

## The receiver from an FM radio's audio

`escher_rx_audio` takes the loudspeaker or headphone audio of an ordinary FM
receiver, at 24 kHz. An FM radio's discriminator gives frequency, and its
de-emphasis (6 dB per octave down) turns frequency back into phase. So between
about 300 Hz and 3 kHz the radio's audio is Escher's phase, at some unknown volume
and perhaps upside down, bent a little by the radio's filters. There is no carrier
left to follow, and the rest becomes a linear problem. The differences from I/Q:

- **Two bands.** The audio is filtered into Escher's band (230 to 2,240 Hz) and the
  band just above it (2,350 to 2,850 Hz), where there is no signal, only the
  radio's noise. The noise there, smoothed over 15 ms, tells how much to trust each
  moment of the band below.
- **Search.** The audio, weighted by that trust, is folded over 480 ms and
  correlated with the pilots' phase as four different low-cut filters would bend
  it. The best of the four is the starting guess at the radio's filter.
- **Clicks.** Below its threshold, an FM radio's discriminator slips whole turns of
  phase, which you hear as clicks. Each one adds a known shape to both bands. The
  receiver finds them (up to six rounds, each with a detector matched to that
  shape) and takes them out before solving. This and the next step work at a third of
  the sample rate.
- **Solve.** Least squares by conjugate gradients, with each sample weighted by its
  noise, in three passes: at first the voice is unknown, so its slots are left out.
  What remains in the empty slots shows how noisy it really is. That raises the
  noise estimate handed to the decoder above what the band above alone would say.
- **Status.** The C/N0 is a rough estimate ("about" in the apps). There is no
  frequency error to report: the radio did the tuning.

It needs about 6 dB more signal than I/Q, more in fading. Changing between
`escher_rx` and `escher_rx_audio` resets the receiver.

## The decoder: numbers back to speech

The decoder gets, per frame, the 88 voice slots (the 44 received values and the 44
empty slots, which stay 0, with the 2 data slots set to 0) and 44 **CSI** numbers:
log10 of the SNR of each pair, limited to −2 … +4. A frame that was not received has
values 0 and CSI −2, which the decoder was trained to read as "nothing known".

1. A convolution over the last three frames maps 88 + 44 numbers to 384.
2. Three ConvNeXt blocks at 30 ms, then three linear maps make three 10 ms frames
   of each 30 ms frame, then eight blocks at 10 ms.
3. Four heads, per 10 ms:
   - **voicing**: voiced or not;
   - **pitch**: 181 classes 20 cents apart from 55 Hz to 440 Hz; the best class,
     refined by a weighted mean of its neighbours;
   - **harmonic filter**: gain and phase for each of 321 bins;
   - **noise**: magnitude and phase for each of 321 bins.
4. **Synthesis.** A harmonic source, a sum of all harmonics of the pitch up to
   7.6 kHz, gliding smoothly from the last pitch, is windowed, transformed and
   shaped by the harmonic filter. In voiced frames the noise head adds the
   breathy, noisy part with random phases; in unvoiced frames it is all there is.
   The spectrum goes back to time and is overlap-added (40 ms windows, every 10 ms).

Harmonics plus noise, rather than a waveform-generating network, keeps the decoder
small enough for one CPU core and makes voiced speech stable even when the
received values are noisy. `escher_decoder_noise(e, 0)` turns the random phases
off, for repeatable tests.

## The end of a signal

The receiver holds its lock for a while after a signal goes, as it may be only a
fade. But the decoder makes voice-like sounds out of noise, so the receiver's
output has a gate:

- A step counts as **gone** if its frames could not be received, or the pilots are
  weak, or they fit less than half as well as usual, or the values are on average
  noisier than an SNR of about 0.5.
- After 3 steps gone in a row (360 ms) the sound is turned off over 10 ms; after 2
  steps (240 ms) if the signal had been strong, or for a new lock, which may be a
  mistake. It comes back once the signal has been good again for a step or two.
- **End of transmission.** `escher_tx_end` sends 300 ms of complete silence, which no
  microphone gives. When the decoder's output is that silent, the receiver knows the
  transmission is over and mutes after only 1 step gone (120 ms). This is why a
  noise gate that makes complete silence between words must not come before the
  transmitter.
- A new lock that comes less than about 1.7 s after the last one ended starts muted
  until it proves itself, so that the tail of the last transmission does not give a blip.

## Callsign and grid

Two slots of every frame carry one bit each, as +1 or −1, at the power of a pilot.
A block is 160 bits, repeated for as long as the transmission lasts (2.4 s each):

| | Bits |
|---|---|
| Spare (zero) | 3 |
| Callsign, packed | 28 |
| Grid locator, 4 or 6 characters, packed | 25 |
| CRC-24 (polynomial 0x864CFB, start 0xB704CE) | 24 |
| = information and check bits | 80 |
| Convolutional code, rate 1/2, constraint length 7 (polynomials 133 and 171 octal), tail-biting | 160 |

The 160 bits are interleaved (bit *i* goes to position 57 *i* mod 160) and
scrambled with a fixed 9-bit sequence. All ones in the information means "no
callsign set".

**What can be sent.** The callsign is packed like this: up to two characters of
prefix (the first may be a letter or digit, or be left out), one digit, then up to
three letters. So `W1AW`, `N4IP`, `YT1GS`, `9A1AA` and `2E0ABC` fit; `VK2ABCD` (four
letters after the digit), `W1AW/P` and anything with a slash do not. The grid is a
Maidenhead locator of 4 (`FN31`) or 6 (`FN31PR`) characters. Letters may be given in
either case. `escher_tx_set_id` returns −1 for anything that does not fit, and then
sends no callsign at all.

**Reading it.** The receiver adds up the soft bits of every repeat, each weighted
by its SNR. From 40 frames after the lock (1.2 s) it tries to decode every 8 frames:
the pilots already tell where it is within 16 frames, so only 5 positions of the
block have to be tried, each with a Viterbi decoder over three laps of the
tail-biting code. Only a block whose CRC fits is shown. Weak signals need a few
repeats; strong ones are read after the first block.

The last callsign read stays in `escher_rx_status` until `escher_rx_reset`.

## Delay

From mouth to ear, about 340 ms, before sound cards, radios and computing time. The main
parts are the encoder's 40 ms analysis window and 30 ms frames, the 60 ms lapped
slots, the receiver handing over frames only once the frame after them has
arrived and in steps of 120 ms, and the decoder's own windows. In a real-time
program add the sound cards' buffers and the speech kept queued ahead of the
loudspeaker so that it never runs dry (120 to 160 ms in the apps).

Compiling `escher.c` with `-DSTEP=2` halves the step: 60 ms less delay for twice the
receiver's work.

## The weights file

`weights/escher.bin` (16.9 MB) holds both networks and the receiver's carrier
smoothers. `weights/escher_lite.bin` (4.6 MB) holds the smaller ones of Escher Lite.
Both were trained for the same signal, so each end may use either. Little-endian:

| Field | Type | `escher.bin` | `escher_lite.bin` |
|---|---|---|---|
| magic | 4 bytes | `ESCH` | `ESCH` |
| version | int32 | 2 | 3 |
| encoder width, blocks at 10 ms, blocks at 30 ms | 3 × int32 | 256, 4, 4 | 64, 4, 4 |
| decoder width, blocks at 30 ms, blocks at 10 ms | 3 × int32 | 384, 3, 8 | 256, 4, 6 |
| block expansion | int32 | 3 | 3 |
| delay (not used by the C code) | int32 | 1920 | 1920 |
| decoder width at 10 ms (version 3 only) | int32 | (not in the file) | 128 |
| number of carrier smoothers | int32 | 5 | 5 |
| their ranks | 5 × int32 | 6, 22, 78, 286, 450 | the same |
| number of tables | int32 | 203 | 194 |
| tables | | | |

Each table is `rows, cols, type` (3 × int32), then either `rows × cols` float32
(type 32), or `rows` float32 scales and `rows × cols` int8 (type 8; value = scale of
its row × int8). The tables are read one after the other into one array, in the
order that `escher_open` takes them. `escher_open` returns NULL if anything does not
match: a wrong magic or version, a short file, or a total that is not what the
header implies. In memory everything becomes float32: about 62 MB, 69 MB in all with
the working memory (21 MB in all for Escher Lite).

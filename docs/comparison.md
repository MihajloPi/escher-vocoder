# Escher, RADE BBFM and FM compared

Three ways to send speech through a narrow FM channel, measured the same way: in
simulation, and through a signal generator and a receiver connected by cable. Nothing
was transmitted over the air.

- **Escher**, this library, received from I/Q (SDR) and from an FM radio's discriminator.
- **[RADE BBFM](https://freedv.org/rade-bbfm/)** by David Rowe and Tibor Bece, neural
  voice for FM radios, received the same two ways.
- **Ordinary FM** with 5 kHz deviation, as most 2 m and 70 cm radios send it.

All signals have a constant envelope and the same carrier power, so the x axis of every
plot is the same for all of them.

## Results

![PESQ against signal strength](compare/pesq.png)

**Fig. 1.** Speech quality, wideband PESQ (ITU-T P.862.2), against carrier-to-noise
density *C*/*N*₀. Points: cable measurements, mean of 14 clips, with 95 % confidence
intervals. Lines: simulation, fitted with one S-curve each. The top axis is the carrier
power at the receiver's input on this bench.

![Word error rate against signal strength](compare/words.png)

**Fig. 2.** Word error rate of a speech recogniser (Whisper small.en) on the 12 English
clips, against what it hears in the original recording. Even clean speech has about 7 %
"errors" this way, the floor of the curves.

### Signal needed

*C*/*N*₀ in dB-Hz needed for less than 20 % words wrong, and for PESQ 2.0. Measured on the
cable; the simulation agrees within 1 dB except where marked. dBm at the receiver input
= dB-Hz − 167.8 on this bench.

| Receiver | System | 20 % words wrong, steady | same, fading 25 Hz | PESQ 2.0, steady | same, fading 25 Hz |
|---|---|---|---|---|---|
| SDR (I/Q) | **Escher** | **33.0** | **37.2**¹ | **34.7** | **37.3** |
| | RADE BBFM, ideal sync | 38.2 | 40.8 | 40.2 | 44.3 |
| | RADE BBFM, own sync | 40.7 | 44.1 | 41.4 | 46.6 |
| FM discriminator | **Escher** | **41.4** | **43.6** | **42.2** | **45.8** |
| | RADE BBFM, ideal sync | 41.2 | 43.3 | 43.4 | 47.7 |
| | RADE BBFM, own sync | 42.5 | 46.0 | 43.6 | 48.3 |
| | FM, 5 kHz deviation | 48.8 | over 55 | 58.7² | never |

¹ Simulated: 34.6. The cable value rests on one point between two levels; the true value
is probably between the two. ² Simulated.

In plain words:

- **From I/Q, Escher needs 4 to 7 dB less signal than RADE BBFM with ideal sync**, and 7
  to 9 dB less than RADE with its own synchronisation.
- **Through an FM radio's discriminator the two are about equal**: both stop where the
  discriminator stops (its threshold, near 41 dB-Hz). Escher is 1 to 2 dB ahead for
  quality, level for words.
- **Both are 7 to 16 dB better than FM** for the same intelligibility.
- **On strong signals RADE BBFM scores higher PESQ**: about 2.7 against 2.5 for Escher,
  steady or fading. But in a blind listening test Escher was preferred: see below.

### Listening at strong signals

PESQ measures how closely the received speech follows the original. It was designed for
older, waveform-matching codecs and is known to judge neural vocoders unreliably: a
vocoder that makes speech sound natural without copying the waveform can score lower
than it sounds. So we also listened.

Blind A/B test on the cable recordings at 55 dB-Hz: Escher against RADE BBFM (ideal sync),
the same 20 clips, loudness matched, A and B shuffled, and the listener chose the one more
pleasant to listen to. **Escher was preferred in 13 of 20 pairs** (7 of 10 steady, 6 of 10
with fading). This was one listener, an author of Escher, so it is a first result, not proof:
with no real preference, 13 of 20 or more happens by chance about one time in eight.

![Impairments](compare/impairments.png)

**Fig. 3.** One thing wrong at a time, simulated, at three signal strengths. Here neither
receiver is given anything: both find the signal, its timing and its tuning themselves
(RADE with its own synchronisation). Tuning error, drift and clock error cost
Escher little. In fading and with a second path, and with ignition and power line noise,
Escher from I/Q keeps its quality best; at 52 dB-Hz the systems are close. The dip of
Escher at a drift of 400 Hz/s comes from the test: its drift reverses abruptly every few
seconds, and the receiver then looks for the signal again.

### Impulse noise

Ignition (50 pulses per second, 30 dB above the noise) and power line noise (20 dB
above it) at 46 and 52 dB-Hz, from Fig. 3, PESQ:

| | none | ignition | power line |
|---|---|---|---|
| Escher from I/Q, 46 dB-Hz | 2.52 | 2.52 | 2.48 |
| RADE BBFM from I/Q, 46 dB-Hz | 2.65 | 2.32 | 2.01 |
| Escher through an FM discriminator, 46 dB-Hz | 2.48 | 2.48 | 2.14 |
| RADE BBFM through an FM discriminator, 46 dB-Hz | 2.55 | 2.24 | 1.82 |
| Escher from I/Q, 52 dB-Hz | 2.48 | 2.51 | 2.53 |
| RADE BBFM from I/Q, 52 dB-Hz | 2.68 | 2.47 | 2.26 |

Escher's receiver has a noise blanker: from I/Q it finds the bursts, bridges them and
leaves them out of its solution, and loses almost nothing. Through an FM discriminator the
bursts are already smeared before Escher sees them, and it loses some quality there too.
RADE BBFM, as run here, has none. Noise that gets into the audio, such as alternator whine in a
car, was not tested.

## Size and processing

| | Escher | RADE BBFM |
|---|---|---|
| Weights | about 15 million (17 MB file, 8 bit) | about 2.7 million: encoder 0.94, decoder 0.90, FARGAN vocoder 0.82 |
| Transmit, one core of an Apple M5 Max | 60 times real time | about 500 times real time |
| Receive, same core | 20 times real time | about 200 times real time, without its modem |

Escher is about 5 times larger and needs about 10 times more processing to receive.
Both are far from the limits of a current phone or computer: receiving Escher takes about
a twentieth of one core. Escher's times are for this C library, including its receiver's
search and tracking; RADE BBFM's for its networks in PyTorch and its FARGAN vocoder in C
(from the Opus library), on one thread, without the time of its demodulator and
synchronisation.

## How it was measured

### The bench

- Signal generator: Rohde & Schwarz SMCV100B, playing each test signal from its
  arbitrary waveform memory at 240 kS/s, on 29.6 MHz.
- A 30 dB SMA attenuator (to 12.4 GHz) and 0.9 m of PTFE coax: 30.1 dB in all.
- Receiver: Icom IC-R8600, I/Q output at 240 kS/s, 16 bit, preamp on, attenuator off, RF gain full. All
  receivers work on this I/Q, resampled to 24 kHz. "FM discriminator" means a 12 kHz
  filter and a frequency discriminator in software, as in an FM radio.
- No noise was added: the receiver's own noise is the noise. *C*/*N*₀ is set by the
  generator level. Measured: noise figure 6.2 dB for receiver and 16-bit stream
  together, so *C*/*N*₀ = dBm at the input + 167.8 dB. The measured *C*/*N*₀ of the
  recordings agreed with the set value within 0.6 dB.
- Linear within 0.16 dB over 60 dB of level; the strongest recording used 11 of 32768
  steps of the receiver's output, far from overload.
- 14 levels from 28 to 55 dB-Hz, steady and with Rayleigh fading. The fading (25 Hz
  Doppler, a car at 2 m or a walk at 70 cm) was put into the generator's waveform, so it
  is the same for all systems.

### The signals

- One test signal holds all systems side by side on different frequencies (offsets 20
  to 74 kHz), so every system gets exactly the same level, noise and fading.
- Speech: 14 clips of 5.76 s, 11 from LibriSpeech speakers that Escher was not trained on,
  and 3 from other sources.
- **Escher:** this library's transmitter, as published.
- **RADE BBFM:** its published networks and FARGAN vocoder (radae commit a8f934f,
  model 250319_bbfm_lmr60), at 2000 symbols per second as root-raised-cosine pulses
  (roll-off 0.25), 1.8 kHz deviation for a symbol of 1.
  - *Ideal sync:* the receiver is told exactly where the signal starts and its tuning.
    No real receiver knows this; it is an upper bound for RADE BBFM.
  - *Own sync:* RADE's own single-carrier modem (2400 symbols per second, 16 of every
    96 for synchronisation), which finds timing and tuning itself, as a real receiver
    must. Escher is always measured this way.
- **FM:** 5 kHz deviation, pre-emphasis, audio to 3 kHz, as in an FM radio.

### Scoring

- PESQ wideband (P.862.2) and STOI against the original clip, after lining up in time.
  PESQ counts it against FM that its audio stops at 3 kHz.
- Word errors: Whisper small.en on the 12 English clips, scored against its own
  transcript of the original.
- Confidence intervals: bootstrap over the clips.

## Limits

- Cable only: no antenna, no real fading path, no interference from other stations.
  The fading is simulated, then played through real hardware.
- One receiver (IC-R8600). A receiver with a worse noise figure shifts all dBm values,
  not the dB-Hz values.
- RADE BBFM was run from its published research code, set up by us. Its authors may get
  better results from it; their own figures are in [their paper](https://arxiv.org/abs/2509.17286).
- PESQ, STOI and the speech recogniser are measures, not ears. The only listening test so
  far is the small one above.
- Escher's results are with the receiver of 20 December 2026, which fixed a loss of
  quality on strong fading signals.

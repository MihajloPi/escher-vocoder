# Using Escher in your own program

Everything is in `c/escher.h`. Speech is 16 kHz mono float within +/-1, the radio
side runs at 24,000 samples a second.

## Adding it

- Add `c/escher.c`, `c/escher.h`, `c/rx.inc`, `c/audio.inc` and `c/ident.inc`. Only
  `escher.c` is compiled; it includes the `.inc` files.
- Compile with `-O3 -ffast-math`, in debug builds too: without optimisation it
  is several times slower.
- Ship `weights/escher.bin` with your program and give its path to `escher_open`,
  which returns NULL if it cannot read it. It is 16.9 MB, 8-bit, and becomes
  32-bit in memory.
- For a small processor, ship `weights/escher_lite.bin` instead (4.6 MB). Nothing else
  changes: the two files send the same signal, so the two ends may use different ones.

## Rules

- Use one `escher_t` from one thread. Transmitting and receiving share working
  memory, so not even those two may run at once on it.
- One receiver at a time per process: some working memory is shared between
  receivers, also of different `escher_t`.
- Do not call it on a real-time audio thread. The receiver works in lumps of 60 ms
  of signal; the longest took 30 ms on an Apple M5 Max. Keep some speech queued
  ahead of the speaker (120 ms in the Mac app).
- Call `escher_tx_reset` before a transmission, `escher_rx_reset` after
  transmitting or changing frequency.

## Transmitting

1. `escher_tx_set_id(e, "W1AW", "FN31")`. The grid may have 4 or 6 characters, or be `""`.
2. Give `escher_tx` speech as it comes, in pieces of any size. No pre-emphasis,
   compression or tone. It returns the FM deviation in Hz; leave room for
   `3 * n / 2 + 720` samples.
3. At the end call `escher_tx_end` and send that too, or the last word is lost. Its
   300 ms of complete silence also tell the receiver that this is the end. So do not
   put a noise gate that gives complete silence between words ahead of Escher.

Into a transmitter:

- **FM modulator with frequency samples:** the output is what it wants. Scale so
  that 3,600 Hz fits. If it takes 8-bit samples, carry the rounding error on to
  the next sample.
- **I/Q transmitter:** `escher_fm` turns deviation into I/Q of constant level.
- **The stream may not slip.** If the transmitter pauses, leave out as many samples
  as the pause lasted. A hole of 0.3 ms is harmless; everything after it coming
  0.3 ms late, again and again, is not.
- **Sample clock:** tested to 50 parts per million off.
- **Deviation:** half costs about 6 dB of range, 1.7 times too much does no harm to
  reception, twice too much breaks reception from I/Q. Too much also widens
  the signal.

## Receiving from I/Q

1. Resample to 24,000 complex samples a second, filtering first. Keep the full 24
   kHz: that is what lets it find signals up to 8.5 kHz off tune. The level does
   not matter, but it must not clip.
2. `escher_rx(e, iq, n, out)`, I and Q interleaved; `out` needs
   `ESCHER_RX_MAX_OUT(n)` floats. It returns nothing while there is no signal.
3. Play the speech as it is. No squelch or de-emphasis is needed.

When a signal ends, the receiver holds its lock for a second or two, as it may be
only a fade, and gives silence by itself. Do not add a mute that acts on a short drop in
signal: in weak, fading signals that takes away words.

## Receiving from an FM radio's loudspeaker

`escher_rx_audio` takes the radio's loudspeaker or headphone audio at 24 kHz, at
any volume and either polarity. Squelch open, noise reduction and tone controls
off. It needs a signal about 6 dB stronger than from I/Q, more in fading. This
has only been tested with simulated radios.

## Status

`escher_rx_status` gives lock, signal over noise density (within about 1 dB from
I/Q), tuning error, how clean the voice values are, and the callsign and grid.

## Examples

- `c/escher_cli.c`: files in, files out. The shortest example.
- `app/Engine.swift`: live audio, the queue ahead of the speaker, status.

## On the air

In many countries amateur transmissions may not hide their meaning. Make sure
that the method you use is publicly documented before you transmit.

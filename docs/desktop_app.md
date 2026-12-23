# The desktop app

The desktop app lets you hear Escher without a radio. Your voice or a recording
goes through Escher's transmitter, a simulated radio link and Escher's receiver,
in real time, next to ordinary FM sent with the same power through the same link.
You set the signal strength, tuning, fading and noise, and switch between what
Escher and FM make of it. It runs on Windows, macOS and Linux.

![The desktop app: Escher locked at 40 dB-Hz in walking fading, 1.5 kHz off tune, callsign read](desktop.png)

*Escher at 40 dB-Hz, walking fading, 1.5 kHz off tune: locked, following the offset, callsign read. The waterfall shows the carrier line with the voice band around it, fading in and out.*

- [Starting it](#starting-it)
- [The window](#the-window)
- [The simulated radio link](#the-simulated-radio-link)
- [Listen to](#listen-to)
- [Reading the receiver](#reading-the-receiver)
- [Things to try](#things-to-try)
- [Arranging the panels](#arranging-the-panels)
- [Command line and environment](#command-line-and-environment)
- [Files](#files)
- [Troubleshooting](#troubleshooting)
- [The Mac app](#the-mac-app)

## Starting it

Build it as in [building.md](building.md), then run:

| System | Program |
|---|---|
| Windows | `build\escher-desktop.exe` |
| macOS | `build/EscherDesktop.app` (double-click it, or `open build/EscherDesktop.app`) |
| Linux | `build/escher-desktop` |

After `cmake --install`, it is in the install folder's `bin` (Windows, Linux) or at
its top (macOS). The program needs its files next to it (or in the app bundle);
the build and the install put them there ([Files](#files)).

Press **Space** (or **Start**). The first voice plays through the link at 43 dB-Hz,
a signal at which ordinary FM is barely more than noise.

## The window

There are five panels, a menu bar and, at the right of the menu bar, the receiver's
state (`LOCKED`, `SEARCHING` or `STOPPED`).

| Panel | Shows |
|---|---|
| **Spectrum** (top left) | the channel as the receiver gets it, 24 kHz wide: above, the spectrum now; below, a waterfall of the last 12 seconds, newest at the top. It shows the Escher channel, or the FM channel while you listen to FM. |
| **Escher receiver** | whether Escher's receiver is locked, the signal strength it measures, how far off tune the signal is, and how much of the time the noise blanker works |
| **Station heard** | the callsign and grid locator read from the signal |
| **Simulated radio link** | the link's settings: strength, tuning, fading, noise, which receiver |
| **Listen to** | what you hear, start and stop, microphone, callsign and grid to send, the voice |

Menus:

- **File:** *Open a recording…* (also by dropping a file on the window), *Quit*.
- **View:** show or hide each panel, *Reset layout*, and *Panels may leave the window*.
- **Help:** *About Escher*.

**The spectrum.** The scale runs from −70 to 0 dB, where 0 dB is a steady carrier of
the signal's full power. The waterfall is dark just under the noise of the moment and
brightest 35 dB above it. Escher's signal shows as a line in the middle (the carrier
that is left over) with its voice band on either side, out to about ±2 kHz, then
sloping down. Ordinary FM is a wider, varying smear with speech; at the same power it
reaches farther out (5 kHz deviation). Tuning, the satellite pass and fading are easy
to see in the waterfall.

## The simulated radio link

The same link carries Escher and ordinary FM (5 kHz deviation): the same power,
noise, tuning and fading, so you can compare them fairly. Every setting takes effect
at once, while it plays.

**Signal** (26 to 65 dB-Hz): signal power over the noise in 1 Hz, C/N0. Below the
slider is the voltage at a receiver's input (50 Ω) that gives this, for a receiver
with a 5 dB noise figure. In a 12.5 kHz channel the SNR is 41 dB less: at 37 dB-Hz
the noise is 2.5 times as strong as the signal. Ordinary FM is noisy below about
50 dB-Hz and only noise below 40; Escher from I/Q goes down to about 31.

**Tuning** (±8.5 kHz): how far the transmitter is off the receiver's frequency.
Escher's receiver finds the signal anywhere in this range by itself and shows the
offset. The FM receiver does not retune, so FM gets worse as you move away.

**Fading**: Rayleigh fading, as when the signal arrives by several paths at once
and you move through the pattern they make. The number is the Doppler frequency, how
fast it fades:

| Setting | Doppler | Like |
|---|---|---|
| Steady | none | a fixed station in the open |
| Walking | 2 Hz | a hand-held, walking |
| Car, 2 m | 13 Hz | a car at about 100 km/h on 145 MHz |
| Car, 70 cm | 40 Hz | a car at about 100 km/h on 435 MHz |
| Aircraft | 120 Hz | an aircraft, or a fast car higher up in frequency |

**Noise**:

| Setting | Noise |
|---|---|
| Plain noise | white noise only |
| Ignition | as well, 50 sharp pulses a second at random, each 30 dB above the noise of 1 ms |
| Power line | as well, bursts 1 ms long and 20 dB above the noise, 120 times a second |

Escher's noise blanker takes most of both out; watch the blanker line in the receiver
panel.

**Receiver**: what Escher's receiver is given.

- *SDR (I/Q)*: the signal itself, as an SDR gives it. The best range.
- *FM radio's loudspeaker*: the sound an ordinary FM radio makes of the signal (a
  12 kHz channel filter, discriminator, de-emphasis, 300 Hz to 3 kHz audio). This is how
  you would receive Escher without an SDR, through a sound card. It needs about 6 dB
  more signal; its strength is shown as "about".

**Hills and buildings**: the level drifts slowly up and down, by 6 dB rms over
seconds, as when driving past hills and buildings.

**Dropouts**: no signal at all for 0.2 s every second, as behind a bridge or
a building. Listen to how Escher holds the lock and bridges short gaps.

**Satellite pass**: the ISS straight overhead, 420 km up at 7.4 km/s, heard on
437.8 MHz with the receiver not retuned. Doppler makes the frequency slide from 8 kHz
high to 8 kHz low in 130 s, fastest at the middle of the pass, then it starts again.
Escher's receiver follows it.

## Listen to

| Choice | You hear |
|---|---|
| **Escher** | what Escher's receiver decodes |
| **FM, 5 kHz** | ordinary FM voice through the same link, as an ordinary FM radio plays it |
| **Original** | the voice going in, unchanged |
| **Escher on air** | the Escher signal itself as an ordinary FM receiver's discriminator hears it: what other stations on the channel hear (a noise-like sound, not speech) |

**Start / Stop** (or **Space**, when you are not typing in a field).

**Microphone** sends your own voice instead of a recording. **Use headphones**: with
loudspeakers the sound goes round in circles. On macOS the system asks for
permission the first time.

**Call** and **Grid**: the callsign and Maidenhead locator (4 or 6 characters) sent
beside the voice, every 2.4 seconds. If they cannot be packed, a red line says
so, and nothing is sent beside the voice. What fits: one or two characters, a digit,
and up to three letters (`W1AW`, `YT1GS`, `2E0ABC`); not four letters after the digit
or a slash. See [how_it_works.md](how_it_works.md#callsign-and-grid).

**Voice**: the recordings to play, over and over. The three that come with the app
(a low-voiced man, a Polish man, a Japanese woman: none of them heard in training),
`sample.wav` if there is one next to the program, and any you open.

**Open WAV…**: WAV, FLAC or MP3, any sample rate, mono or stereo (mixed to mono),
at least a second long. You can also drop a file on the window. On Linux the dialog
needs `zenity`, `kdialog` or `qarma`; without one, drop the file instead.

## Reading the receiver

| Shown | Means |
|---|---|
| `STOPPED` | not running |
| `SEARCHING` | no signal found yet, or lost; the receiver looks again every 120 ms |
| `LOCKED` | following a signal |
| `43 dB-Hz   +0 Hz` | measured strength, and how far off tune (from I/Q) |
| `about 50 dB-Hz` | the strength, roughly, from the FM radio's audio |
| `noise blanker: 4% of the time` | the share of the signal the blanker removed |
| **Station heard** | the callsign and grid read; it stays after the signal goes, until you start again |

After a lock it takes about a second, several on a weak or fading signal, before the
callsign appears: it is read from 2.4 s blocks, adding up the repeats, and only shown
once its check sum fits.

## Things to try

- Set the signal to **37 dB-Hz** and switch between **Escher** and **FM, 5 kHz**.
  Then 34 and 31 dB-Hz.
- Tune **+5 kHz** off: Escher's receiver follows, FM is gone.
- **Car, 70 cm** fading at 40 dB-Hz, then **Aircraft**.
- **Ignition** noise at 43 dB-Hz: listen to FM's clicks, and watch the blanker.
- **Dropouts**: Escher keeps the lock through 0.2 s gaps.
- **Satellite pass**, and watch the line slide across the waterfall.
- **FM radio's loudspeaker**: from about 43 dB-Hz up, nearly as good as I/Q.
- **Microphone** with headphones, and your own callsign.

## Arranging the panels

The panels are built with Dear ImGui's docking. You can:

- **Move a panel:** each panel's title tab is hidden while it is alone in its place;
  click the small triangle at its top left corner to show it, then drag the tab.
- **Stack panels** as tabs, or **split** a place, by dropping a panel on the arrows
  that appear over another panel.
- **Pull a panel out of the window** into a window of its own, for example the
  spectrum on a second screen. *View → Panels may leave the window* turns this off.
- **Close a panel** with the × on its tab; *View* shows it again.
- **Resize** by dragging the dark gaps between panels.
- *View → Reset layout* brings back the arrangement it started with.

The layout is kept between runs in `layout.ini`, in
`%APPDATA%\Escher` (Windows), `~/Library/Application Support/Escher` (macOS) or
`$XDG_CONFIG_HOME/escher`, by default `~/.config/escher` (Linux). Delete the file to
start afresh.

## Command line and environment

```
escher-desktop [--weights FILE] [--selftest [SECONDS]]
```

| Option | |
|---|---|
| `--weights FILE` | another weights file, for example `escher_lite.bin` (otherwise `escher.bin` next to the program) |
| `--selftest [SECONDS]` | no window and no sound: SECONDS (10) of the first voice through transmitter, link and receiver, as fast as it goes. Prints the lock, strength, offset and callsign every second, then the speed, and `PASS` (exit 0) if it locked, read the callsign and grid sent, and gave speech; else `FAIL` (exit 1). `ctest` runs this. |
| `--help` | the usage |

Environment variables set the controls at launch (they also apply to `--selftest`):

| Variable | Sets |
|---|---|
| `ESCHER_CN0=37` | the signal, dB-Hz |
| `ESCHER_TUNING=2000` | the tuning, Hz |
| `ESCHER_FADING=0…4` | Steady, Walking, Car 2 m, Car 70 cm, Aircraft |
| `ESCHER_NOISE=0…2` | Plain, Ignition, Power line |
| `ESCHER_LISTEN=0…3` | Escher, FM, Original, Escher on air |
| `ESCHER_SPEAKER=1` | receive from the FM radio's loudspeaker |
| `ESCHER_PASS=1` | the satellite pass |
| `ESCHER_AUTOSTART=1` | start at once |
| `ESCHER_MUTE=1` | no sound (for automated checks) |
| `ESCHER_WEIGHTS=FILE` | as `--weights` |
| `ESCHER_RESOURCES=DIR` | look for the weights, fonts and voices in DIR first |
| `ESCHER_NO_VIEWPORTS=1` | panels stay inside the window |

For example, a check of the hard case, a weak, fading, mistuned signal received
through a loudspeaker:

```sh
ESCHER_CN0=46 ESCHER_FADING=2 ESCHER_TUNING=3000 ESCHER_SPEAKER=1 build/escher-desktop --selftest 20
```

(On Windows, in PowerShell: `$env:ESCHER_CN0=46; ...; build\escher-desktop.exe --selftest 20`.)

## Files

The app looks for its files in these folders, in order, and takes the first it finds:

1. `ESCHER_RESOURCES`, if set;
2. macOS: the app bundle's `Contents/Resources`;
3. the folder of the program;
4. `../share/escher` from the program (Linux, installed).

| File | |
|---|---|
| `escher.bin` | the weights; without them the app opens but cannot run |
| `voices/*.wav` | the voices in the list, sorted by name |
| `sample.wav` | optional; first in the list as "Sample" |
| `Roboto-Medium.ttf`, `Cousine-Regular.ttf` | the fonts; without them it falls back to Dear ImGui's built-in font |

To add a voice for good, put a WAV file into `desktop_app/voices` and build again (or into
`voices` next to the program). Underscores in the file name become spaces in the list.

## Troubleshooting

| Problem | What to do |
|---|---|
| "Cannot load the model weights (escher.bin)." | the file is not next to the program: build again, or give `--weights` |
| "Audio could not start" | no output device, or it is in use; with **Microphone**: no microphone, or no permission (macOS: System Settings → Privacy & Security → Microphone) |
| Speech stutters | the computer may be too slow: the self-test prints the speed, which must be well above 1x. (A Debug build is not the cause: the library is always built optimised.) |
| Whistling or howling with the microphone | use headphones |
| No file dialog on Linux | install `zenity` (GNOME) or `kdialog` (KDE), or drop the file on the window |
| Panels pulled out of the window misbehave (Linux, some window managers) | *View → Panels may leave the window* off, or `ESCHER_NO_VIEWPORTS=1` |
| Wayland | the app is built for X11 and runs through XWayland; `-DESCHER_GLFW_WAYLAND=ON` builds Wayland support too |
| Text too small or too large | it follows the screen's scale (Windows, Linux) at start and when moved to another screen |
| "cannot open a window with OpenGL 3" | the graphics driver has no OpenGL 3: update it (on a virtual machine, enable 3D acceleration) |

## The Mac app

`desktop_app/macos/` holds the original Mac app, written in SwiftUI with AVAudioEngine:
`desktop_app/macos/build.sh weights/escher.bin` builds `build/Escher.app`. It has the same
controls and does the same, in a fixed native window, and also has switches for Escher or
Escher Lite at each end. The desktop app is its port to
all three systems; `desktop_app/src/engine.cpp` follows `desktop_app/macos/src/Engine.swift` step by step.

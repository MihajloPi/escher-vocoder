#!/usr/bin/env python3
"""Makes the README's numbers and graphs from the C library and its weights.

Speech quality against signal strength, for Escher and ordinary FM, and the
transmitted spectrum. Needs numpy, scipy, pesq and matplotlib.

Usage: python -B scripts/quality.py WEIGHTS.bin OUT_DIR VOICE.wav...
"""

import ctypes
import json
import multiprocessing
import sys

import numpy as np
from pesq import pesq

import make_demo

LEVELS = (28, 31, 34, 37, 40, 43, 46, 49, 52, 55, 60)
FS = make_demo.FS
FLOATS = make_demo.FLOATS
POINTER = make_demo.POINTER
INK, INK2, GRID, BG = "#0b0b0b", "#52514e", "#e1e0d9", "#fcfcfb"


def _receive_from_audio(lib, weights, y, cn0):
    """Sends y with Escher and receives it from an FM radio's loudspeaker.

    Returns:
        The deviation sent, and the speech received.
    """
    c_int = ctypes.c_int
    for name, result, args in (
        ("FmRadioOpen", POINTER, []),
        ("FmRadioRx", None, [POINTER, FLOATS, c_int, FLOATS]),
        ("EscherRxAudio", c_int, [POINTER, FLOATS, c_int, FLOATS]),
    ):
        function = getattr(lib, name)
        function.restype = result
        function.argtypes = args
    escher = lib.EscherOpen(weights.encode())
    n = len(y) * 3 // 2
    deviation = np.zeros(n + 12 * 720, np.float32)
    k = lib.EscherTx(escher, y, len(y), deviation)
    k += lib.EscherTxEnd(escher, deviation[k:])
    deviation = deviation[:k].copy()
    iq = np.zeros(2 * k, np.float32)
    phase = ctypes.c_double(0)
    lib.EscherFm(deviation, k, ctypes.byref(phase), iq)
    settings = make_demo.Settings(cn0)
    lib.RadioSimRun(lib.RadioSimOpen(1), ctypes.byref(settings), iq, k)
    radio = lib.FmRadioOpen()
    pieces = []
    audio = np.zeros(1440, np.float32)
    out = np.zeros(2 * 1440 + 24000, np.float32)
    for j in range(0, k - 1439, 1440):
        lib.FmRadioRx(radio, iq[2 * j:2 * j + 2880].copy(), 1440, audio)
        pieces.append(out[:lib.EscherRxAudio(escher, audio, 1440, out)].copy())
    return deviation, np.concatenate(pieces)


def measure(job):
    """Scores one voice at one signal strength.

    Args:
        job: (path of the voice, path of escher.bin, C/N0 in dB-Hz).

    Returns:
        The path, the C/N0, the PESQ of Escher from I/Q, Escher from radio
        audio, FM at 5 kHz and FM at 2.5 kHz deviation, and the deviation sent
        at the lowest level (else None).
    """
    path, weights, cn0 = job
    lib = make_demo.load_library()
    x = make_demo.read_wav(path)
    y = np.r_[np.zeros(24000, np.float32), x, np.zeros(16000, np.float32)]
    y = y[:len(y) // 480 * 480].copy()
    fm, es = make_demo.through_links(lib, weights, y, cn0)
    i = make_demo.find_offset(
        make_demo.through_links(lib, weights, y, 90)[0], x)
    narrow_fm = make_demo.through_links(lib, weights, y, cn0, 2500.)[0]
    deviation, from_audio = _receive_from_audio(lib, weights, y, cn0)
    scores = []
    for z, at in ((es, None), (from_audio, None), (fm, i), (narrow_fm, i)):
        if len(z) < len(x) + 800:
            scores.append(1.04)
            continue
        at = make_demo.find_offset(z, x) if at is None else at
        try:
            scores.append(pesq(16000, x, z[at:at + len(x)], "wb"))
        except Exception:  # pylint: disable=broad-except
            scores.append(1.04)
    return path, cn0, scores, deviation if cn0 == LEVELS[0] else None


def _spectrum(deviations):
    """Returns frequencies and the mean power spectrum, at 96 kHz."""
    power = 0
    for v in deviations:  # 96 kHz, to see the next channel
        m = len(v)
        spec = np.fft.rfft(v)
        up = np.fft.irfft(np.r_[spec, np.zeros(2 * m + 1 - len(spec))],
                          4 * m) * 4
        z = np.exp(2j * np.pi * np.cumsum(up) / 96000)[2 * 96000:-2 * 96000]
        frames = np.lib.stride_tricks.sliding_window_view(z, 8192)[::4096]
        frames = frames * np.blackman(8192)
        power = power + (abs(np.fft.fftshift(np.fft.fft(frames), 1))**2).mean(0)
    freqs = np.fft.fftshift(np.fft.fftfreq(8192, 1 / 96000))
    return freqs, power / power.sum()


def _axes(plt, width, title):
    fig, ax = plt.subplots(figsize=(width, 4.4),
                           facecolor=BG,
                           layout="constrained")
    ax.set_facecolor(BG)
    ax.grid(color=GRID, lw=.8)
    ax.set_axisbelow(True)
    ax.spines[["top", "right"]].set_visible(False)
    ax.set_title(title)
    return fig, ax


def _plot(out, table, freqs, power):
    import matplotlib  # pylint: disable=import-outside-toplevel
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt  # pylint: disable=import-outside-toplevel
    plt.rcParams.update({
        "font.size": 10,
        "text.color": INK,
        "axes.edgecolor": GRID,
        "axes.labelcolor": INK2,
        "xtick.color": INK2,
        "ytick.color": INK2,
        "axes.titlelocation": "left"
    })
    fig, ax = _axes(plt, 8.5, "Speech quality against signal strength")
    levels = LEVELS[1:]
    for i, (name, colour, marker) in enumerate((
        ("Escher, from I/Q", "#2a78d6", "o"),
        ("Escher, from an FM radio's loudspeaker", "#1baf7a", "s"),
        ("Ordinary FM, 5 kHz deviation", "#eb6834", "^"),
        ("Narrow FM, 2.5 kHz deviation", "#8a5a3c", "D"),
    )):
        ax.plot(levels, [table[c][i] for c in levels],
                color=colour,
                lw=2,
                marker=marker,
                ms=8,
                mec=BG,
                mew=1.5,
                label=name)
    ax.set(xlabel="Signal power over noise density, dB-Hz",
           ylabel="PESQ (higher is better)",
           ylim=(.9, 2.8))
    fig.legend(loc="outside lower center", ncols=2, frameon=False)
    fig.savefig(out + "/quality.png", dpi=150)

    fig, ax = _axes(plt, 8.5, "Transmitted spectrum")
    ax.axvspan(-6.25, 6.25, color="#f0efec", lw=0)
    ax.plot(freqs / 1000,
            10 * np.log10(np.convolve(power, np.ones(9), "same") + 1e-14),
            color="#2a78d6",
            lw=2)
    ax.text(-6.1, -2, "12.5 kHz", color=INK2, va="top", fontsize=9)
    ax.set(xlim=(-18, 18),
           ylim=(-100, 0),
           xlabel="Offset from the carrier, kHz",
           ylabel="Power per 100 Hz, dB below total")
    fig.savefig(out + "/spectrum.png", dpi=150)


def main(argv):
    weights, out, voices = argv[1], argv[2], argv[3:]
    with multiprocessing.Pool(8) as pool:
        results = pool.map(measure,
                           [(p, weights, c) for c in LEVELS for p in voices], 1)
    table = {
        c: np.mean([q for _, k, q, _ in results if k == c], 0) for c in LEVELS
    }
    print(
        len(voices), "voices\ndB-Hz  Escher I/Q  Escher FM radio audio  "
        "FM 5 kHz  FM 2.5 kHz")
    for c in LEVELS:
        print(c, *("%.2f" % v for v in table[c]))

    deviations = [x for *_, x in results if x is not None]
    peak = max(abs(v).max() for v in deviations)
    rms = np.sqrt(np.mean([np.mean(v[FS * 2:-FS * 2]**2) for v in deviations]))
    freqs, power = _spectrum(deviations)
    cumulative = np.cumsum(power)

    def band_db(lo, hi):
        return 10 * np.log10(power[(freqs > lo) & (freqs < hi)].sum())

    print("peak deviation %.0f Hz, rms %.0f Hz; 99%% of the power in %.0f Hz; "
          "next channel (8.5 kHz wide, 12.5 kHz away) %.1f dB; outside "
          "+-6.25 kHz %.1f dB" %
          (peak, rms, np.interp(.995, cumulative, freqs) -
           np.interp(.005, cumulative, freqs), band_db(
               8250, 16750), 10 * np.log10(power[abs(freqs) > 6250].sum())))
    with open(out + "/quality.json", "w", encoding="utf-8") as f:
        json.dump(
            {
                "levels": LEVELS,
                "pesq": [list(map(float, table[c])) for c in LEVELS],
                "f": freqs.tolist(),
                "p": (10 * np.log10(power / power.max() + 1e-14)).tolist()
            }, f)
    _plot(out, table, freqs, power)


if __name__ == "__main__":
    main(sys.argv)

#!/usr/bin/env python3
"""Measures how many dB Escher gains over ordinary FM.

Narrowband PESQ (so that FM is not marked down for its 3 kHz audio) and STOI
against signal strength, and the strength each needs for the same score. Run
from the top folder. Needs numpy, scipy and pesq.

Usage: python -B scripts/gain.py OUT_DIR VOICE.wav...
"""

import json
import multiprocessing
import sys

sys.path.insert(0, "scripts")

# pylint: disable=wrong-import-position
import numpy as np
from pesq import pesq
from scipy import signal

import make_demo

LEVELS = list(range(28, 71, 2))
WEIGHTS = "weights/escher.bin"


def _frames(v, window):
    return np.lib.stride_tricks.sliding_window_view(v, 256)[::128] * window


def stoi(x, y):
    """Short-time objective intelligibility of y against the clean x.

    Written from Taal et al., "An algorithm for intelligibility prediction of
    time-frequency weighted noisy speech", IEEE TASLP 2011: 10 kHz, 15 third
    octaves from 150 Hz, 384 ms segments.

    Args:
        x: Clean speech at 16 kHz.
        y: The same speech as received, lined up with x.

    Returns:
        STOI, from 0 to 1.
    """
    x, y = (signal.resample_poly(v, 5, 8) for v in (x, y))
    window = np.hanning(258)[1:-1]
    clean, heard = _frames(x, window), _frames(y, window)
    energy = 20 * np.log10(np.linalg.norm(clean, axis=1) + 1e-9)
    keep = energy > energy.max() - 40
    clean, heard = (abs(np.fft.rfft(v[keep], 512))**2 for v in (clean, heard))
    freqs = np.arange(257) * 10000 / 512
    centres = 150 * 2**(np.arange(15) / 3)
    bands = np.array([
        (freqs >= a * 2**(-1 / 6)) & (freqs < a * 2**(1 / 6)) for a in centres
    ], float)
    clean, heard = np.sqrt(clean @ bands.T), np.sqrt(heard @ bands.T)
    scores = []
    for m in range(30, len(clean) + 1):
        a, b = clean[m - 30:m].T, heard[m - 30:m].T
        b = b * np.linalg.norm(a, axis=1, keepdims=True) / (
            np.linalg.norm(b, axis=1, keepdims=True) + 1e-12)
        b = np.minimum(b, a * (1 + 10**.75))
        a = a - a.mean(1, keepdims=True)
        b = b - b.mean(1, keepdims=True)
        scores.append(
            (a * b).sum(1) /
            (np.linalg.norm(a, axis=1) * np.linalg.norm(b, axis=1) + 1e-12))
    return float(np.mean(scores))


def measure(job):
    """Scores one voice at one signal strength.

    Args:
        job: (path of the voice, C/N0 in dB-Hz).

    Returns:
        The C/N0, and (narrowband PESQ, STOI) for Escher, FM at 5 kHz and FM
        at 2.5 kHz deviation.
    """
    path, cn0 = job
    lib = make_demo.load_library()
    x = make_demo.read_wav(path)
    y = np.r_[np.zeros(24000, np.float32), x, np.zeros(16000, np.float32)]
    y = y[:len(y) // 480 * 480].copy()
    scores = []
    clean = {
        d: make_demo.through_links(lib, WEIGHTS, y, 90, d)
        for d in (5000., 2500.)
    }
    fm, es = make_demo.through_links(lib, WEIGHTS, y, cn0)
    narrow_fm = make_demo.through_links(lib, WEIGHTS, y, cn0, 2500.)[0]
    for z, ref in ((es, None), (fm, clean[5000.][0]), (narrow_fm,
                                                       clean[2500.][0])):
        if len(z) < len(x) + 800:
            scores.append((1., 0.))
            continue
        at = make_demo.find_offset(z if ref is None else ref, x)
        v = z[at:at + len(x)]
        if len(v) < len(x):
            v = np.r_[v, np.zeros(len(x) - len(v))]
        try:
            narrowband = pesq(8000,
                              signal.resample_poly(x, 1, 2).astype(np.float32),
                              signal.resample_poly(v, 1, 2).astype(np.float32),
                              "nb")
        except Exception:  # pylint: disable=broad-except
            narrowband = 1.
        scores.append((narrowband, stoi(x, v)))
    return cn0, scores


def main(argv):
    voices = argv[2:]
    with multiprocessing.Pool(8) as pool:
        results = pool.map(measure, [(p, c) for c in LEVELS for p in voices], 1)
    table = np.array(
        [np.mean([q for k, q in results if k == c], 0) for c in LEVELS])
    print("C/N0  nbPESQ: Escher FM5 FM2.5 | STOI: Escher FM5 FM2.5")
    for c, t in zip(LEVELS, table):
        print(c, *("%.2f" % v for v in t[:, 0]), "|",
              *("%.3f" % v for v in t[:, 1]))

    def needs(system, measure_index, value):
        best = np.maximum.accumulate(table[:, system, measure_index])
        if best[-1] < value:
            return None
        return float(np.interp(value, best, LEVELS))

    for measure_index, name, values in ((0, "nbPESQ", (1.8, 2., 2.2, 2.4, 2.6,
                                                       2.8)),
                                        (1, "STOI", (.6, .65, .7, .75, .8,
                                                     .85))):
        for value in values:
            levels = (needs(s, measure_index, value) for s in range(3))
            print(name, value, "needs",
                  [None if z is None else round(z, 1) for z in levels])
    with open(argv[1] + "/gain.json", "w", encoding="utf-8") as f:
        json.dump(table.tolist(), f)


if __name__ == "__main__":
    main(sys.argv)

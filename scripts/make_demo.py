#!/usr/bin/env python3
"""Makes the listening samples in docs/audio.

For each voice: the original, ordinary FM (5 kHz deviation) and Escher, at the
same transmitter power and the same noise. Uses the C library only.

Usage: python -B scripts/make_demo.py OUT_DIR WEIGHTS.bin CN0 VOICE.wav...
"""

import ctypes
import os
import subprocess
import sys
import tempfile
import wave

import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FS = 24000  # Signal samples per second.
FLOATS = np.ctypeslib.ndpointer(np.float32, flags="C")
POINTER = ctypes.c_void_p


class Settings(ctypes.Structure):
    """RadioSimSettings from radiosim.h."""

    _fields_ = [
        ("cn0_db", ctypes.c_float),
        ("tuning_hz", ctypes.c_float),
        ("fade_hz", ctypes.c_float),
        ("hills", ctypes.c_int),
        ("gaps", ctypes.c_int),
        ("noise", ctypes.c_int),
    ]


def load_library():
    """Builds the C library and the radio simulator, and loads them.

    Returns:
        The library, with argument and result types set for the functions
        used here.
    """
    so = os.path.join(tempfile.mkdtemp(), "e.so")
    subprocess.run([
        "cc", "-O3", "-ffast-math", "-shared", "-fPIC", "-I",
        os.path.join(ROOT, "include"), "-o", so,
        os.path.join(ROOT, "src", "escher.c"),
        os.path.join(ROOT, "src", "radiosim.c"), "-lm"
    ],
                   check=True)
    lib = ctypes.CDLL(so)
    c_int = ctypes.c_int
    for name, result, args in (
        ("EscherOpen", POINTER, [ctypes.c_char_p]),
        ("EscherTx", c_int, [POINTER, FLOATS, c_int, FLOATS]),
        ("EscherTxEnd", c_int, [POINTER, FLOATS]),
        ("EscherFm", None, [FLOATS, c_int, POINTER, FLOATS]),
        ("EscherRx", c_int, [POINTER, FLOATS, c_int, FLOATS]),
        ("RadioSimOpen", POINTER, [ctypes.c_uint]),
        ("RadioSimRun", None, [POINTER, POINTER, FLOATS, c_int]),
        ("FmVoiceOpen", POINTER, [ctypes.c_float]),
        ("FmVoiceTx", None, [POINTER, FLOATS, c_int, FLOATS]),
        ("FmVoiceRx", None, [POINTER, FLOATS, c_int, FLOATS, c_int]),
    ):
        function = getattr(lib, name)
        function.restype = result
        function.argtypes = args
    return lib


def read_wav(path):
    """Reads a 16 kHz mono WAV file as floats in +-1."""
    with wave.open(path) as w:
        assert w.getframerate() == 16000 and w.getnchannels() == 1
        samples = np.frombuffer(w.readframes(w.getnframes()), "<i2")
        return samples.astype(np.float32) / 32768


def write_wav(path, x):
    """Writes floats in +-1 as a 16 kHz mono WAV file."""
    with wave.open(path, "wb") as w:
        w.setparams((1, 2, 16000, 0, "NONE", ""))
        w.writeframes((np.clip(x, -.99, .99) * 32767).astype("<i2").tobytes())


def through_links(lib, weights, y, cn0, deviation=5000.):
    """Sends speech over ordinary FM and over Escher, through the same link.

    Args:
        lib: The library, from load_library().
        weights: Path of escher.bin.
        y: Speech at 16 kHz, a whole number of 480-sample frames.
        cn0: Signal power over noise density, dB-Hz.
        deviation: Peak deviation of the ordinary FM, Hz.

    Returns:
        The FM receiver's audio and Escher's speech, both at 16 kHz.
    """
    settings = Settings(cn0)
    n = len(y) * 3 // 2
    iq = np.zeros(2 * n, np.float32)
    fm = lib.FmVoiceOpen(deviation)
    fm_audio = np.zeros(len(y) + 8, np.float32)
    lib.FmVoiceTx(fm, y, len(y), iq)
    lib.RadioSimRun(lib.RadioSimOpen(1), ctypes.byref(settings), iq, n)
    lib.FmVoiceRx(fm, iq, n, fm_audio, 0)

    escher = lib.EscherOpen(weights.encode())
    deviation_out = np.zeros(n + 12 * 720, np.float32)
    k = lib.EscherTx(escher, y, len(y), deviation_out)
    k += lib.EscherTxEnd(escher, deviation_out[k:])
    deviation_out = deviation_out[:k].copy()
    iq = np.zeros(2 * k, np.float32)
    phase = ctypes.c_double(0)
    lib.EscherFm(deviation_out, k, ctypes.byref(phase), iq)
    lib.RadioSimRun(lib.RadioSimOpen(1), ctypes.byref(settings), iq, k)
    pieces = []
    out = np.zeros(2 * 1440 + 24000, np.float32)
    for i in range(0, k, 1440):
        chunk = iq[2 * i:2 * i + 2880].copy()
        pieces.append(out[:lib.EscherRx(escher, chunk,
                                        len(chunk) // 2, out)].copy())
    return fm_audio, np.concatenate(pieces)


def _envelope(v):
    return np.convolve(abs(v), np.ones(400) / 400, "same")[::16]


def find_offset(q, x):
    """Returns where x starts in q, by loudness over time."""
    v, t = _envelope(q), _envelope(x)
    t = t - t.mean()
    scores = [(v[i:i + len(t)] * t).sum() / (v[i:i + len(t)].std() + 1e-3)
              for i in range(len(v) - len(t))]
    return 16 * int(np.argmax(scores))


def lined_up(lib, weights, x, cn0):
    """Returns the FM and the Escher version of x, lined up with it and as loud.

    The FM delay never changes, so it is taken from a clean signal.
    """
    y = np.r_[np.zeros(16000, np.float32), x, np.zeros(16000, np.float32)]
    y = y[:len(y) // 480 * 480].copy()
    fm, es = through_links(lib, weights, y, cn0)
    i = find_offset(through_links(lib, weights, y, 90)[0], x)
    j = find_offset(es, x)
    return [q * x.std() / q.std() for q in (fm[i:i + len(x)], es[j:j + len(x)])]


def main(argv):
    out, weights, cn0 = argv[1], argv[2], float(argv[3])
    lib = load_library()
    os.makedirs(out, exist_ok=True)
    try:
        from pesq import pesq  # pylint: disable=import-outside-toplevel
    except ImportError:
        pesq = None
    for path in argv[4:]:
        x = read_wav(path)
        fm, es = lined_up(lib, weights, x, cn0)
        name = os.path.splitext(os.path.basename(path))[0]
        name = name.lstrip("0123456789_").lower()
        write_wav(f"{out}/{name}_original.wav", x)
        write_wav(f"{out}/{name}_{cn0:.0f}dB_fm.wav", fm)
        write_wav(f"{out}/{name}_{cn0:.0f}dB_escher.wav", es)
        if pesq:
            scores = tuple(pesq(16000, x, q[:len(x)], "wb") for q in (fm, es))
            print(name, cn0, "PESQ  FM %.2f  Escher %.2f" % scores, flush=True)


if __name__ == "__main__":
    main(sys.argv)

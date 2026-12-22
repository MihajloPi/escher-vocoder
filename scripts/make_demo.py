#!/usr/bin/env python3
"""The listening samples in docs/audio: the original, ordinary FM (5 kHz deviation) and
Escher at the same transmitter power and the same noise. C library only.
usage: python -B scripts/make_demo.py OUT_DIR WEIGHTS.bin CN0 VOICE.wav..."""
import ctypes as C, os, subprocess, sys, tempfile, wave
import numpy as np
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
F = np.ctypeslib.ndpointer(np.float32, flags="C"); V = C.c_void_p
class Set(C.Structure): _fields_ = [("cn0_db", C.c_float), ("tuning_hz", C.c_float), ("fade_hz", C.c_float), ("hills", C.c_int), ("gaps", C.c_int), ("noise", C.c_int)]
def library():
    so = os.path.join(tempfile.mkdtemp(), "e.so")
    subprocess.run(["cc", "-O3", "-ffast-math", "-shared", "-fPIC", "-I", os.path.join(ROOT, "include"), "-o", so,
                    os.path.join(ROOT, "src", "escher.c"), os.path.join(ROOT, "src", "radiosim.c"), "-lm"], check=True); l = C.CDLL(so)
    for n, r, a in (("escher_open", V, [C.c_char_p]), ("escher_tx", C.c_int, [V, F, C.c_int, F]), ("escher_tx_end", C.c_int, [V, F]), ("escher_fm", None, [F, C.c_int, V, F]), ("escher_rx", C.c_int, [V, F, C.c_int, F]),
                    ("radiosim_open", V, [C.c_uint]), ("radiosim_run", None, [V, V, F, C.c_int]), ("fmvoice_open", V, [C.c_float]), ("fmvoice_tx", None, [V, F, C.c_int, F]), ("fmvoice_rx", None, [V, F, C.c_int, F, C.c_int])):
        f = getattr(l, n); f.restype = r; f.argtypes = a
    return l
def read(p):
    with wave.open(p) as w: assert w.getframerate() == 16000 and w.getnchannels() == 1; return np.frombuffer(w.readframes(w.getnframes()), "<i2").astype(np.float32) / 32768
def write(p, x):
    with wave.open(p, "wb") as w: w.setparams((1, 2, 16000, 0, "NONE", "")); w.writeframes((np.clip(x, -.99, .99) * 32767).astype("<i2").tobytes())
def links(l, weights, y, cn0, dev=5000.):
    s = Set(cn0); n = len(y) * 3 // 2; iq = np.zeros(2 * n, np.float32); f = l.fmvoice_open(dev); a = np.zeros(len(y) + 8, np.float32)
    l.fmvoice_tx(f, y, len(y), iq); l.radiosim_run(l.radiosim_open(1), C.byref(s), iq, n); l.fmvoice_rx(f, iq, n, a, 0)
    e = l.escher_open(weights.encode()); d = np.zeros(n + 12 * 720, np.float32); k = l.escher_tx(e, y, len(y), d); k += l.escher_tx_end(e, d[k:]); d = d[:k].copy(); iq = np.zeros(2 * k, np.float32); ph = C.c_double(0)
    l.escher_fm(d, k, C.byref(ph), iq); l.radiosim_run(l.radiosim_open(1), C.byref(s), iq, k); b = []; o = np.zeros(2 * 1440 + 24000, np.float32)
    for i in range(0, k, 1440): q = iq[2 * i:2 * i + 2880].copy(); b.append(o[:l.escher_rx(e, q, len(q) // 2, o)].copy())
    return a, np.concatenate(b)
def where(q, x):
    """Where x starts in q, by loudness over time."""
    env = lambda v: np.convolve(abs(v), np.ones(400) / 400, "same")[::16]; v, t = env(q), env(x); t = t - t.mean()
    return 16 * int(np.argmax([(v[i:i + len(t)] * t).sum() / (v[i:i + len(t)].std() + 1e-3) for i in range(len(v) - len(t))]))
def through(l, weights, x, cn0):
    """The FM and the Escher version of x, lined up with it and as loud. The FM delay never changes: taken from a clean signal."""
    y = np.r_[np.zeros(16000, np.float32), x, np.zeros(16000, np.float32)]; y = y[:len(y) // 480 * 480].copy()
    fm, es = links(l, weights, y, cn0); i, j = where(links(l, weights, y, 90)[0], x), where(es, x)
    return [q * x.std() / q.std() for q in (fm[i:i + len(x)], es[j:j + len(x)])]
FS = 24000
if __name__ == "__main__":
    out, weights, cn0 = sys.argv[1], sys.argv[2], float(sys.argv[3]); l = library(); os.makedirs(out, exist_ok=True)
    try: from pesq import pesq
    except ImportError: pesq = None
    for p in sys.argv[4:]:
        x = read(p); fm, es = through(l, weights, x, cn0); n = os.path.splitext(os.path.basename(p))[0].lstrip("0123456789_").lower()
        write(f"{out}/{n}_original.wav", x); write(f"{out}/{n}_{cn0:.0f}dB_fm.wav", fm); write(f"{out}/{n}_{cn0:.0f}dB_escher.wav", es)
        if pesq: print(n, cn0, "PESQ  FM %.2f  Escher %.2f" % tuple(pesq(16000, x, q[:len(x)], "wb") for q in (fm, es)), flush=True)

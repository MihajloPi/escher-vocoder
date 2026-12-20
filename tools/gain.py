#!/usr/bin/env python3
"""How many dB Escher gains over ordinary FM: narrowband PESQ (so that FM is not
marked down for its 3 kHz audio) and STOI against signal strength, and the
strength each needs for the same score. Run from the top folder; it compiles the
library with cc.
Needs numpy, scipy and pesq.
usage: python -B tools/gain.py OUT_DIR VOICE.wav..."""
import sys, json; sys.path.insert(0, "tools")
from multiprocessing import Pool
import numpy as np
from scipy.signal import resample_poly
from make_demo import library, links, read, where
from pesq import pesq
L = list(range(28, 71, 2))
def stoi(x, y):                      # Taal 2011, written from the paper: 10 kHz, 15 third octaves from 150 Hz, 384 ms
    x, y = (resample_poly(v, 5, 8) for v in (x, y)); w = np.hanning(258)[1:-1]
    fr = lambda v: np.lib.stride_tricks.sliding_window_view(v, 256)[::128] * w
    X, Y = fr(x), fr(y); e = 20 * np.log10(np.linalg.norm(X, axis=1) + 1e-9); k = e > e.max() - 40
    X, Y = (abs(np.fft.rfft(v[k], 512)) ** 2 for v in (X, Y)); f = np.arange(257) * 10000 / 512; c = 150 * 2 ** (np.arange(15) / 3)
    B = np.array([(f >= a * 2 ** (-1 / 6)) & (f < a * 2 ** (1 / 6)) for a in c], float); X, Y = np.sqrt(X @ B.T), np.sqrt(Y @ B.T); r = []
    for m in range(30, len(X) + 1):
        a, b = X[m - 30:m].T, Y[m - 30:m].T; b = b * np.linalg.norm(a, axis=1, keepdims=True) / (np.linalg.norm(b, axis=1, keepdims=True) + 1e-12); b = np.minimum(b, a * (1 + 10 ** .75))
        a = a - a.mean(1, keepdims=True); b = b - b.mean(1, keepdims=True); r.append((a * b).sum(1) / (np.linalg.norm(a, axis=1) * np.linalg.norm(b, axis=1) + 1e-12))
    return float(np.mean(r))
def one(a):
    p, c = a; l = library(); w = "weights/escher.bin"; x = read(p); y = np.r_[np.zeros(24000, np.float32), x, np.zeros(16000, np.float32)]; y = y[:len(y) // 480 * 480].copy(); q = []
    cl = {d: links(l, w, y, 90, d) for d in (5000., 2500.)}
    fm, es = links(l, w, y, c); nf = links(l, w, y, c, 2500.)[0]
    for z, ref in ((es, None), (fm, cl[5000.][0]), (nf, cl[2500.][0])):
        if len(z) < len(x) + 800: q.append((1., 0.)); continue
        at = where(z if ref is None else ref, x); v = z[at:at + len(x)]
        if len(v) < len(x): v = np.r_[v, np.zeros(len(x) - len(v))]
        try: n = pesq(8000, resample_poly(x, 1, 2).astype(np.float32), resample_poly(v, 1, 2).astype(np.float32), "nb")
        except Exception: n = 1.
        q.append((n, stoi(x, v)))
    return c, q
if __name__ == "__main__":
    V = sys.argv[2:]
    with Pool(8) as P: R = P.map(one, [(p, c) for c in L for p in V], 1)
    T = np.array([np.mean([q for k, q in R if k == c], 0) for c in L]); print("C/N0  nbPESQ: Escher FM5 FM2.5 | STOI: Escher FM5 FM2.5")
    for c, t in zip(L, T): print(c, *("%.2f" % v for v in t[:, 0]), "|", *("%.3f" % v for v in t[:, 1]))
    def at(s, m, v): y = np.maximum.accumulate(T[:, s, m]); return float(np.interp(v, y, L)) if y[-1] >= v else None
    for m, n, vs in ((0, "nbPESQ", (1.8, 2., 2.2, 2.4, 2.6, 2.8)), (1, "STOI", (.6, .65, .7, .75, .8, .85))):
        for v in vs: print(n, v, "needs", [None if z is None else round(z, 1) for z in (at(s, m, v) for s in range(3))])
    json.dump(T.tolist(), open(sys.argv[1] + "/gain.json", "w"))

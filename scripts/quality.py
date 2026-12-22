#!/usr/bin/env python3
"""The README's numbers and graphs, from the C library and its weights: speech
quality against signal strength, for Escher and ordinary FM, and the
transmitted spectrum. Needs numpy, scipy, pesq and matplotlib.
usage: python -B scripts/quality.py WEIGHTS.bin OUT_DIR VOICE.wav..."""
import ctypes as C, json, sys
from multiprocessing import Pool
import numpy as np
from make_demo import F, FS, Set, V, library, links, read, where
from pesq import pesq
LEVELS = (28, 31, 34, 37, 40, 43, 46, 49, 52, 55, 60)
def one(a):
    p, weights, c = a; l = library(); x = read(p); y = np.r_[np.zeros(24000, np.float32), x, np.zeros(16000, np.float32)]; y = y[:len(y) // 480 * 480].copy()
    fm, es = links(l, weights, y, c); i = where(links(l, weights, y, 90)[0], x); nf = links(l, weights, y, c, 2500.)[0]
    for n, r, g in (("fmradio_open", V, []), ("fmradio_rx", None, [V, F, C.c_int, F]), ("escher_rx_audio", C.c_int, [V, F, C.c_int, F])): f = getattr(l, n); f.restype = r; f.argtypes = g
    e = l.escher_open(weights.encode()); n = len(y) * 3 // 2; d = np.zeros(n + 12 * 720, np.float32); k = l.escher_tx(e, y, len(y), d); k += l.escher_tx_end(e, d[k:]); d = d[:k].copy(); iq = np.zeros(2 * k, np.float32); ph = C.c_double(0)
    l.escher_fm(d, k, C.byref(ph), iq); s = Set(c); l.radiosim_run(l.radiosim_open(1), C.byref(s), iq, k); r = l.fmradio_open(); b, au, o = [], np.zeros(1440, np.float32), np.zeros(2 * 1440 + 24000, np.float32)
    for j in range(0, k - 1439, 1440): l.fmradio_rx(r, iq[2 * j:2 * j + 2880].copy(), 1440, au); b.append(o[:l.escher_rx_audio(e, au, 1440, o)].copy())
    sp = np.concatenate(b); q = []
    for z, at in ((es, None), (sp, None), (fm, i), (nf, i)):
        if len(z) < len(x) + 800: q.append(1.04); continue
        at = where(z, x) if at is None else at
        try: q.append(pesq(16000, x, z[at:at + len(x)], "wb"))
        except Exception: q.append(1.04)
    return p, c, q, d if c == LEVELS[0] else None
if __name__ == "__main__":
    weights, out, voices = sys.argv[1], sys.argv[2], sys.argv[3:]
    with Pool(8) as P: R = P.map(one, [(p, weights, c) for c in LEVELS for p in voices], 1)
    T = {c: np.mean([q for _, k, q, _ in R if k == c], 0) for c in LEVELS}
    print(len(voices), "voices\ndB-Hz  Escher I/Q  Escher FM radio audio  FM 5 kHz  FM 2.5 kHz")
    for c in LEVELS: print(c, *("%.2f" % v for v in T[c]))
    d = [x for *_, x in R if x is not None]; n = [len(v) for v in d]; pk = max(abs(v).max() for v in d); rms = np.sqrt(np.mean([np.mean(v[FS * 2:-FS * 2] ** 2) for v in d]))
    W = 0
    for v in d:                                              # 96 kHz, to see the next channel
        m = len(v); D = np.fft.rfft(v); u = np.fft.irfft(np.r_[D, np.zeros(2 * m + 1 - len(D))], 4 * m) * 4; z = np.exp(2j * np.pi * np.cumsum(u) / 96000)[2 * 96000:-2 * 96000]
        f = np.lib.stride_tricks.sliding_window_view(z, 8192)[::4096] * np.blackman(8192); W = W + (abs(np.fft.fftshift(np.fft.fft(f), 1)) ** 2).mean(0)
    h = np.fft.fftshift(np.fft.fftfreq(8192, 1 / 96000)); W = W / W.sum(); c = np.cumsum(W); m = lambda a, b: 10 * np.log10(W[(h > a) & (h < b)].sum())
    print("peak deviation %.0f Hz, rms %.0f Hz; 99%% of the power in %.0f Hz; next channel (8.5 kHz wide, 12.5 kHz away) %.1f dB; outside +-6.25 kHz %.1f dB" % (pk, rms, np.interp(.995, c, h) - np.interp(.005, c, h), m(8250, 16750), 10 * np.log10(W[abs(h) > 6250].sum())))
    json.dump(dict(levels=LEVELS, pesq=[list(map(float, T[c])) for c in LEVELS], f=h.tolist(), p=(10 * np.log10(W / W.max() + 1e-14)).tolist()), open(out + "/quality.json", "w"))
    import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt
    INK, INK2, GRID, BG = "#0b0b0b", "#52514e", "#e1e0d9", "#fcfcfb"
    plt.rcParams.update({"font.size": 10, "text.color": INK, "axes.edgecolor": GRID, "axes.labelcolor": INK2, "xtick.color": INK2, "ytick.color": INK2, "axes.titlelocation": "left"})
    def axes(w, t): fig, a = plt.subplots(figsize=(w, 4.4), facecolor=BG, layout="constrained"); a.set_facecolor(BG); a.grid(color=GRID, lw=.8); a.set_axisbelow(True); a.spines[["top", "right"]].set_visible(False); a.set_title(t); return fig, a
    fig, a = axes(8.5, "Speech quality against signal strength"); L = LEVELS[1:]
    for i, (n, k, m) in enumerate((("Escher, from I/Q", "#2a78d6", "o"), ("Escher, from an FM radio's loudspeaker", "#1baf7a", "s"), ("Ordinary FM, 5 kHz deviation", "#eb6834", "^"), ("Narrow FM, 2.5 kHz deviation", "#8a5a3c", "D"))): a.plot(L, [T[c][i] for c in L], color=k, lw=2, marker=m, ms=8, mec=BG, mew=1.5, label=n)
    a.set(xlabel="Signal power over noise density, dB-Hz", ylabel="PESQ (higher is better)", ylim=(.9, 2.8)); fig.legend(loc="outside lower center", ncols=2, frameon=False); fig.savefig(out + "/quality.png", dpi=150)
    fig, a = axes(8.5, "Transmitted spectrum"); a.axvspan(-6.25, 6.25, color="#f0efec", lw=0); a.plot(h / 1000, 10 * np.log10(np.convolve(W, np.ones(9), "same") + 1e-14), color="#2a78d6", lw=2); a.text(-6.1, -2, "12.5 kHz", color=INK2, va="top", fontsize=9)
    a.set(xlim=(-18, 18), ylim=(-100, 0), xlabel="Offset from the carrier, kHz", ylabel="Power per 100 Hz, dB below total"); fig.savefig(out + "/spectrum.png", dpi=150)

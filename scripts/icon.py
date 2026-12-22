#!/usr/bin/env python3
"""Draws the Escher icon: an FM wave.

Its height never changes, only its spacing, as in the signal Escher sends.
Needs numpy and Pillow.

Usage: python scripts/icon.py OUT.png
"""

import sys

import numpy as np
from PIL import Image
from PIL import ImageDraw

INK, CREAM, OCHRE = "#1a1714", "#f3ead7", "#dda63a"
SIZE = 1024


def draw(path):
    """Draws the icon, SIZE pixels square, into the PNG file at path."""
    n = SIZE * 4  # drawn four times larger, then reduced
    c = n / 2
    u = c * .965
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse([c - u, c - u, c + u, c + u], fill=CREAM)
    r = u * .955
    d.ellipse([c - r, c - r, c + r, c + r], fill=INK)
    t = np.linspace(-1, 1, 24000)
    f = 1.15 + 2.6 * np.exp(-(t / .34)**2)
    phase = 2 * np.pi * np.cumsum(f) * (t[1] - t[0])
    phase -= phase[len(phase) // 2]
    w = u * .05
    for x, y in zip(c + t * u * .72, c - np.sin(phase) * u * .36):
        d.ellipse([x - w, y - w, x + w, y + w], fill=CREAM)
    w = u * .0175
    for s in (-1, 1):
        y = c + s * u * .56
        d.rounded_rectangle([c - u * .5, y - w, c + u * .5, y + w],
                            w,
                            fill=OCHRE)
    im.resize((SIZE, SIZE), Image.LANCZOS).save(path, optimize=True)


if __name__ == "__main__":
    draw(sys.argv[1])

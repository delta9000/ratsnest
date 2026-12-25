#!/usr/bin/env python3
"""Coefficients for the polyphase IIR half-bands in src/dsp/oversample.h.

A half-band H(z) = (A0(z^2) + z^-1 A1(z^2)) / 2, each path a chain of
first-order allpasses (a + z^-2) / (1 + a z^-2); coefficients alternate
between the paths. The closed form for the elliptic half-band's
coefficients is from R. A. Valenzuela and A. G. Constantinides, "Digital
signal processing schemes for efficient interpolation and decimation",
IEE Proceedings G, Dec 1983, transcribed from Laurent de Soras's hiir
(PolyphaseIir2Designer, WTFPL v2). See docs/attribution.md.

Usage: tools/design_halfband.py   (prints both stages and their attenuation)
"""
import argparse
import cmath
import math


def design(n, tbw):
    """n coefficients; tbw = transition bandwidth, a fraction of the rate."""
    k = math.tan((1 - tbw * 2) * math.pi / 4) ** 2
    kk = (1 - k * k) ** 0.25
    e = 0.5 * (1 - kk) / (1 + kk)
    e4 = e ** 4
    q = e * (1 + e4 * (2 + e4 * (15 + 150 * e4)))
    order = 2 * n + 1
    coefs = []
    for c in range(1, n + 1):
        num, i, sign = 0.0, 0, 1
        while True:
            t = q ** (i * (i + 1)) * math.sin((2 * i + 1) * c * math.pi / order) * sign
            num, sign, i = num + t, -sign, i + 1
            if abs(t) < 1e-100:
                break
        den, i, sign = 0.0, 1, -1
        while True:
            t = q ** (i * i) * math.cos(2 * i * c * math.pi / order) * sign
            den, sign, i = den + t, -sign, i + 1
            if abs(t) < 1e-100:
                break
        ww = num * q ** 0.25 / (den + 0.5)
        w2 = ww * ww
        x = math.sqrt((1 - w2 * k) * (1 - w2 / k)) / (1 + w2)
        coefs.append((1 - x) / (1 + x))
    return coefs


def gain(coefs, f):
    """|H| at f (a fraction of the rate)."""
    z = cmath.exp(2j * math.pi * f)
    paths = [1, 1]
    for i, a in enumerate(coefs):
        paths[i % 2] *= (a + z ** -2) / (1 + a * z ** -2)
    return abs(0.5 * (paths[0] + paths[1] / z))


def report(name, n, tbw):
    c = design(n, tbw)
    stop = 0.25 + tbw / 2
    worst = max(gain(c, stop + (0.5 - stop) * i / 2000) for i in range(2001))
    print(f"{name}: {n} coefficients, flat to {0.25 - tbw / 2:.3f}, "
          f"{20 * math.log10(worst):.1f} dB past {stop:.3f}")
    print("    " + ", ".join(f"{a:.9f}f" for a in c))


if __name__ == "__main__":
    argparse.ArgumentParser(description=__doc__,
                            formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    report("kStage1", 8, 0.04)
    report("kStage2", 4, 0.27)

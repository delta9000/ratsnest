#!/usr/bin/env python3
"""Fits how a player's touch changes a bass note: the `bass` module's rules for
`vel`, `mute` and the pitch a hard pluck starts sharp by.

    tools/fit_touch.py DIR    # DIR holds clones of the three sets named in SETS

The bass whose tone the networks learn was recorded at one level per note, so
touch comes from other basses, only ever as the change between two notes of the
same bass at the same place. That cancels its tone, and a rule of a few numbers
carries over to a bass it was not fitted on better than a network does.
The rules, with f a partial's frequency, m the note's MIDI number, v = `vel`:

  level   LEVEL log2(v / REF) + SHELF (v - REF) / (1 + (CORNER / f)^STEEP)  dB
  sharp   SHARP v^4 2^(-(m - 28) / 10) exp(-4 t)                      cents
  palm    PALM f mute^2 added to both decay rates                     1/s

The palm set is only lightly damped: it sets the rule's shape and lands near
`mute` 0.4. PALM itself is what the electric guitar's palm mutes add per hertz.
Prints how far each rule misses, on places held out as in train_guitar.py.
"""
import argparse
import re
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy.optimize import minimize
from scipy.signal import resample_poly
from train_guitar import BASS, RATE, fit_pitch, held_out, hertz, midi_of

REF, LEVEL, SHELF, CORNER, STEEP, SHARP, PALM = 0.7, 2.0, 36.0, 500.0, 2.5, 10.0, 0.058
SETS = {"growly": ("growlybass/sustain", {"pp": 0.25, "p": 0.5, "f": 0.75, "ff": 1.0}),
        "dark": ("black-and-blue-basses/Samples/darkblack/reg", {"p": 0.25, "mp": 0.5, "mf": 0.75, "f": 1.0}),
        "ringing": ("pastabass/samples/linguine", {"vl1": 0.33, "vl2": 0.66, "vl3": 1.0}),
        "damped": ("pastabass/samples/tagliatelle", {"vl1": 0.33, "vl2": 0.66, "vl3": 1.0})}
WIN, HOP, PARTIALS = 8192, 1024, 60


def measure(job):
    """Partials' level in dB from 0.1 to 0.27 s, their floor and decay (1/s), and pitch over time."""
    path, kind, vel, midi = job
    x, rate = sf.read(path)
    x = resample_poly(x.mean(1) if x.ndim > 1 else x, RATE, rate)
    x = x[max(0, np.argmax(np.abs(x) > 0.06 * np.abs(x).max()) - 48):][:4 * RATE]
    _, f0, stiff = fit_pitch(x, hertz(midi), 1.2e-4, BASS, 4.0)
    k = np.arange(1, PARTIALS + 1)
    f = k * f0 * np.sqrt(1 + stiff * k * k)
    window = np.hanning(WIN) / (WIN / 4)
    pad = np.r_[np.zeros(WIN // 2), x]
    spec = np.array([np.abs(np.fft.rfft(pad[i:i + WIN] * window, 2 * WIN)) for i in range(0, len(pad) - WIN, HOP)])
    df = RATE / 2 / WIN
    near = lambda hz, r: np.rint(hz / df).astype(int)[:, None] + np.arange(-r, r + 1)  # noqa: E731
    level = 20 * np.log10(spec[:, near(f, 3)].max(2) + 1e-7)
    floor = 20 * np.log10(np.median(spec[-30:][:, near(f - f0 / 2, 2)], (0, 2)) + 1e-7)
    decay = np.full(PARTIALS, np.nan)
    for i, y in enumerate(level[3:].T):
        n = np.argmax(np.r_[y < max(floor[i] + 10, y[0] - 20), True])
        if n >= 4:
            decay[i] = -np.polyfit(np.arange(n) * HOP / RATE, y[:n], 1)[0] / 8.686
    return kind, midi, vel, f, 10 * np.log10((10 ** (level[4:13] / 10)).mean(0)), floor, decay, cents_over_time(x, f[:12])


def cents_over_time(x, f, win=4096, hop=480, n=200):
    """How sharp the low partials run against where they settle, each 10 ms."""
    x = np.r_[np.zeros(win // 2), x, np.zeros(max(0, n * hop + win - len(x)))]
    seen = np.lib.stride_tricks.sliding_window_view(x, win)[::hop][:n] * np.hanning(win)
    phase = -2j * np.pi * f / RATE
    z = seen @ np.exp(phase * np.arange(win)[:, None]) * np.exp(phase * hop * np.arange(n)[:, None])
    cents = np.angle(z[1:] * z[:-1].conj()) / (2 * np.pi * hop / RATE) / f * 1731.2
    cents, weight = (cents - np.median(cents[120:190], 0)).T, np.sqrt(np.abs(z[1:])).T * f[:, None] ** 0.7
    order = cents.argsort(0)
    share = np.take_along_axis(weight, order, 0).cumsum(0)
    return np.take_along_axis(cents, order, 0)[(share > share[-1] / 2).argmax(0), np.arange(n - 1)]


def velocity_db(f, v, level, shelf, corner, steep):
    return level * np.log2(v / REF) + shelf * (v - REF) / (1 + (corner / f) ** steep)


def brightness(level, f):
    power = 10 ** (level / 10)
    return 10 * np.log10(power[f > 500].sum() / power[f <= 500].sum())


def fit_velocity(places):
    pairs = []
    for (kind, midi, string), notes in places.items():
        if kind in ("growly", "dark"):
            pairs += [(kind, held_out(string, midi), a, b, notes[a], notes[b]) for a in notes for b in notes if a != b]

    def miss(rule, held):
        out = []
        for _, h, va, vb, a, b in pairs:
            if h != held:
                continue
            f, seen = a[0], (a[1] > a[2] + 8) & (a[0] < 6000)
            guess = a[1] + (velocity_db(f, vb, *rule) - velocity_db(f, va, *rule) if rule is not None else 0)
            both = lambda y: 10 * np.log10(10 ** (y / 10) + 10 ** (b[2] / 10))  # noqa: E731
            weight = seen * 10 ** (0.35 * np.maximum(b[1] - b[1].max(), -60) / 20)
            out.append((np.abs(both(guess) - both(b[1])) * weight).sum() / weight.sum())
        return np.mean(out)
    used = (LEVEL, SHELF, CORNER, STEEP)
    best = minimize(lambda r: miss(r, False), used, method="Nelder-Mead", options=dict(maxiter=250)).x
    for name, rule in (("vel ignored", None), ("as the guitar's level, no tilt", (7.5, 0, 500, 2.5)), ("best fit", best), ("as used", used)):
        print(f"velocity, {name}: miss {miss(rule, False):.2f} dB fitted, {miss(rule, True):.2f} dB held out", "" if rule is None else np.round(rule, 2))
    for kind in ("growly", "dark"):
        rows = []
        for name, held, va, vb, a, b in pairs:
            if name == kind and held and (va, vb) == (1.0, 0.25):
                s = a[0] < 6000
                g = a[1] + velocity_db(a[0], vb, *used) - velocity_db(a[0], va, *used)
                total = [10 * np.log10((10 ** (y[s] / 10)).sum()) for y in (b[1], g, a[1])]
                bright = [brightness(y[s], a[0][s]) for y in (b[1], g, a[1])]
                rows.append([total[0] - total[2], total[1] - total[2], bright[0] - bright[2], bright[1] - bright[2]])
        print(f"  {kind}, softest less loudest, held out: level %.1f dB, ours %.1f; over against under 500 Hz %.1f dB, ours %.1f" % tuple(np.mean(rows, 0)))


def fit_sharp(places):
    t = np.arange(3, 150) * 0.01
    weight = np.exp(-2 * t) + 0.05
    notes = [(held_out(string, midi), midi, v, n[4][3:150]) for (kind, midi, string), some in places.items() if kind in ("growly", "dark") for v, n in some.items()]
    held, midi, v = (np.array(a)[:, None] for a in list(zip(*notes))[:3])
    truth, held = np.array([n[3] for n in notes]), held[:, 0]
    rule = lambda r: r[0] * v ** r[1] * 2 ** (-(midi - 28) / r[2]) * np.exp(-r[3] * t)  # noqa: E731
    miss = lambda guess, s: ((np.abs(guess - truth) * weight).sum(1) / weight.sum())[s].mean()  # noqa: E731
    used = (SHARP, 4, 10, 4)
    best = minimize(lambda r: miss(rule(r), ~held), used, method="Nelder-Mead").x
    for name, guess in (("none", 0 * truth), ("the guitar's rule", 3.5 * v ** 2 * np.exp(-4 * t)), (f"best fit {np.round(best, 1)}", rule(best)), ("as used", rule(used))):
        print(f"sharp at first, {name}: miss {miss(guess, ~held):.2f} cents fitted, {miss(guess, held):.2f} held out")


def fit_palm(places):
    rows = []
    for (kind, midi, string), damped in places.items():
        if kind == "damped":
            for v, d in damped.items():
                r = places["ringing", midi, string][v]
                rows += [(midi, f, a, b) for f, a, b in zip(r[0][:24], r[3], d[3]) if a > 0.05 and b > 0.05]
    midi, f, ring, damp = np.array(rows).T
    grid = np.geomspace(0.002, 0.05, 80)
    miss = lambda c, s: np.abs(np.log((ring + c * f) / damp))[s].mean()  # noqa: E731
    best = {m: grid[np.argmin([miss(c, midi != m) for c in grid])] for m in set(midi)}
    ours = ring + np.vectorize(best.get)(midi) * f
    print(f"damping: {np.median(list(best.values())):.4f} per second per hertz, `mute` {np.sqrt(np.median(list(best.values())) / PALM):.2f}; each place left out in turn:")
    for lo, hi in ((0, 150), (150, 400), (400, 1000), (1000, 2500)):
        s = (f >= lo) & (f < hi)
        print(f"  {lo}-{hi} Hz, seconds to -20 dB: ringing %.2f, damped %.2f, ours %.2f" % tuple(np.median(2.303 / x[s]) for x in (ring, damp, ours)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dir", type=Path)
    jobs = []
    for kind, (folder, layers) in SETS.items():
        for path in sorted((ap.parse_args().dir / folder).glob("*.wav")):
            words = path.stem.split("_")
            note = next(w for w in words if re.fullmatch(r"[a-g]b?\d", w))
            midi = midi_of(note[0].upper() + note[1:]) - 12  # named an octave high
            if 28 <= midi <= 55 and words[-1] in ("rr1", "rr2"):
                jobs.append((path, kind, next(layers[w] for w in words if w in layers), midi))
    takes = defaultdict(list)
    with ProcessPoolExecutor() as pool:
        for kind, midi, vel, *found in pool.map(measure, jobs, chunksize=4):
            takes[kind, midi, vel].append(found)
    places = defaultdict(dict)
    for (kind, midi, vel), found in takes.items():
        string = max(s for s in range(4) if BASS.open[s] <= midi)
        places[kind, midi, string][vel] = [np.nanmean(v, 0) for v in zip(*found)]
    fit_velocity(places)
    fit_sharp(places)
    fit_palm(places)


if __name__ == "__main__":
    main()

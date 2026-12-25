#!/usr/bin/env python3
"""Trains the `cello` module's network and writes src/dsp/cello.inc.

    pip install numpy scipy soundfile "jax[cpu]" optax
    tools/train_cello.py DIR --fetch   # University of Iowa, 200 MB

DIR holds the recordings; --fetch gets them first. About five minutes on four
cores after that. One (string, pitch) in six is held out of training and
scored; docs/attribution.md quotes that score. The stages:

  cut      each recorded scale into its notes
  analyse  200 times a second: the pitch, 160 harmonics, 20 bands of what is left
  train    a small net from (string, pitch, loudness) that mixes learned level
           curves over frequency and over harmonic number, fitted in dB
"""
import argparse
import os
import re
import subprocess
import urllib.parse
from concurrent.futures import ProcessPoolExecutor
from functools import partial
from pathlib import Path

os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")  # the pool below already fills the cores
import jax
import jax.numpy as jnp
import numpy as np
import optax
import soundfile as sf
from scipy.signal import butter, fftconvolve, resample_poly, sosfiltfilt

SITE = "https://theremin.music.uiowa.edu/"
RATE, HOP, HARM = 48000, 240, 160
OPEN = np.array([36, 43, 50, 57])  # C G D A
EDGES = np.geomspace(100, 16000, 21)  # of the noise bands
QUIET, LOUD = -52.0, -12.0  # dBFS of loudness 0 and 1
LOG_LO, LOG_HI = np.log(60.0), np.log(16000.0)
MIX, HIDDEN, NOISE_HIDDEN, BODY, FINE, ORDER = 4, 8, 12, 64, 256, 24
RUMBLE = butter(4, 45, "high", fs=RATE, output="sos")


def fetch(raw):
    raw.mkdir(parents=True, exist_ok=True)
    page = subprocess.run(["curl", "-sf", SITE + "MIScello.html"], capture_output=True, check=True).stdout.decode("latin-1")
    for link in sorted(set(re.findall(r'href="([^"]*\.arco\.[^"]*\.aiff)"', page))):
        out = raw / link.split("/")[-1]
        if not out.exists():
            subprocess.run(["curl", "-sf", "--retry", "3", "-o", str(out), SITE + urllib.parse.quote(link)], check=True)


def hertz(midi):
    return 440.0 * 2 ** ((midi - 69) / 12)


def midi_of(name):
    m = re.fullmatch(r"([A-G])(b?)(\d)", name)
    return dict(C=0, D=2, E=4, F=5, G=7, A=9, B=11)[m[1]] - (m[2] == "b") + 12 * (int(m[3]) + 1)


def held_out(string, midi):
    return (midi * 7 + string * 3) % 6 == 0


def cut(x):
    """(start, end) of every note, parted by a quarter second of quiet."""
    level = np.sqrt(np.convolve(x**2, np.ones(960) / 960, "same"))[::480]
    on = level > max(np.percentile(level, 99.5) * 10 ** (-38 / 20), np.percentile(level, 3) * 3)
    runs, start, last = [], None, 0
    for i, sounding in enumerate(np.r_[on, np.zeros(30, bool)]):
        if sounding:
            start, last = i if start is None else start, i
        elif start is not None and i - last > 25:
            if last - start > 60:
                runs.append((max(0, start - 10) * 480, (last + 25) * 480))
            start = None
    return runs


def rough_pitch(y, lo, hi):
    """The pitch whose first 15 harmonics stand furthest above the gaps between them."""
    w, size = y[len(y) // 4:len(y) * 3 // 4][:96000], 1 << 18
    spec = np.log(np.abs(np.fft.rfft(w * np.hanning(len(w)), size)) + 5e-7 * np.abs(w).max() * len(w))

    def top(a, b):
        return spec[int(a * size / RATE):int(b * size / RATE) + 2].max()
    found = np.arange(lo, hi, 0.1)
    scores = [sum(top(k * f * 0.997, k * f * 1.003) - top((k - 0.5) * f - 4, (k - 0.5) * f + 4) for k in range(1, 16)) for f in hertz(found)]
    return found[int(np.argmax(scores))]


def track(y, midi):
    """f0 in every frame, from the autocorrelation near one period."""
    f, n = hertz(midi), len(y) // HOP
    width, lo, hi = int(max(4 * RATE / f, 1200)), int(RATE / f / 1.12), int(RATE / f * 1.12) + 2
    pad, r = np.pad(y, (width, width + hi + 2)), np.zeros((n, hi - lo))
    for i in range(n):
        a = pad[width + i * HOP - width // 2:][:width // 2 * 2]
        long = pad[width + i * HOP - width // 2:][:width // 2 * 2 + hi]
        energy = np.convolve(long**2, np.ones(len(a)), "valid")[lo:hi]
        r[i] = np.correlate(long, a, "valid")[lo:hi] / np.sqrt(energy * (a @ a) + 1e-12)
    j, q = r.argmax(1).clip(1, r.shape[1] - 2), np.arange(n)
    bend = (r[q, j - 1] - r[q, j + 1]) / (2 * (r[q, j - 1] - 2 * r[q, j] + r[q, j + 1]) - 1e-12)
    f0, sure = RATE / (lo + j + np.clip(bend, -1, 1)), r.max(1)
    if (sure > 0.8).sum() < 20:
        return None, sure
    f0 = np.interp(q, q[sure > 0.8], f0[sure > 0.8])
    return np.array([np.median(f0[max(0, i - 4):i + 5]) for i in q]), sure


def harmonics(y, f0, count=HARM):
    """Complex level of each harmonic in every frame, and their sum as sound."""
    n, t = len(f0), np.arange(len(y))
    frames, middle = np.arange(n) * HOP, np.median(f0)
    phase = 2 * np.pi * np.cumsum(np.interp(t, frames, f0)) / RATE
    w = np.hanning((int(max(4 * RATE / middle, 480)) | 1) + 2)[1:-1]  # four periods null the neighbours
    out, total = np.zeros((n, count), complex), np.zeros(len(y))
    for k in range(1, min(count, int(16000 / middle)) + 1):
        z = 2 * fftconvolve(y * np.exp(-1j * k * phase), w / w.sum(), "same")[::HOP][:n]
        out[:len(z), k - 1] = z
        total += ((np.interp(t, frames, z.real) + 1j * np.interp(t, frames, z.imag)) * np.exp(1j * k * phase)).real
    return out, total


def refine(y, f0):
    """Corrects f0 by how fast the low harmonics' phases drift."""
    for _ in range(2):
        a, k = harmonics(y, f0, 8)[0], np.arange(1, 9)
        drift = np.angle(a[1:] * a[:-1].conj()) / (2 * np.pi * HOP / RATE) / k
        weight = np.abs(a[1:] * a[:-1]) * k**2
        step = np.clip((drift * weight).sum(1) / (weight.sum(1) + 1e-12), -3, 3)
        f0 = f0 + np.convolve(np.pad(step, 1, "edge"), [0.25, 0.5, 0.25], "same")[1:]
    return f0


def band_power(x, n):
    """Power of x in each noise band, in every frame."""
    pad, w, f = np.pad(x, 1024), np.hanning(1024), np.fft.rfftfreq(1024, 1 / RATE)
    out = np.zeros((n, len(EDGES) - 1))
    for i in range(n):
        spec = np.abs(np.fft.rfft(pad[512 + i * HOP:][:1024] * w)) ** 2 / (w**2).sum() / 512
        for b, (lo, hi) in enumerate(zip(EDGES[:-1], EDGES[1:])):
            inside = (f >= lo) & (f < hi)
            out[i, b] = spec[inside].sum() if inside.any() else spec[np.argmin(abs(f - np.sqrt(lo * hi)))] * (hi - lo) * 1024 / RATE
    return out


def smooth(p, n):
    w = np.hanning(n + 2)[1:-1]
    pad = np.pad(p, ((n // 2, n // 2),) + ((0, 0),) * (p.ndim - 1), mode="edge")
    return np.apply_along_axis(lambda v: np.convolve(v, w / w.sum(), "valid"), 0, pad)


def analyse(path):
    """Every usable note of one recorded scale, as frames in dB under its loudness."""
    _, _, _, string, span, _ = path.name.split(".")
    ends = [midi_of(n) for n in re.findall(r"[A-G]b?\d", span)]
    x, rate = sf.read(path)
    x = sosfiltfilt(RUMBLE, resample_poly(x.mean(1) if x.ndim > 1 else x, RATE, rate))
    notes = []
    for a, b in cut(x):
        y = x[a:b]
        f0, sure = track(y, rough_pitch(y, ends[0] - 1.5, ends[-1] + 1.6))
        if f0 is None:
            continue
        f0 = refine(y, f0)
        level, total = harmonics(y, f0)
        if (y**2).sum() < 16 * ((y - total) ** 2).sum():
            continue
        power, noise = np.abs(level) ** 2 / 2, band_power(y - total, len(f0))
        # Loudness is the level of the pitched part. The targets are averaged
        # over a tenth of a second: the module adds the flutter itself.
        loud = 10 * np.log10(smooth(power.sum(1), 21) + 1e-12)
        now = 10 * np.log10(smooth(power.sum(1), 5) + 1e-9)
        middle = np.median(f0)
        ok = (now > now.max() - 30) & (sure > 0.8) & (abs(np.log2(f0 / middle)) < 0.06)
        if ok.sum() < 100:
            continue
        string_no, midi = "CGDA".index(string[3]), round(69 + 12 * np.log2(middle / 440))
        notes.append(dict(string=string_no, held=held_out(string_no, midi), f0=f0[ok], loud=(loud[ok] - QUIET) / (LOUD - QUIET),
                          harm=np.maximum(10 * np.log10(smooth(power, 21)[ok] + 1e-12) - loud[ok, None], -75),
                          noise=np.maximum(10 * np.log10(smooth(noise, 21)[ok] + 1e-12) - loud[ok, None], -85)))
    return notes


# The net. src/dsp/modules/cello.cpp evaluates the same thing.
def lookup(t, u):
    i = jnp.floor(u).astype(int)
    w = (u - i)[:, None]
    return t[i] * (1 - w) + t[i + 1] * w


def layer(p, name, x):
    h = jax.nn.soft_sign(x @ p[name + "w0"] + p[name + "b0"])
    return h @ p[name + "w1"] + p[name + "b1"]


def frame(p, string, f0, loud):
    """dB of each harmonic and each noise band under the pitched part's level."""
    n = jnp.arange(1.0, HARM + 1)
    x = jnp.concatenate([p["embed"][string], jnp.array([jnp.log2(f0 / hertz(jnp.array(OPEN))[string]) - 0.6, jnp.log2(f0) - 7.6,
                                                        1.5 * (2 * jnp.clip(loud, -0.1, 1.05) - 1)])])
    mix, u = layer(p, "", x), jnp.clip((jnp.log(n * f0) - LOG_LO) / (LOG_HI - LOG_LO), 0, 1)
    body, order = lookup(p["body"], u * (BODY - 1.001)), lookup(p["order"], jnp.log(n) / np.log(HARM) * (ORDER - 1.001))
    db = -30 + 10 * (body[:, 0] + order[:, 0] + lookup(p["fine"][:, None], u * (FINE - 1.001))[:, 0])
    db += 30 * (body[:, 1:] @ mix[:MIX] + order[:, 1:] @ mix[MIX:])
    db = jnp.where(n * f0 < 16000, db, -200.0)
    return db - 10 * jnp.log10((10 ** (db / 10)).sum() + 1e-20), 10 * layer(p, "noise_", x)


def start():
    rng = np.random.default_rng(0)
    normal = lambda *shape: jnp.array(rng.normal(size=shape), jnp.float32)  # noqa: E731
    return dict(embed=0.3 * normal(4, 3), w0=normal(6, HIDDEN) / 6**0.5, b0=jnp.zeros(HIDDEN), w1=0.1 * normal(HIDDEN, 2 * MIX) / HIDDEN**0.5,
                b1=jnp.zeros(2 * MIX), body=0.1 * normal(BODY, MIX + 1), fine=jnp.zeros(FINE), order=0.1 * normal(ORDER, MIX + 1),
                noise_w0=normal(6, NOISE_HIDDEN) / 6**0.5, noise_b0=jnp.zeros(NOISE_HIDDEN),
                noise_w1=0.1 * normal(NOISE_HIDDEN, 20) / NOISE_HIDDEN**0.5, noise_b1=jnp.full(20, -4.5))


def train(notes, steps=2000, batch=48, each=6):
    first = np.cumsum([0] + [len(n["f0"]) for n in notes])[:-1]
    size = jnp.array([len(n["f0"]) for n in notes])
    f0, loud, harm, noise = (jnp.array(np.concatenate([n[k] for n in notes]), jnp.float32) for k in ("f0", "loud", "harm", "noise"))
    string, first = jnp.array([n["string"] for n in notes]), jnp.array(first)

    def miss(p, s, i):
        db, hiss = frame(p, s, f0[i], loud[i])
        real, f = harm[i], jnp.arange(1.0, HARM + 1) * f0[i]
        weight = jnp.clip((real - real.max() + 60) / 40, 0, 1) * (f < 12000)
        close = ((jnp.sqrt((jnp.maximum(db, -75) - real) ** 2 + 1) - 1) * weight).sum() / weight.sum()
        # Harmonics too faint to weigh must still not come out loud.
        over = (jnp.maximum(db - jnp.maximum(real, -70), 0) * (1 - weight) * (f < 16000)).mean()
        return close + 0.3 * over + 0.3 * (jnp.sqrt((hiss - noise[i]) ** 2 + 1) - 1).mean()

    def loss(p, key):
        a, b = jax.random.split(key)
        n = jax.random.randint(a, (batch,), 0, len(notes))
        i = (first[n][:, None] + (jax.random.uniform(b, (batch, each)) * size[n][:, None]).astype(int)).ravel()
        rough = sum((jnp.diff(p[k], 2, axis=0) ** 2).sum() for k in ("body", "order"))
        fine = 0.005 * (jnp.diff(p["fine"], 2) ** 2).sum() + 8e-5 * (p["fine"] ** 2).sum()
        decay = 1e-4 * sum((p[k] ** 2).sum() for k in ("w0", "w1", "noise_w0", "noise_w1"))
        return jax.vmap(partial(miss, p))(jnp.repeat(string[n], each), i).mean() + 0.004 * rough + fine + decay

    opt = optax.chain(optax.clip_by_global_norm(1.0), optax.adam(optax.cosine_decay_schedule(5e-3, steps)))
    p = start()

    @jax.jit
    def run(p, state, keys):
        def step(carry, key):
            p, state = carry
            updates, state = opt.update(jax.grad(loss)(p, key), state)
            return (optax.apply_updates(p, updates), state), 0
        return jax.lax.scan(step, (p, state), keys)[0]
    return jax.tree.map(np.array, run(p, opt.init(p), jax.random.split(jax.random.PRNGKey(0), steps))[0])


def score(p, notes):
    """Mean miss per audible harmonic and noise band, dB, on each note's average spectrum."""
    guess = jax.jit(jax.vmap(partial(frame, jax.tree.map(jnp.asarray, p)), (None, 0, 0)))
    mean = lambda db: 10 * np.log10((10 ** (np.asarray(db) / 10)).mean(0))  # noqa: E731
    misses = []
    for n in notes:
        pick = np.linspace(0, len(n["f0"]) - 1, 50).astype(int)
        db, hiss = guess(n["string"], n["f0"][pick], n["loud"][pick])
        real = mean(n["harm"][pick])
        weight = np.clip((real - real.max() + 60) / 40, 0, 1) * (np.arange(1, HARM + 1) * np.median(n["f0"]) < 12000)
        misses.append([(abs(np.maximum(mean(db), -75) - real) * weight).sum() / weight.sum(), abs(mean(hiss) - mean(n["noise"][pick])).mean()])
    return np.mean(misses, 0).round(2)


def write(p, path):
    lines = ["// Written by tools/train_cello.py from the University of Iowa's recordings.", "constexpr CelloNet kNet = {"]
    for name, values in ((k, p[k]) for k in ("embed", "w0", "b0", "w1", "b1", "body", "fine", "order", "noise_w0", "noise_b0", "noise_w1", "noise_b1")):
        text = [f"{v:.4g}" for v in np.ravel(values)]
        text = [t + ("f" if "." in t or "e" in t else ".f") for t in text]
        rows = [", ".join(text[i:i + 12]) for i in range(0, len(text), 12)]
        lines.append(f"    // {name}\n    {{" + ",\n     ".join(rows) + "},")
    path.write_text("\n".join(lines) + "\n};\n")


def main():
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("dir", type=Path)
    args.add_argument("--fetch", action="store_true")
    args = args.parse_args()
    if args.fetch:
        fetch(args.dir)
    with ProcessPoolExecutor() as pool:
        notes = [n for some in pool.map(analyse, sorted(args.dir.glob("*.arco.*.aiff"))) for n in some]
    kept, held = [n for n in notes if not n["held"]], [n for n in notes if n["held"]]
    p = train(kept)
    print(f"{len(kept)} notes trained, {len(held)} held out; {sum(v.size for v in p.values())} weights")
    print("miss in dB (harmonics, noise): trained", score(p, kept), "held out", score(p, held))
    write(p, Path(__file__).resolve().parent.parent / "src/dsp/cello.inc")


if __name__ == "__main__":
    main()

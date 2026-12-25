#!/usr/bin/env python3
"""Trains the `drum` module's networks and writes src/dsp/drum_<kind>.inc.

    pip install numpy scipy soundfile "jax[cpu]" optax
    tools/train_drum.py DIR --fetch       # three drum libraries, about 1.8 GB
    tools/train_drum.py DIR kick snare    # only these

DIR holds the recordings; --fetch clones them first. A minute or two a drum on
one core. Every fifth hit of each stroke, in order of loudness, is held out of
training. The stages:

  load    one array per hit, lined up on its onset, with its loudness, how far
          the hat was open and which stroke it was
  tones   drums: a few modes shared by every hit, found by variable projection,
          with the pitch drop of a tight skin. Metal: the strongest steady lines
  bands   what the tones leave, as 32 bands with two decays and a rise each,
          and a small net from (loudness, openness, stroke) to their levels
  takes   the first milliseconds of a few real hits, less the modes
"""
import argparse
import os
import re
import subprocess
from pathlib import Path

os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")
import jax
import jax.numpy as jnp
import numpy as np
import optax
import soundfile as sf
from scipy.signal import resample_poly
from scipy.special import digamma

HUB = "https://github.com/sfzinstruments/"
LIBS = {"muldjord": "DrumGizmo.MuldjordKit", "drs": "DrumGizmo.DRSKit", "rusty": "karoryfer.big-rusty-drums"}
MK, DRS, RUSTY = "muldjord/DrumGizmo/MuldjordKit/Samples/", "drs/DrumGizmo/DRSKit/Samples/", "rusty/Samples/"
RATE, BANDS, HIDDEN, PRE = 48000, 32, 24, 24
RISE = 3e-4  # s, how fast a hit's energy enters a mode; drum.cpp has it too


class Kind:
    """Where a drum's hits are and how its voice is made up. `hits` lists
    (openness 0..1, stroke, glob). `mics` are heard with the close one, each as
    (name, loudness against it in dB, sign or 0 for whichever adds up). `eq` is
    the mix engineer's part, {Hz: dB} or one for each stroke. Both matter: a
    close mic alone sounds thin and boxy."""
    def __init__(self, hits, mics=(), eq=None, modes=0, lines=0, takes=12, ms=21, seconds=2.0, loops=1.0, spread=0.0, glide=False, swap=0.7):
        self.mics, self.eq = mics, eq
        self.hits, self.modes, self.lines, self.takes, self.ms = hits, modes, lines, takes, ms
        self.seconds, self.loops, self.spread, self.glide, self.swap = seconds, loops, spread, glide, swap


HAT = RUSTY + "hihat_14/"
KINDS = {
    "kick": Kind([(0, 0, DRS + "Kdrum_with_contact/*-Kdrum_front.flac")], mics=[("Kdrum_back", 0, 0)],
                 eq={50: -1, 75: 2, 110: 1, 170: -7, 350: -9, 600: -7, 1200: -3, 3500: 5, 7000: 5, 11000: 1}, modes=12, ms=21, takes=10, seconds=1.2, spread=6.0, glide=True),
    "snare": Kind([(0, 0, MK + "Snare/*-Snare-Snare_top.flac")], mics=[("Snare_bottom", -4, -1), ("OHL", -1, 1), ("AmbL", -2, 1)],
                  eq={60: 0, 120: 3, 180: 3, 215: -5, 260: -7, 330: 1, 480: -1, 1000: 2, 3000: 4, 6000: 5, 11000: 5}, modes=20, seconds=1.2, spread=6.0),
    "tom": Kind([(0, 0, DRS + "Tom1/*-Tom1-Tom1.flac")], mics=[("OHL", -2, 0), ("AmbL", -4, 0)],
                eq={60: 0, 120: 1, 170: -4, 350: -1, 700: 5, 1500: 6, 4000: 6, 9000: 5}, modes=16, spread=9.0, glide=True),
    "floor": Kind([(0, 0, DRS + "Tom3/*-Tom3-Tom3.flac")], mics=[("OHL", -2, 0), ("AmbL", -4, 0)],
                  eq={50: -2, 85: 3, 170: -5, 350: -1, 700: 4, 1500: 5, 4000: 6, 9000: 6}, modes=16, seconds=2.5, spread=6.0, glide=True),
    "hat": Kind([(i / 5, 0, HAT + f"{a}/oh/*.flac") for i, a in enumerate(("tc", "cl", "lc", "qo", "ho", "open"))] +
                [(0.2, 1, HAT + "chik/oh/*.flac")], eq={150: -14, 300: -8, 600: -3, 1200: -1, 3000: 0, 12000: 2}, lines=128, takes=18, ms=11, seconds=3.0, loops=0.1, spread=11.0),
    "ride": Kind([(0, 0, RUSTY + "ride_22/rd/oh/*.flac"), (0, 1, RUSTY + "ride_22/bl/oh/*.flac")],
                 eq=[{150: -12, 300: -7, 500: -7, 900: -4, 2000: 0, 12000: 2}, {150: -12, 300: -4, 500: 0, 12000: 0}], lines=192, takes=14, ms=11, seconds=5.0, loops=0.04, swap=0.5),
    "crash": Kind([(0, 0, RUSTY + "crash_17/cr/oh/*.flac")],
                  eq={150: -14, 300: -8, 480: -9, 900: -3, 2000: 0, 12000: 2}, lines=128, takes=10, ms=11, seconds=5.0, loops=0.4, spread=12.0, swap=0.5),
}


def fetch(raw):
    raw.mkdir(parents=True, exist_ok=True)
    for name, repo in LIBS.items():
        git = ["git", "-C", str(raw / name)]
        subprocess.run(["git", "clone", "--depth", "1", "--no-checkout", HUB + repo, str(raw / name)], check=True)
        # Their .gitattributes may call every file text, which corrupts audio.
        (raw / name / ".git/info").mkdir(exist_ok=True)
        (raw / name / ".git/info/attributes").write_text("* -text\n")
        subprocess.run([*git, "checkout", "HEAD", "--", "."], check=True)


def read(path):
    x, rate = sf.read(path, always_2d=True)
    x = x[:, (x ** 2).sum(0).argmax()]
    g = np.gcd(rate, RATE)
    return x if rate == RATE else resample_poly(x, RATE // g, rate // g)


def beside(path, mic):
    return read(re.sub(r"-[^-]*\.flac$", f"-{mic}.flac", str(path)))


def lags(kind, paths):
    """Per mic: how many samples late it hears the drum, and the gain that sets
    its loudness. One pair for all hits, from the loudest ones."""
    close = sorted((read(p)[:RATE] for p in paths), key=lambda x: -(x ** 2).sum())[:6]
    order = sorted(paths, key=lambda p: -(read(p)[:RATE] ** 2).sum())[:6]
    found = []
    for mic, db, sign in kind.mics:
        reach, tally, loud = int((0.014 if mic[:2] in ("OH", "Am") else 0.0025) * RATE), 0, []
        for x, path in zip(close, order):
            y = beside(path, mic)[:RATE]
            both = np.fft.irfft(np.fft.rfft(y, 4 * RATE) * np.conj(np.fft.rfft(x, 4 * RATE)))
            both = np.r_[both[-reach:], both[:reach]]
            tally = tally + both / np.abs(both).max()
            loud.append(np.sqrt((x ** 2).sum() / (y ** 2).sum()))
        best = np.argmax(np.abs(tally) if sign == 0 else sign * tally)
        found.append((best - reach, np.sign(tally[best]) * np.median(loud) * 10 ** (db / 20)))
        print(f"  {mic}: {(best - reach) / RATE * 1e3:+.1f} ms, gain {found[-1][1]:+.2f}")
    return found


def shape(x, eq):
    """A smooth equaliser with no pre-ringing (minimum phase)."""
    size = 8192
    f = np.fft.rfftfreq(size, 1 / RATE)
    want = np.interp(np.log(np.maximum(f, 20)), np.log(list(eq)), list(eq.values())) * np.log(10) / 20
    fold = np.fft.irfft(want)
    fold[1:size // 2] *= 2
    fold[size // 2 + 1:] = 0
    taps = np.fft.irfft(np.exp(np.fft.rfft(fold)))
    return np.fft.irfft(np.fft.rfft(x, len(x) + size) * np.fft.rfft(taps, len(x) + size))[:len(x)]


def load(kind, raw):
    """Every hit, cut PRE samples before its onset; the loudest sits at 0 dB."""
    hits = []
    n = int(kind.seconds * RATE)
    for opened, stroke, pattern in kind.hits:
        paths = sorted(raw.glob(pattern))
        late = lags(kind, paths) if kind.mics else []
        for path in paths:
            x = read(path)
            for (mic, *_), (lag, gain) in zip(kind.mics, late):
                y = beside(path, mic)
                y = np.r_[np.zeros(max(0, -lag)), y[max(0, lag):], np.zeros(len(x))][:len(x)]
                x = x + gain * y
            if kind.eq:
                x = shape(x, kind.eq[stroke] if isinstance(kind.eq, list) else kind.eq)
            at = np.argmax(np.abs(x) > 0.04 * np.abs(x).max()) - PRE
            x = np.r_[np.zeros(max(0, -at)), x[max(0, at):]][:n]
            hits.append(dict(x=np.r_[x, np.zeros(n - len(x))], open=opened, stroke=stroke, name=path.name))
    for h in hits:
        h["db"] = 10 * np.log10((h["x"][:int(0.3 * RATE)] ** 2).sum() + 1e-20)
    top = max(h["db"] for h in hits)
    level = 0.7 / np.median(sorted(np.abs(h["x"]).max() for h in hits)[-4:])
    for h in hits:
        h["x"], h["db"] = h["x"] * level, h["db"] - top
    cells = {}
    for h in sorted(hits, key=lambda h: h["db"]):
        cell = cells.setdefault((h["open"], h["stroke"]), [])
        h["held"] = len(cell) % 5 == 2
        cell.append(h)
    return hits


def adam(loss, p, rate, steps):
    opt = optax.adam(optax.cosine_decay_schedule(rate, steps))
    state = opt.init(p)

    @jax.jit
    def step(p, state):
        value, grads = jax.value_and_grad(loss)(p)
        updates, state = opt.update(grads, state)
        return optax.apply_updates(p, updates), state, value
    for _ in range(steps):
        p, state, value = step(p, state)
    return jax.tree.map(np.array, p), float(value)


# ---- tones of a drum: modes every hit shares

def mode_basis(p, db, t):
    """Unit cosines and sines of every mode at times t, for one loudness."""
    drop = jnp.exp(p["drop"][0] + p["drop"][1] * db / 10)
    last = jnp.exp(p["last"])
    warped = t + drop * last * (1 - jnp.exp(-t / last))
    a = jnp.exp(-t[:, None] * jnp.exp(p["fall"])) * (1 - jnp.exp(-t[:, None] / RISE))
    w = 2 * jnp.pi * warped[:, None] * jnp.exp(p["hz"])
    return jnp.c_[a * jnp.cos(w), a * jnp.sin(w)]


def solve(basis, y):
    gram = basis.T @ basis
    gram += 3e-3 * jnp.trace(gram) / len(gram) * jnp.eye(len(gram))
    return jnp.linalg.solve(gram, basis.T @ y)


def find_modes(hits, count, glide):
    down, rate = 8, RATE // 8
    y = np.array([resample_poly(h["x"][PRE:PRE + int(0.8 * RATE)], 1, down) for h in hits])
    db = np.array([h["db"] for h in hits])
    unit = y / np.sqrt((y ** 2).sum(1, keepdims=True))
    size = 1 << 16
    spec = np.mean([np.log(np.abs(np.fft.rfft(u[int(0.01 * rate):] * np.hanning(2 * len(u))[len(u) + int(0.01 * rate):], size)) ** 2 + 1e-6) for u in unit], 0)
    f = np.fft.rfftfreq(size, 1 / rate)
    peak = np.nonzero((spec[1:-1] > spec[:-2]) & (spec[1:-1] > spec[2:]) & (f[1:-1] > 35) & (f[1:-1] < 2400))[0] + 1
    found = []
    for i in sorted(peak, key=lambda i: -spec[i]):
        if len(found) < count and all(abs(f[i] - g) > max(9, 0.08 * g) for g in found):
            found.append(f[i])
    p = dict(hz=jnp.log(jnp.array(sorted(found))), fall=jnp.full(len(found), np.log(12.0)),
             drop=jnp.array([-3.0 if glide else -20.0, 0.7]), last=jnp.array(np.log(0.04)))
    t, unit = jnp.arange(unit.shape[1]) / rate, jnp.array(unit)
    late = jnp.minimum(jnp.exp(t / 0.12), 12.0)[:, None]  # the ringing counts too, though it is quiet

    def missed(p, u, d):
        b, u = mode_basis(p, d, t) * late, u * late[:, 0]
        return ((u - b @ solve(b, u)) ** 2).sum() / (u ** 2).sum()

    def loss(p):
        if not glide:
            p = dict(p, drop=jax.lax.stop_gradient(p["drop"]))
        # Long decays only where the sound earns them; none past 1.5 s.
        return jax.vmap(lambda u, d: missed(p, u, d))(unit[:24], jnp.array(db)[:24]).mean() + 1e-3 * jax.nn.relu(0.7 - p["fall"]).sum() * 10
    p, left = adam(loss, p, 0.012, 350)
    held = np.array([h["held"] for h in hits])
    missing = np.array([float(missed(p, jnp.array(u), d)) for u, d in zip(unit, db)])
    print(f"  modes explain {1 - missing[~held].mean():.0%} of the ringing below 3 kHz, drop {np.exp(p['drop'][0]):.3f} for {np.exp(p['last']) * 1e3:.0f} ms, "
          f"at {np.exp(p['hz'])[:8].round(1)} Hz falling {np.exp(p['fall'])[:8].round(1)}/s")
    # Slide each hit so that its strongest modes agree with the others in phase.
    hz, slides = np.exp(p["hz"]), np.arange(-0.0015, 0.0015, 1 / RATE)
    kick = np.array([solve(mode_basis(p, d, t) * late, jnp.array(u) * late[:, 0]) for u, d in zip(y, db)])
    kick = kick[:, :len(hz)] - 1j * kick[:, len(hz):]
    share = np.abs(kick) / np.abs(kick).sum(1, keepdims=True)
    spin, phase = kick / np.abs(kick), np.angle(kick[np.argmax(db)])
    for _ in range(20):
        match = ((share * spin)[:, None] * np.exp(-1j * (phase + slides[:, None] * 2 * np.pi * hz))).sum(2).real
        slide = slides[match.argmax(1)]
        phase = np.angle((share * spin * np.exp(-2j * np.pi * hz * slide[:, None])).sum(0))
    for h, k, s in zip(hits, kick, slide):
        at = int(round(s * RATE))  # positive: this hit came early
        h["x"] = np.r_[np.zeros(max(0, at)), h["x"]][max(0, -at):][:len(h["x"])]
        h["x"] = np.r_[h["x"], np.zeros(max(0, -at))]
        # Level along the shared phase, so what is out of step counts for less.
        h["modes"] = 20 * np.log10(np.abs(k) + 1e-7)
    return dict(p, phase=phase)


def play_modes(p, levels, db, n):
    t = jnp.arange(n) / RATE
    b = mode_basis(p, db, t)
    a = 10 ** (levels / 20)
    return np.array(b @ jnp.r_[a * jnp.cos(p["phase"]), -a * jnp.sin(p["phase"])])


# ---- tones of metal: its strongest steady lines

def edges():
    e = lambda f: 21.4 * np.log10(1 + 0.00437 * f)  # noqa: E731
    return (10 ** (np.linspace(e(50.0), e(18000.0), BANDS + 1) / 21.4) - 1) / 0.00437


def find_lines(hits, count, power):
    """Peaks of the mean spectrum of the ringing: at least a few in every band,
    then the strongest. Returns Hz, band and share of the band's power."""
    size = 1 << 15
    spec = 0
    for h in hits:
        if h["open"] < 0.5 and any(g["open"] > 0.5 for g in hits) or h["held"] or h["db"] < -14:
            continue
        for at in (0.06, 0.25, 0.5):
            s = np.abs(np.fft.rfft(h["x"][int(at * RATE):][:16384] * np.hanning(16384), size)) ** 2
            f = np.fft.rfftfreq(size, 1 / RATE)
            band = np.searchsorted(edges(), f) - 1
            total = np.bincount(np.clip(band, 0, BANDS), s, BANDS + 1)
            spec = spec + s / total[np.clip(band, 0, BANDS)]
    peak = np.nonzero((spec[1:-1] >= spec[:-2]) & (spec[1:-1] > spec[2:]))[0] + 1
    peak = peak[(band[peak] >= 0) & (band[peak] < BANDS)]
    ranked = peak[np.argsort(-spec[peak])]
    chosen = [i for b in range(BANDS) for i in ranked[band[ranked] == b][:max(2, count // 40)]]
    chosen += [i for i in ranked if i not in set(chosen)][:max(0, count - len(chosen))]
    chosen = np.sort(chosen)[:count]
    # By turns, from the strongest down, a band's lines ring with its slow part
    # and with its quick one, which for metal is the louder and far from short.
    part = band[chosen].copy()
    for b in range(BANDS):
        part[np.nonzero(part == b)[0][np.argsort(-spec[chosen][part == b])][1::2]] += BANDS
    share = spec[chosen] ** power
    share /= np.bincount(part, share, 2 * BANDS)[part]
    rng = np.random.default_rng(1)
    return dict(hz=np.log(f[chosen]), band=part, share=share, long=np.exp(0.2 * rng.standard_normal(count)))


# ---- the noise bands, and the net that sets them

WIN = 1024
AT = np.unique(np.geomspace(1, 240000 // 240, 42).astype(int)) * 240  # frame centres, samples
QUAD = ((np.arange(7) + 0.5) / 7 - 0.5) * WIN / RATE
QUADW = np.hanning(9)[1:-1] ** 2 / (np.hanning(9)[1:-1] ** 2).sum()


def band_power(x, at=AT):
    """Power in every band in a window centred on each of `at`, after the onset."""
    window = np.hanning(WIN)
    window /= np.sqrt((window ** 2).sum() * WIN / 2)
    pad = np.r_[np.zeros(WIN // 2 - PRE), x, np.zeros(WIN)]
    at = at[at + WIN < len(x)]
    s = np.abs(np.fft.rfft(np.stack([pad[a:][:WIN] for a in at]) * window, axis=1)) ** 2
    ed, w = edges(), RATE / WIN
    f = np.arange(WIN // 2 + 1) * w
    share = np.clip(np.minimum(f + w / 2, ed[1:, None]) - np.maximum(f - w / 2, ed[:-1, None]), 0, None) / w
    return s @ share.T


def shyness(kind, lines):
    """How far a band's level in dB falls below its power, on average over
    windows: a steady sound's would not, a few beating tones' does."""
    ed, freedom = edges(), 2 * np.maximum(1, np.diff(edges()) * WIN / RATE * 0.5)
    even = 10 / np.log(10) * (digamma(freedom / 2) - np.log(freedom / 2))
    if lines is None:
        return even
    rng, f, reads = np.random.default_rng(2), np.fft.rfftfreq(8192, 1 / RATE), []
    band = np.searchsorted(ed, f) - 1
    t = np.arange(WIN * 4) / RATE
    for _ in range(24):
        a = 10 ** (kind.spread * 2 * (rng.random((3, len(f))).sum(0) - 1.5) / 20) * np.exp(2j * np.pi * rng.random(len(f)))
        a[(band < 0) | (band >= BANDS)] = 0
        a /= np.sqrt(np.bincount(np.clip(band, 0, BANDS), np.abs(a) ** 2 / 2, BANDS + 1)[np.clip(band, 0, BANDS)] + 1e-30)
        noise = np.fft.irfft(a, 8192)[:len(t)] * 4096
        luck = -np.log(1 - 0.95 * rng.random(len(lines["hz"]))) / 0.842
        tones = np.sqrt(lines["share"] * luck) @ np.cos(2 * np.pi * (np.exp(lines["hz"])[:, None] * t + rng.random(len(lines["hz"]))[:, None]))
        x = np.sqrt(kind.loops) * noise + np.sqrt(1 - kind.loops) * tones
        reads.append(band_power(np.r_[np.zeros(PRE), x], np.arange(1, 4) * WIN - PRE))
    return 10 * np.log10(np.array(reads) + 1e-6).mean((0, 1))


def features(db, opened, stroke, anchors, strokes):
    row = np.zeros(1 + anchors + strokes)
    row[0] = db / 10 + 1
    u = opened * (anchors - 1)
    i = min(int(u + 1e-6), max(0, anchors - 2))
    row[1 + i] = 1 - (u - i)
    if anchors > 1:
        row[2 + i] = u - i
    row[1 + anchors + stroke] = 1
    return row


def net(q, x):
    return jax.nn.soft_sign(x @ q["w0"] + q["b0"]) @ q["w1"] + q["b1"]


def powers(level, table, t):
    """Band power at times t: a quick part and a slow one that may swell."""
    quick, slow, swell = jnp.exp(table)
    a = 10 ** (level / 10)
    return a[:BANDS] * jnp.exp(-2 * t / quick) + a[BANDS:] * (1 - jnp.exp(-t / swell)) ** 2 * jnp.exp(-2 * t / slow)


def train_bands(kind, hits, modes, lines):
    anchors, strokes = len({h["open"] for h in hits if h["stroke"] == 0}), len({h["stroke"] for h in hits})
    x = np.array([features(h["db"], h["open"], h["stroke"], anchors, strokes) for h in hits])
    power = np.array([band_power(h["rest"]) for h in hits])
    t = AT[:power.shape[1]] / RATE
    peak = power.max((1, 2), keepdims=True)
    shy = shyness(kind, lines)
    tail = np.median(np.sort(power, 1)[:, :6], 1)  # the recording's own noise
    truth = 10 * np.log10(power + 1e-9 * peak + 1e-14)
    held = np.array([h["held"] for h in hits])
    loud = np.clip((power / peak * 1e5) ** 0.25, 0.03, 1) * (power > 1.6 * tail[:, None]) + 0.02
    loud *= (t > kind.ms * 0.5e-3)[None, :, None]
    m = 0 if modes is None else len(modes["hz"])
    longest = 0.5 if m else 6.0  # s; a drum's modes ring longer than this, its noise only if the room hisses
    levels = np.array([h["modes"] for h in hits]) if m else np.zeros((len(hits), 0))
    start = np.r_[truth[~held].max(1).mean(0), truth[~held].max(1).mean(0) - 8]
    k = jax.random.split(jax.random.PRNGKey(0), 2)
    # Decays belong to the body, and so to the openness, never to the hit.
    q = dict(w0=jax.random.normal(k[0], (x.shape[1], HIDDEN)) * 0.5, b0=jnp.zeros(HIDDEN), w1=jax.random.normal(k[1], (HIDDEN, 2 * BANDS + m)) * 0.05,
             b1=jnp.zeros(2 * BANDS + m), table=jnp.tile(jnp.log(jnp.array([0.02, 0.2, 0.002]))[None, :, None], (anchors, 1, BANDS)))
    base = jnp.array(np.r_[start, levels[~held].mean(0)])
    data = [jnp.array(a[~held]) for a in (x, truth, loud, tail, levels)]
    rows = lambda q, x: jnp.tensordot(x[1:1 + anchors], q["table"], 1)  # noqa: E731

    def guess(q, x, tail):
        out = base + 10 * net(q, x)
        s = jnp.array(t)[:, None] + QUAD
        p = jax.vmap(lambda s: (jax.vmap(lambda s: powers(out[:2 * BANDS], jnp.clip(rows(q, x), np.log(5e-4), np.log(longest)), jnp.maximum(s, 0)) * (s > 0))(s) * QUADW[:, None]).sum(0))(s)
        return 10 * jnp.log10(p + tail + 1e-14) + shy, out[2 * BANDS:]

    def miss(q, x, y, w, tail, lev):
        g, l = guess(q, x, tail)
        e = g - y
        fit = ((jnp.sqrt(e ** 2 + 1) - 1) * w).sum() / w.sum()
        near = 10 ** ((lev - lev.max(initial=-200)) / 40) + 0.05 if m else 0
        return fit + (((jnp.sqrt((l - lev) ** 2 + 1) - 1) * near).sum() / near.sum() if m else 0)

    def loss(q):
        fit = jax.vmap(lambda *d: miss(q, *d))(*data).mean()
        rough = (jnp.diff(q["table"], 2, axis=2) ** 2).sum() / anchors + (jnp.diff(q["table"], axis=0) ** 2).sum() * 0.1
        return fit + 0.02 * rough + 1e-3 * ((q["w0"] ** 2).sum() + 10 * (q["w1"] ** 2).mean()) + 0.02 * (jnp.diff(net(q, data[0])[:, :2 * BANDS], 2, axis=1) ** 2).mean()
    q, value = adam(loss, q, 0.01, 1500)
    full = [jnp.array(a) for a in (x, truth, loud, tail, levels)]
    off = np.array(jax.vmap(lambda x, y, w, tl, l: (jnp.abs(guess(q, x, tl)[0] - y) * w).sum() / w.sum())(*full))
    print(f"  bands: {off[~held].mean():.2f} dB off trained, {off[held].mean():.2f} dB held out")
    predicted = np.array(base + 10 * net(q, jnp.array(x)))
    if m:
        gap = np.abs(predicted[:, 2 * BANDS:] - levels)
        near = 10 ** ((levels - levels.max(1, keepdims=True)) / 40)
        print(f"  mode levels: {(gap * near)[~held].sum() / near[~held].sum():.2f} dB off trained, {(gap * near)[held].sum() / near[held].sum():.2f} dB held out")
    return dict(q, b1=np.array(base) / 10 + q["b1"], table=np.clip(q["table"], np.log(5e-4), np.log(longest)), anchors=anchors, strokes=strokes), predicted


# ---- the attacks

def pick_takes(kind, hits, modes, predicted):
    """A spread of loudness from every stroke, each less the modes the module
    will play beside it, so that the two add up to the recording."""
    n = int(kind.ms * RATE / 1000)
    fade = np.r_[np.ones(n - n // 4), np.cos(np.linspace(0, np.pi / 2, n // 4)) ** 2]
    cells = {}
    for h, out in zip(hits, predicted):
        if not h["held"]:
            cells.setdefault((h["stroke"], h["open"]), []).append((h, out))
    each = max(2, kind.takes // len(cells))
    takes = []
    for (stroke, opened), cell in cells.items():
        cell.sort(key=lambda c: c[0]["db"])
        for i in np.unique(np.linspace(0, len(cell) - 1, each).round().astype(int)):
            h, out = cell[i]
            x = h["x"][:n].copy()
            if modes is not None:
                x[PRE:] -= play_modes(modes, out[2 * BANDS:], h["db"], n - PRE)
            takes.append(dict(x=x * fade, db=h["db"], open=opened, stroke=stroke))
    return takes


def number(v):
    s = f"{v:.4g}"
    return s + ("f" if "." in s or "e" in s else ".f")


def write(path, name, kind, tones, q, takes, floor_db):
    n = len(takes[0]["x"])
    for t in takes:  # differenced, so that eight bits are enough for the highs
        t["x"] = t["x"] - 0.9 * np.r_[0, t["x"][:-1]]
    scale = np.array([np.abs(t["x"]).max() for t in takes]) / 127
    shorts = [np.clip((t["x"] / s).round(), -127, 127).astype(int) for t, s in zip(takes, scale)]
    K = name.capitalize()
    lines = ["// Generated by tools/train_drum.py; do not edit. The `drum` module's",
             f"// {name}; docs/attribution.md names the recordings."]

    def table(what, values, kind_="float", form=number, per=14):
        v = np.asarray(values).ravel()
        lines.append(f"constexpr {kind_} k{K}{what}[] = {{")
        lines.extend("    " + ", ".join(map(form, v[i:i + per])) + "," for i in range(0, v.size, per))
        lines.append("};")
    drum = kind.modes > 0
    count = len(tones["hz"])
    table("Hz", np.exp(tones["hz"]))
    if drum:
        table("Fall", np.exp(tones["fall"]))
        table("Phase", tones["phase"])
    else:
        table("Fall", tones["long"])  # against its band's own
        table("Share", np.sqrt(tones["share"]))
        table("Band", tones["band"], "unsigned char", lambda v: str(int(v)), 24)
    table("W0", q["w0"].T)
    table("B0", q["b0"])
    table("W1", 10 * q["w1"].T)
    table("B1", 10 * q["b1"])
    table("Times", np.exp(q["table"]))
    table("TakeInfo", [[t["db"], t["open"], t["stroke"], s] for t, s in zip(takes, scale)], per=16)
    table("Takes", shorts, "signed char", str, 32)
    drop = np.exp(tones["drop"][0]) if drum and kind.glide else 0.0
    fields = [f"{count}, {q['anchors']}, {q['strokes']}, {len(takes)}, {n}", number(floor_db), number(kind.loops), number(kind.spread), number(kind.swap),
              number(drop), number(float(tones["drop"][1]) / 10 if drum else 0.0), number(float(np.exp(tones["last"])) if drum else 1.0),
              f"k{K}Hz, k{K}Fall", f"k{K}Phase, nullptr, nullptr" if drum else f"nullptr, k{K}Share, k{K}Band",
              f"k{K}W0, k{K}B0, k{K}W1, k{K}B1, k{K}Times, k{K}TakeInfo, k{K}Takes"]
    lines.append(f"constexpr DrumNet k{K}{{{', '.join(fields)}}};")
    Path(path).write_text("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dir", type=Path)
    ap.add_argument("kinds", nargs="*", default=list(KINDS))
    ap.add_argument("--fetch", action="store_true")
    ap.add_argument("--out", default="src/dsp")
    args = ap.parse_args()
    if args.fetch:
        fetch(args.dir)
    for name in args.kinds:
        kind = KINDS[name]
        hits = load(kind, args.dir)
        print(f"{name}: {len(hits)} hits over {-min(h['db'] for h in hits):.0f} dB, {sum(h['held'] for h in hits)} held out")
        if kind.modes:
            tones = modes = find_modes(hits, kind.modes, kind.glide)
            for h in hits:
                own = h["x"][PRE:]
                t = jnp.arange(len(own)) / RATE
                b = mode_basis(modes, h["db"], t)
                late = jnp.minimum(jnp.exp(t / 0.12), 12.0)[:, None]
                h["rest"] = np.r_[h["x"][:PRE], own - np.array(b @ solve(b * late, jnp.array(own) * late[:, 0]))]
        else:
            tones, modes = find_lines(hits, kind.lines, 0.7 if kind.lines < 128 else 0.5), None
            for h in hits:
                h["rest"] = h["x"]
        q, predicted = train_bands(kind, hits, modes, None if modes else tones)
        takes = pick_takes(kind, hits, modes, predicted)
        write(Path(args.out) / f"drum_{name}.inc", name, kind, tones, q, takes, min(h["db"] for h in hits))


if __name__ == "__main__":
    main()

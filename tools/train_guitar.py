#!/usr/bin/env python3
"""Trains the `guitar` module's networks and writes src/dsp/guitar_<strings>.inc,
or src/dsp/bass.inc for the `bass` module.

    pip install numpy scipy soundfile "jax[cpu]" optax
    tools/train_guitar.py nylon DIR --fetch   # University of Iowa, 790 MB
    tools/train_guitar.py steel DIR --fetch   # Meta Steel Guitar, 309 MB clone
    tools/train_guitar.py electric DIR --fetch  # Black And Green Guitars and Guitar-TECHS, 890 MB
    tools/train_guitar.py bass DIR --fetch    # Meta Electric Bass, 260 MB clone

DIR holds the recordings; --fetch gets them first. A few minutes on four cores
after that. Every sixth (string, fret) is held out of training and scored; the
held-out scores are the ones docs/attribution.md quotes. The stages:

  load     one array per note, with its string, pitch and dynamic
  analyse  pitch and stiffness per note, then the level of its partials over time
  residual the note minus its partials: the body's thump and the pluck's noise
  strings  a small net from (string, fret, partial, velocity) to each partial's
           level, two decays and beating, fitted to those levels in dB
  attack   shared body modes, then a net for their kicks and ten noise bands
  pluck    the bass's attack instead: where its partials start, and two thumps
"""
import argparse
import os
import re
import subprocess
import urllib.parse
from concurrent.futures import ProcessPoolExecutor
from functools import partial
from pathlib import Path
from typing import NamedTuple

os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")  # the pool below already fills the cores
import jax
import jax.numpy as jnp
import numpy as np
import optax
import soundfile as sf
from scipy.optimize import differential_evolution
from scipy.signal import butter, resample_poly, sosfiltfilt

SITE = "https://theremin.music.uiowa.edu/"
META = "https://github.com/facebookincubator/meta-open-sound"
GREEN = "https://github.com/sfzinstruments/karoryfer.black-and-green-guitars"
TECHS = "https://zenodo.org/records/14963133/files/"
RATE = 48000
STRINGS = ["sulE", "sulA", "sulD", "sulG", "sulB", "sul_E"]
VEL = {"pp": 0.25, "mf": 0.6, "ff": 1.0, "p": 0.25, "f": 1.0, "Vel01": 0.25, "Vel02": 0.6, "Vel03": 1.0}
HOP, TABLE, LOG_HI, HIDDEN, LATENT = 512, 160, np.log(16000.0), 32, 4


class Rig(NamedTuple):
    """What differs between the instruments; the defaults are the guitars'."""
    open: tuple = (40, 45, 50, 55, 59, 64)  # MIDI, lowest string first
    partials: int = 80
    win: int = 4096  # samples an analysis window spans
    frames: int = 300
    lo: float = 60.0  # Hz, where the learned curves start
    fit_to: int = 26  # partials that settle pitch and stiffness
    fit_span: tuple = (0.08, 1.6)  # seconds of the note they are read from
    fit_floor: float = 3e-4  # of the strongest partial; weaker sound counts for nothing
    fit_zero: bool = False  # score a missing partial as the floor, not as better than it
    open_reach: float = 12.0  # how far from 6e-5 an open string's stiffness is sought
    reach: float = 1.4  # how far a note's stiffness may stray from its string's
    rest_win: int = 2048  # samples, for taking the partials out
    gain: float = 0.0  # 0 levels every note; else one gain for all
    range_db: float = 75.0  # below a note's peak nothing counts
    conds: tuple = ("mute",)  # each a learned bias on the first hidden layers
    pickup: bool = False  # a second comb, for where a pickup hears the string
    places: int = 0  # learned curves over frequency that the net reads as inputs
    loud: tuple = (1e3, 0.35)  # a partial's weight: (gain * its share of the peak) ** power, at most 1
    steps: int = 1800
    # How far a pluck's partials stray from starting in step, where that is less
    # than all the way: set so that the recorded plucks' crest factor comes out.
    stray: float = 0.0
    solid: bool = False  # no box: `train_pluck` explains the attack, not `train_attack`


class Note(NamedTuple):
    string: int
    midi: int
    vel: float
    x: np.ndarray
    like: np.ndarray = None  # what sets the pitch and the level, if not x
    other: int = 0  # the recordings it is from: 0 is the one whose tone is kept
    conds: dict = {}  # how far each condition holds, 0 to 1


def fetch_nylon(raw):
    raw.mkdir(parents=True, exist_ok=True)
    page = subprocess.run(["curl", "-sf", SITE + "MISguitar.html"], capture_output=True, check=True).stdout.decode("latin-1")
    for link in sorted(set(re.findall(r'href="([^"]*\.mono\.aif)"', page))):
        out = raw / link.split("/")[-1]
        if not out.exists():
            subprocess.run(["curl", "-sf", "--retry", "3", "-o", str(out), SITE + urllib.parse.quote(link)], check=True)


def fetch_steel(raw):
    subprocess.run(["git", "clone", "--depth", "1", META, str(raw)], check=True)


def fetch_electric(raw):
    git = ["git", "-C", str(raw / "green")]
    subprocess.run(["git", "clone", "--depth", "1", "--no-checkout", GREEN, str(raw / "green")], check=True)
    # Its .gitattributes calls every file text, which would corrupt the WAVs.
    (raw / "green/.git/info").mkdir(exist_ok=True)
    (raw / "green/.git/info/attributes").write_text("* -text\n")
    subprocess.run([*git, "checkout", "HEAD", "--", "."], check=True)
    for name in ("P1_singlenotes", "P1_techniques"):
        subprocess.run(["curl", "-sfL", "--retry", "3", "-o", str(raw / f"{name}.zip"), f"{TECHS}{name}.zip?download=1"], check=True)
        subprocess.run(["unzip", "-qo", str(raw / f"{name}.zip"), "*/directinput_*", "-x", "__MACOSX*", "-d", str(raw)], check=True)


def midi_of(name):
    m = re.fullmatch(r"([A-G])([bs]?)(\d)", name)
    return dict(C=0, D=2, E=4, F=5, G=7, A=9, B=11)[m[1]] + {"b": -1, "": 0, "s": 1}[m[2]] + 12 * (int(m[3]) + 1)


def hertz(midi):
    return 440.0 * 2 ** ((midi - 69) / 12)


def fetch_bass(raw):
    git = ["git", "-C", str(raw)]
    subprocess.run(["git", "clone", "--depth", "1", "--filter=blob:none", "--no-checkout", META, str(raw)], check=True)
    subprocess.run([*git, "checkout", "HEAD", "--", "systems/instruments/meta-electric-bass"], check=True)


def held_out(string, midi):
    return (midi * 7 + string * 3) % 6 == 0


def silent_gaps(x, hop=480):
    """Runs of sound between stretches of digital silence, in samples."""
    quiet = np.array([np.abs(x[i:i + hop]).max() for i in range(0, len(x) - hop + 1, hop)]) < 3e-6
    runs, start = [], None
    for i, q in enumerate(np.r_[quiet, True]):
        if not q and start is None:
            start = i
        if q and start is not None and all(np.r_[quiet[i:i + 5], True]):
            if i - start > 50:
                runs.append((start * hop, i * hop))
            start = None
    return runs


RUMBLE = butter(4, 62, "high", fs=RATE, output="sos")


def trim(x):
    """The note from its pluck on, without the room's rumble or the fade-out."""
    y = sosfiltfilt(RUMBLE, np.r_[np.zeros(4800), x])[:4800 + int(len(x) * 0.62)]
    k = np.argmax(np.abs(y) > 0.06 * np.abs(y[:RATE]).max())
    return y[max(0, k - 48):][:int(RATE * 3.6)]


def load_steel(path):
    """One note per file, named for its string, layer and pitch."""
    _, string, dyn, note, _ = path.stem.split("_")
    x, rate = sf.read(path)
    x = resample_poly(x.mean(1) if x.ndim > 1 else x, RATE, rate)
    names = ["LowE", "A", "D", "G", "B", "HighE"]
    return [Note(names.index(string.removeprefix("String")), midi_of(note), VEL[dyn], trim(x))]


def load_nylon(path):
    """One recorded scale per file: its notes are parted by digital silence."""
    _, dyn, string, span, *_ = path.name.split(".")
    ends = [midi_of(n) for n in re.findall(r"[A-G]b?\d", span)]
    lo, hi = ends[0], ends[-1]
    x, rate = sf.read(path)
    x = resample_poly(x, RATE, rate)
    runs = silent_gaps(x)
    notes = []
    for j, (a, b) in enumerate(runs):
        y = trim(x[a:b])
        w = y[2400:26400]
        size = 1 << 18
        spec = np.abs(np.fft.rfft(w * np.hanning(len(w)), size)) ** 2
        df = RATE / size

        def share(midi):  # of the energy that sits on this note's harmonics
            f = hertz(midi)
            return sum(spec[int(h * f * 2 ** (-0.4 / 12) / df):int(h * f * 2 ** (0.5 / 12) / df) + 2].sum() for h in range(1, 11)) / spec.sum()
        found = range(lo - 13, hi + 3)
        shares = [share(m) for m in found]
        midi, named = found[int(np.argmax(shares))], lo + j
        if max(shares) < 0.1 or abs(midi - named) not in (0, 1, 12):
            continue
        if len(runs) == hi - lo + 1 and abs(midi - named) == 1:
            midi = named
        notes.append(Note(STRINGS.index(string), midi, VEL[dyn], y))
    return notes


def load_electric(path):
    """Two guitars. The first, green, has three dynamics and gives the sound its
    pickup; its notes don't name their string, so each goes to its lowest place
    on the neck. The second has every fret of every string, ringing and palm
    muted, one every four seconds. Its muted notes keep their level against the
    ringing ones, which also lend them their pitch."""
    if path.name.startswith("twang"):
        _, note, dyn, take = path.stem.split("_")
        if take not in ("rr1", "rr2"):
            return []
        midi = midi_of(note[0].upper() + note[1:]) - 12  # named an octave high
        x, rate = sf.read(path)
        string = max(s for s in range(6) if Rig().open[s] <= midi)
        return [Note(string, midi, VEL[dyn], trim(resample_poly(x, RATE, rate)))]
    x, _ = sf.read(path)
    x, notes = sosfiltfilt(RUMBLE, x), []
    for i in range(6 * 23):
        y = x[int(max(0, 4 * i - 0.15) * RATE):int((4 * i + 3.35) * RATE)]
        notes.append(Note(i // 23, Rig().open[i // 23] + i % 23, VEL["mf"], y[max(0, np.argmax(np.abs(y) > 0.1 * np.abs(y).max()) - 48):]))
    if "PalmMute" not in path.name:
        return [n._replace(other=1) for n in notes]
    ringing = load_electric(next(path.parents[3].glob("**/directinput_allsinglenotes.wav")))
    return [n._replace(like=r.x, other=1, conds={"mute": 1}) for n, r in zip(notes, ringing)]


BASS_RUMBLE = butter(4, 28, "high", fs=RATE, output="sos")


def load_bass(path):
    """One note per file, named for its string, style and pitch, at one level.
    The third style is fingers with the instrument's tone knob rolled off."""
    _, string, style, note, _ = path.stem.split("_")
    x, rate = sf.read(path)
    x = resample_poly(x.mean(1) if x.ndim > 1 else x, RATE, rate)
    y = sosfiltfilt(BASS_RUMBLE, np.r_[np.zeros(4800), x])
    k = np.argmax(np.abs(y) > 0.06 * np.abs(y[:RATE]).max())
    conds = {"Finger": {}, "Pick": {"pick": 1}, "Vintage": {"dark": 1}}[style]
    return [Note("EADG".index(string[-1]), midi_of(note), 0.7, y[max(0, k - 48):][:RATE * 6], conds=conds)]


def fit_pitch(x, f0, stiff, rig, reach):
    """f0 and stiffness (within `reach` times `stiff`) that put the most log
    energy on k f0 sqrt(1 + B k^2)."""
    y = x[int(rig.fit_span[0] * RATE):int(rig.fit_span[1] * RATE)]
    size = 1 << 18
    spec = np.abs(np.fft.rfft(y * np.hanning(len(y)), size))
    floor, df, k = rig.fit_floor * spec.max(), RATE / size, np.arange(1, 81)
    spec = np.log(spec + floor) - (np.log(floor) if rig.fit_zero else 0)
    best = (0.0, stiff, -np.inf)
    for coarse in (True, False):
        centre, b0, _ = best
        stiffs = b0 * (np.geomspace(1 / reach, reach, 9 if reach < 2 else 41) if coarse else np.geomspace(0.95, 1.05, 11))
        for b in stiffs:
            for cents in centre + (np.linspace(-45, 45, 121) if coarse else np.linspace(-1.5, 1.5, 31)):
                f = f0 * 2 ** (cents / 1200) * k * np.sqrt(1 + b * k * k)
                score = spec[np.rint(f[f < min(7000, f0 * rig.fit_to)] / df).astype(int)].sum()
                if score > best[2]:
                    best = (cents, b, score)
    return best[0], f0 * 2 ** (best[0] / 1200), best[1]


def open_stiffness(note, rig):
    """(string, stiffness of the open string) read from one fretted note."""
    fret = note.midi - rig.open[note.string]
    _, _, stiff = fit_pitch(note.x, hertz(note.midi), 6e-5 * 2 ** (fret / 6), rig, rig.open_reach)
    return note.string, stiff / 2 ** (fret / 6)  # it doubles every six frets


def residual(x, freqs, onset, win):
    """x minus the partials, solved for in short overlapping windows."""
    size, n, hop = 1 << 18, int(0.7 * RATE), win // 4
    y = x[int(0.03 * RATE):RATE]
    spec, df = np.abs(np.fft.rfft(y * np.hanning(len(y)), size)), RATE / size
    f = np.empty(len(freqs))
    for i, near in enumerate(freqs):
        w = max(1.5, near * 0.0025)
        a = int((near - w) / df)
        f[i] = (a + spec[a:int((near + w) / df) + 2].argmax()) * df
    window = np.sin(np.pi * (np.arange(win) + 0.5) / win) ** 2
    root = np.sqrt(window)[:, None]
    padded = np.r_[np.zeros(win), x[:n + win]]
    out = np.zeros(len(padded))
    for s in range(0, n, hop):
        t = np.arange(win) + s - win
        seg, on = padded[s:s + win], t >= onset - 24
        if not seg.any():
            continue
        phase = 2 * np.pi * f[None] * t[:, None] / RATE
        tones = np.c_[np.cos(phase), np.sin(phase)] * on[:, None]
        if on.sum() >= 3 * tones.shape[1]:
            seg = seg - tones @ np.linalg.lstsq(tones * root, seg * root[:, 0], rcond=1e-4)[0]
        out[s:s + win] += seg * window / (win / hop / 2)
    return out[win:win + n]


def analyse(note, open_stiff, rig):
    string, midi, vel, x, like, other, conds = note
    like = x if like is None else like
    fret = midi - rig.open[string]
    if fret < 0:
        return None
    win, partials = rig.win, rig.partials
    x = x[:max(RATE * 4, rig.frames * HOP + win)] * (rig.gain or 0.1 / np.sqrt((like[:RATE // 2] ** 2).mean()))
    cents, f0, stiff = fit_pitch(like, hertz(midi), open_stiff[other][string] * 2 ** (fret / 6), rig, rig.reach)
    if abs(cents) >= 40:
        return None
    k = np.arange(1, partials + 1)
    f = k * f0 * np.sqrt(1 + stiff * k * k)
    f = np.where(f < 16000, f, 0)
    pad = np.r_[np.zeros(win // 2), x]
    frames = min((len(pad) - win) // HOP, rig.frames)
    window = np.hanning(win)
    window /= window.sum() / 2
    spec = np.array([np.abs(np.fft.rfft(pad[i * HOP:i * HOP + win] * window, 2 * win)) for i in range(frames)])
    df = RATE / 2 / win
    level, floor = np.zeros((partials, rig.frames)), np.zeros(partials)
    for i in np.nonzero(f)[0]:
        b = int(round(f[i] / df))
        level[i, :frames] = spec[:, b - 2:b + 3].max(1)
        gap = int((f[i] - f0 / 2) / df)
        floor[i] = np.median(spec[max(0, frames - 40):, max(0, gap - 3):gap + 4])
    onset = int(np.argmax(np.abs(x) > 0.1 * np.abs(x).max()))
    attack = (dict(x=x[:RATE], pluck=pluck_partials(x, f)) if rig.solid else
              dict(rest=residual(x, f[(f > 0) & (f < 13000)], onset, rig.rest_win)))
    return dict(string=string, midi=midi, fret=fret, vel=vel, other=other, conds=[conds.get(c, 0) for c in rig.conds],
                f0=f0, f=f, level=level, floor=floor, frames=frames, onset=onset, **attack)


# The string net. `predict` in src/dsp/plucked.h evaluates the same thing.
def table(t, log_hz, lo):
    u = jnp.clip((log_hz - np.log(lo)) / (LOG_HI - np.log(lo)), 0, 1) * (TABLE - 1.001)
    i = jnp.floor(u).astype(int)
    return t[i] + (u - i) * (t[i + 1] - t[i])


def share(raw):  # of the open string's length, 0.04 to 0.39
    return jax.nn.sigmoid(raw) * 0.35 + 0.04


def string_net(p, rig, string, fret, f, k, z, vel, conds, other):
    """One partial: level dB, slow mode over fast dB, both decays, beat, phase."""
    lk, lf = jnp.log(k), jnp.log(f)
    pluck = share(p["pluck"]) * 2.0 ** (fret / 12)
    comb = jnp.sin(jnp.pi * k * pluck) ** 2
    extra = [table(c, lf, rig.lo) for c in p["places"]]
    if rig.pickup:
        extra.insert(0, jnp.log(jnp.sin(jnp.pi * k * share(p["pickup"]) * 2.0 ** (fret / 12)) ** 2 + 0.02) / 3)
    x = jnp.concatenate([p["embed"][string], jnp.array([fret / 12, lk / 3, k / 30, jnp.log(comb + 0.02) / 3,
                         jnp.sin(jnp.pi * lk / 2), jnp.cos(jnp.pi * lk / 2)]), z, jnp.array([vel, *extra])])
    for n, (w, b) in enumerate(p["net"][:-1]):
        x = jax.nn.soft_sign(x @ w + b + (conds @ p["conds"] if n == 0 else 0))
    o = x @ p["net"][-1][0] + p["net"][-1][1]
    slow = jnp.exp(0.7 * o[1] + table(p["damp"], lf, rig.lo))
    curve = p["body"] + (jnp.arange(1, len(p["other"]) + 1) == other) @ p["other"]  # its own, plus its recordings'
    return -30 + 10 * (o[0] + table(curve, lf, rig.lo)), 6 * o[3], slow, slow * (1 + jnp.exp(o[2] + 1)), 6 * jnp.pi * jnp.tanh(o[4]), o[5]


POINTS = 17
OFFSETS = (np.arange(POINTS) + 0.5) / POINTS - 0.5
WEIGHTS = np.hanning(POINTS + 2)[1:-1] / np.hanning(POINTS + 2)[1:-1].sum()


def envelope_db(voice, t, floor, win):
    """The level an analysis window centred on t would read, over the floor."""
    level, mix, slow, fast, beat, phase = voice
    s = t[:, None] + OFFSETS * win / RATE
    on, s = s >= 0, jnp.maximum(s, 0)
    g = 10 ** (mix / 20)
    re = (jnp.exp(-slow * s) * g + jnp.exp(-fast * s) * jnp.cos(beat * s + phase)) / (1 + g)
    im = jnp.exp(-fast * s) * jnp.sin(beat * s + phase) / (1 + g)
    a = 10 ** (level / 20) * jnp.sqrt(((re * on) @ WEIGHTS) ** 2 + ((im * on) @ WEIGHTS) ** 2 + 1e-14)
    return 10 * jnp.log10(a ** 2 + floor ** 2)


def train_strings(notes, rig, batch=40):
    keys = jax.random.split(jax.random.PRNGKey(0), 8)

    def layer(key, i, o, scale=1.0):
        return [jax.random.normal(key, (i, o)) * scale / np.sqrt(i), jnp.zeros(o)]
    p = dict(net=[layer(keys[0], 10 + LATENT + rig.pickup + rig.places, HIDDEN), layer(keys[1], HIDDEN, HIDDEN), layer(keys[2], HIDDEN, 6, 0.1)],
             embed=jax.random.normal(keys[3], (len(rig.open), 3)) * 0.3, pluck=jnp.array(0.0), pickup=jnp.array(-1.0),
             places=jax.random.normal(keys[4], (rig.places, 1)) * jnp.cos(jnp.linspace(0, 9, TABLE)), body=jnp.zeros(TABLE),
             damp=jnp.linspace(-0.5, 2.0, TABLE), conds=jnp.zeros((len(rig.conds), HIDDEN)),
             other=jnp.zeros((max(n["other"] for n in notes), TABLE)), z=jnp.zeros((len(notes), LATENT)))
    at = np.unique(np.r_[np.arange(12), np.geomspace(12, rig.frames - 20, 30).astype(int)])
    col = lambda name: np.array([n[name] for n in notes])  # noqa: E731
    f, level = col("f"), col("level")[:, :, at]
    peak = level.max((1, 2))[:, None]
    floor = np.maximum(col("floor"), peak * 10 ** (-rig.range_db / 20))
    truth = 10 * np.log10(level ** 2 + floor[..., None] ** 2)
    # Weigh partials by how far they clear their floor and how loud they are.
    clear = np.clip((truth.max(-1) - 20 * np.log10(floor) - 6) / 10, 0.02, 1)
    loud = np.clip((level.max(-1) / peak * rig.loud[0]) ** rig.loud[1], 0.02, 1)
    weight = ((f > 0) & (f < 12000))[..., None] * (clear * loud)[..., None] * (at[None] < col("frames")[:, None] - 10)[:, None]
    data = [jnp.array(a) for a in (col("string"), col("fret").astype(float), np.where(f > 0, f, 16000.0), floor, col("vel"), col("conds").astype(float), col("other"), truth, weight)]
    t, k = jnp.array(at * HOP / RATE), jnp.arange(1.0, rig.partials + 1)

    def miss(p, i, z):
        string, fret, fs, fl, vel, conds, other, y, w = (d[i] for d in data)
        guess = jax.vmap(lambda f, k, l: envelope_db(string_net(p, rig, string, fret, f, k, z, vel, conds, other), t, l, rig.win))(fs, k, fl)
        return guess - y, w

    def loss(p, key):
        pick, drop = jax.random.split(key)
        ix = jax.random.choice(pick, train, (batch,), replace=False)
        # Notes get a latent for what string and fret cannot explain; dropping
        # it often keeps the rest of the net good without one, as in use.
        z = p["z"][ix] * (jax.random.uniform(drop, (batch, 1)) > 0.4)
        e, w = jax.vmap(lambda i, z: miss(p, i, z))(ix, z)
        fit = (((jnp.sqrt(e ** 2 + 1) - 1) * w).sum((1, 2)) / w.sum((1, 2))).mean()
        rough = sum((jnp.diff(p[c], 2) ** 2).sum() for c in ("body", "damp", "other", "places"))
        return fit + 0.004 * rough + 0.02 * (p["z"] ** 2).mean() + 1e-4 * sum((w[0] ** 2).sum() for w in p["net"])

    held = np.array([held_out(n["string"], n["midi"]) for n in notes])
    train = jnp.array(np.nonzero(~held)[0])
    opt = optax.chain(optax.clip_by_global_norm(1.0), optax.adam(optax.cosine_decay_schedule(4e-3, rig.steps)))
    state = opt.init(p)

    @jax.jit
    def step(p, state, key):
        grads = jax.grad(loss)(p, key)
        updates, state = opt.update(grads, state)
        return optax.apply_updates(p, updates), state
    key = jax.random.PRNGKey(1)
    for _ in range(rig.steps):
        key, sub = jax.random.split(key)
        p, state = step(p, state, sub)

    def mean_miss(i):
        e, w = miss(p, i, jnp.zeros(LATENT))
        return (jnp.abs(e) * w).sum() / w.sum()
    scores = np.array(jax.lax.map(mean_miss, jnp.arange(len(notes))))
    conds = np.c_[col("conds"), ~col("conds").any(1)] == 1
    for name, some in zip([*rig.conds, "strings"], conds.T):
        if some.any():
            print(f"{name}: mean miss per partial {scores[some & ~held].mean():.2f} dB trained, {scores[some & held].mean():.2f} dB held out")
    return jax.tree.map(np.array, p)


def solve_modes(p, y, t, gate):
    """Least-squares complex kick of each mode to each row of y."""
    n = len(p) // 2
    a = gate[:, None] * jnp.exp(-jnp.maximum(t, 0)[:, None] * jnp.exp(p[n:]))
    w = 2 * jnp.pi * t[:, None] * jnp.exp(p[:n])
    basis = jnp.c_[a * jnp.cos(w), a * jnp.sin(w)]
    gram = basis.T @ basis
    gram += 1e-3 * jnp.trace(gram) / (2 * n) * jnp.eye(2 * n)
    return jnp.linalg.solve(gram, basis.T @ y.T).T, basis


def likely_modes(thumps, count=6):
    """The strongest separate peaks in the notes' typical low spectrum, Hz."""
    size = 1 << 16
    spec = np.median(np.abs(np.fft.rfft(np.array(thumps), size, axis=1)), 0)
    f = np.fft.rfftfreq(size, 1 / RATE)
    peak = np.r_[False, (spec[1:-1] > spec[:-2]) & (spec[1:-1] > spec[2:]), False] & (f > 70) & (f < 900)
    found = []
    for i in sorted(np.nonzero(peak)[0], key=lambda i: -spec[i]):
        if len(found) < count and all(abs(np.log(f[i] / g)) > 0.12 for g in found):
            found.append(f[i])
    spare = (g for g in (105.0, 220.0, 310.0, 410.0, 610.0, 760.0) if all(abs(np.log(g / h)) > 0.12 for h in found))
    while len(found) < count:
        found.append(next(spare))
    return np.sort(found)


def train_attack(notes, rig, pre=48, span=3360, keep=24000):
    notes = [n for n in notes if len(n["rest"]) + pre - n["onset"] >= keep]
    rest = np.array([np.r_[np.zeros(pre), n["rest"]][n["onset"]:][:keep] for n in notes])
    held = np.array([held_out(n["string"], n["midi"]) for n in notes])
    low = np.fft.rfft(rest[:, :span + 2400] * np.r_[np.ones(span), np.hanning(4800)[2400:]], axis=1)
    low = np.fft.irfft(low / (1 + (np.fft.rfftfreq(span + 2400, 1 / RATE) / 900) ** 8), axis=1)[:, :span]

    def clock(n):
        t = (np.arange(n) - pre) / RATE
        return jnp.array(t), jnp.array(np.clip(t * RATE / 24 + 0.5, 0, 1))
    # The body: modes shared by every note, moved to explain the most energy.
    t, gate = clock(span)
    unit = jnp.array(low[~held] / np.sqrt((low[~held] ** 2).sum(1, keepdims=True)))
    p = jnp.log(jnp.r_[likely_modes(unit), jnp.array([12.0, 60, 100, 100, 100, 100])])

    def unexplained(p):
        c, basis = solve_modes(p, unit, t, gate)
        return 1 - (c * (unit @ basis)).sum() / unit.shape[0]
    p = descend(unexplained, p, 0.01, 300)
    modes = len(p) // 2
    hz, decay = np.exp(np.array(p[:modes])), np.exp(np.array(p[modes:]))
    c, basis = solve_modes(p, jnp.array(low), t, gate)
    left = ((low - np.array(c @ basis.T)) ** 2).sum(1) / (low ** 2).sum(1)
    print(f"body: modes at {hz.round()} Hz explain {1 - left[held].mean():.0%} of held-out thumps")
    kick = np.array(c[:, :modes] - 1j * c[:, modes:])
    # Phases the notes agree on once each is free to slide by up to 2 ms.
    share = np.abs(kick) / np.abs(kick).sum(1, keepdims=True)
    spin, w, slide, phase = kick / np.abs(kick), 2 * np.pi * hz, np.arange(-0.002, 0.002, 1 / RATE), np.zeros(modes)
    for _ in range(30):
        match = ((share * spin)[:, None] * np.exp(-1j * (phase + slide[:, None] * w))).sum(2).real
        phase = np.angle((share * spin * np.exp(-1j * slide[match.argmax(1)][:, None] * w)).sum(0))
    # What is left is noise: level and decay in ten bands.
    a = np.exp(-np.maximum(clock(keep)[0], 0)[:, None] * decay + 2j * np.pi * hz * clock(keep)[0][:, None]) * clock(keep)[1][:, None]
    left = rest - (kick @ np.array(a).T).real
    edges = np.geomspace(700, 15000, 11)
    n, hop = 512, 96
    window = np.hanning(n)
    window /= np.sqrt((window ** 2).sum() * n / 2)
    padded, bins = np.pad(left, ((0, 0), (256, 0))), np.fft.rfftfreq(n, 1 / RATE)
    power = np.stack([np.abs(np.fft.rfft(padded[:, pre + i * hop:pre + i * hop + n] * window, axis=1)) ** 2 for i in range(100)], 1)
    band = np.stack([power[:, :, (bins >= lo) & (bins < hi)].sum(2) for lo, hi in zip(edges[:-1], edges[1:])], 2)
    band = np.maximum(band - np.median(band[:, 85:], 1, keepdims=True), 0)[:, :40]
    energy = band.sum(1) + 1e-14
    fall = 1 / (2 * ((band * np.arange(40)[None, :, None]).sum(1) / energy * hop / RATE + 2e-3))
    level = 10 * np.log10(energy * hop / RATE * 2 * fall)

    y = np.c_[20 * np.log10(np.abs(kick) + 1e-7), level, np.log(fall)]
    bands, levels = level.shape[1], modes + level.shape[1]
    mean, scale = y[~held].mean(0), np.r_[np.full(levels, 6.0), np.full(bands, 0.4)]
    x = np.array([[n["fret"] / 12, n["vel"], *np.eye(len(rig.open))[n["string"]]] for n in notes])
    goal, keys = (y - mean) / scale, jax.random.split(jax.random.PRNGKey(0), 2)
    q = [jax.random.normal(keys[0], (x.shape[1], 16)) * 0.4, jnp.zeros(16), jax.random.normal(keys[1], (16, y.shape[1])) * 0.05, jnp.zeros(y.shape[1]), jnp.zeros((len(rig.conds) + 1, 16))]
    tags = np.array([[*n["conds"], n["other"] > 0] for n in notes], float)

    def net(q, x, tags):
        return jax.nn.soft_sign(x @ q[0] + q[1] + tags @ q[4]) @ q[2] + q[3]

    def loss(q):
        e = net(q, x[~held], tags[~held]) - goal[~held]
        return (jnp.sqrt(1 + e ** 2) - 1).mean() + 3e-3 * ((q[0] ** 2).mean() + 30 * (q[2] ** 2).mean())
    q = [np.array(a) for a in descend(loss, q, 5e-3, 1500)]
    miss = np.abs((np.array(net(q, x, tags)) - goal) * scale)[:, :levels]
    print(f"attack: mean miss {miss[~held].mean():.2f} dB trained, {miss[held].mean():.2f} dB held out")
    # What the second guitar adds stays here: the module plays the first.
    return dict(conds=q[4][:-1], w0=q[0], b0=q[1], w1=q[2] * scale, b1=q[3] * scale + mean, hz=hz, decay=decay, phase=phase,
                noise_hz=np.sqrt(edges[1:] * edges[:-1]), noise_width=np.diff(edges))

# The bass's pluck. A solid body has no box, and its pickup hears the string's
# own edge, so the attack is mostly the partials starting in the right pattern;
# src/dsp/modules/bass.cpp evaluates the same things.
KNOTS = np.linspace(np.log(35.0), np.log(4000.0), 14)  # of the starting phases' curve
LAG = 0.0015  # seconds from the gate to the instant the partials' phases are given for
SWELL = (0.0025, 0.0007)  # seconds a finger and a pick take to let go of the string


def pluck_partials(x, freqs, skip=0.010, rounds=6):
    """Pitch, decay and complex level, at sample 0, of the partials at `freqs`
    just after the pluck: least squares over a dozen periods, refined by
    Gauss-Newton steps. x starts within a few ms before the pluck."""
    near = freqs[(freqs > 0) & (freqs < 6000)]
    first, n = near[0], len(near)
    t = np.arange(int(max(10 / first, 0.25) * RATE)) / RATE
    y = np.r_[x, np.zeros(RATE)][int(skip * RATE):][:len(t)]
    window, f, d = np.exp(-t / 0.16), near.copy(), 2 + near * 0.003
    for i in range(rounds + 1):
        turn = np.exp((-d + 2j * np.pi * f) * t[:, None])
        if i < rounds:  # the second half of the columns moves each partial's pitch and decay
            turn = np.c_[turn, turn * t[:, None]]
        a = np.c_[turn.real, -turn.imag] * window[:, None]
        gram = a.T @ a
        gram[np.diag_indices_from(gram)] *= 1 + 1e-5
        c = np.linalg.solve(gram, a.T @ (y * window))
        c = c[:len(c) // 2] + 1j * c[len(c) // 2:]
        if i < rounds:
            move, c = c[n:] / np.where(np.abs(c[:n]) < 1e-9, 1e-9, c[:n]), c[:n]
            slack = near * 0.002 + first * 0.04
            f = np.clip(f + np.clip(move.imag / (2 * np.pi), -2, 2), near - slack, near + slack)
            d = np.clip(d - np.clip(move.real, -20, 20), 0.05, np.minimum(60, 6 + 0.012 * f))
    return f, d, c * np.exp((d - 2j * np.pi * f) * skip)


def pattern(spots, fret, pick, count):
    """The sign each partial starts with: plucked at one share of the string,
    heard at another. Shares are of the open string, from the bridge."""
    finger, plectrum, pickup = spots
    k = np.pi * np.arange(1, count + 1) * 2.0 ** (fret[:, None] / 12)
    return np.sign(np.sin(k * (finger + pick * (plectrum - finger))[:, None]) * np.sin(k * pickup))


def fit_pattern(f, c, fret, pick, held):
    """Where the string is plucked and heard, the phases' curve over log
    frequency, and the instant each note was let go."""
    size, count = np.abs(c), f.shape[1]
    weight = np.where((f > 0) & (f < 4000), size ** 0.6, 0)
    unit = weight / weight.sum(1, keepdims=True) * np.exp(1j * np.angle(c))
    u = np.clip((np.log(np.maximum(f, 1)) - KNOTS[0]) / (KNOTS[1] - KNOTS[0]), 0, len(KNOTS) - 1.001)
    hat = np.maximum(0, 1 - np.abs(u[..., None] - np.arange(len(KNOTS))))
    at = np.arange(0.001, 0.012, 5e-5)
    turned = unit[..., None] * np.exp(2j * np.pi * f[..., None] * at)

    def fit(spots, rounds):
        signs, curve = pattern(spots, fret, pick, count), np.full(len(KNOTS), -0.4 * np.pi)
        for _ in range(rounds):
            match = np.einsum("nkt,nk->nt", turned, signs * np.exp(-1j * (hat @ curve))).real
            best = match.argmax(1)
            here = np.take_along_axis(turned, best[:, None, None], 2)[..., 0] * signs
            off = np.einsum("nk,nkq->q", (here * np.exp(-1j * (hat @ curve)))[~held], hat[~held])
            curve = curve + np.angle(off + 1e-3)
            curve[1:-1] = (curve[:-2] + 2 * curve[1:-1] + curve[2:]) / 4
        return match.max(1), at[best], curve
    found = differential_evolution(lambda v: -fit(v, 3)[0][~held].mean(), [(0.03, 0.35), (0.02, 0.2), (0.03, 0.25)],
                                   maxiter=20, popsize=12, seed=0, polish=False).x
    return (found, *fit(found, 8))


def bass_features(notes):
    """What a thump's kick is linear in; the pick and the tone knob follow the place."""
    fret, tags = np.array([n["fret"] / 12 for n in notes]), np.array([n["conds"][1:] for n in notes], float).reshape(len(notes), -1)
    return np.c_[fret, np.eye(4)[[n["string"] for n in notes]], tags, fret[:, None] * tags]


def train_pluck(notes, rig, span=2400):
    """Fits the bass's attack: where its partials start, and two dead thumps
    with kicks linear in the note's place.
    Notes carry `x`, whose pluck is a few ms in, and `pluck`, the partials."""
    notes = [n for n in notes if n["other"] == 0]
    held = np.array([held_out(n["string"], n["midi"]) for n in notes])
    fret, pick = np.array([n["fret"] for n in notes], float), np.array([n["conds"][rig.conds.index("pick")] for n in notes], float)
    count = max(len(n["pluck"][0]) for n in notes)
    f, d, c = (np.array([np.r_[n["pluck"][i], np.zeros(count - len(n["pluck"][i]))] for n in notes]) for i in range(3))
    spots, match, let_go, curve = fit_pattern(f, c, fret, pick, held)
    print(f"pluck: finger at {spots[0]:.3f}, pick at {spots[1]:.3f}, pickup at {spots[2]:.3f} of the string; phases agree {match[~held].mean():.2f} trained, {match[held].mean():.2f} held out")
    # What the partials leave, once they swell in as the string is let go.
    t = np.arange(2 * span) / RATE
    swell = 0.5 - 0.5 * np.cos(np.pi * np.clip(t / (SWELL[0] + pick[:, None] * (SWELL[1] - SWELL[0])), 0, 1))
    rest = np.empty((len(notes), 2 * span))
    for i, n in enumerate(notes):
        start = int(round((let_go[i] - LAG) * RATE))
        s = t + start / RATE
        tones = np.exp(-d[i] * np.maximum(s, let_go[i])[:, None] + 2j * np.pi * f[i] * s[:, None]) @ c[i]
        rest[i] = np.r_[n["x"], np.zeros(RATE)][start:][:2 * span] - tones.real * swell[i]
    fade = np.r_[np.ones(span), np.hanning(2 * span)[span:]]
    low = np.fft.rfft(rest * fade, 8192, axis=1) / (1 + (np.fft.rfftfreq(8192, 1 / RATE) / 1500) ** 8)
    low = np.fft.irfft(low, axis=1)[:, :span]
    # A thump is a decaying tone; `swell` rows differ, so solve each style apart.
    good, unit = match > 0.4, low / np.sqrt((low ** 2).sum(1, keepdims=True))
    styles = [(np.nonzero(pick == s)[0], jnp.array(swell[pick == s][0, :span])) for s in (0, 1)]
    clock, p = jnp.array(t[:span]), jnp.log(jnp.array([84.0, 470, 250, 850]))

    def unexplained(p):
        total = 0
        for rows, gate in styles:
            y = jnp.array(unit[rows[good[rows] & ~held[rows]]])
            kick, basis = solve_modes(p, y, clock, gate)
            total += ((y - kick @ basis.T) ** 2).sum(1).mean() / 2
        return total
    p = descend(unexplained, p, 0.01, 400)
    modes = len(p) // 2
    hz, decay, kick = np.exp(np.array(p[:modes])), np.exp(np.array(p[modes:])), np.empty((len(notes), 2 * modes))
    for rows, gate in styles:
        kick[rows] = np.array(solve_modes(p, jnp.array(low[rows]), clock, gate)[0])
    x, fitted = np.c_[np.ones(len(notes)), bass_features(notes)], good & ~held
    ridge = np.eye(x.shape[1]) * 0.01 * fitted.sum()
    ridge[0, 0] = 0
    w = np.linalg.solve(x[fitted].T @ x[fitted] + ridge, x[fitted].T @ kick[fitted])
    guess, left = x @ w, np.empty(len(notes))
    for rows, gate in styles:
        basis = np.array(solve_modes(p, jnp.array(low[rows]), clock, gate)[1])
        left[rows] = ((low[rows] - guess[rows] @ basis.T) ** 2).sum(1) / (low[rows] ** 2).sum(1)
    print(f"thumps: {hz.round()} Hz, decays {decay.round()} per s; predicted kicks leave {np.median(left[fitted]):.0%} of the rest trained, {np.median(left[held & good]):.0%} held out")
    # Each kick's cosine part, then its sine part, as a complex level re - i im.
    w[:, modes:] *= -1
    return dict(spots=spots, curve=curve, swell=[LAG, *SWELL], hz=hz, decay=decay, w=w[1:], b=w[0])


def descend(loss, p, rate, steps):
    opt = optax.adam(rate)
    state = opt.init(p)

    @jax.jit
    def step(p, state):
        updates, state = opt.update(jax.grad(loss)(p), state)
        return optax.apply_updates(p, updates), state
    for _ in range(steps):
        p, state = step(p, state)
    return p


def write(path, strings, rig, stiff, p, a):
    """One GuitarNet or BassNet initialiser, in the order its module declares the fields."""
    bass = strings == "bass"
    title = "The `bass` module's weights" if bass else f"The `guitar` module's\n// {strings} weights"
    lines = [f"// Generated by tools/train_guitar.py; do not edit. {title};", "// docs/attribution.md names the recordings."]

    def number(v):
        s = f"{v:.5g}"
        return s + ("f" if "." in s or "e" in s else ".f")
    (w0, b0), (w1, b1), (w2, b2) = p["net"]
    w0 = np.delete(w0, range(9, 9 + LATENT), 0)  # the latent is zero in use
    heard = dict(pickup=[share(p["pickup"])], views=p["places"]) if bass else {}
    kicks = a.pop("conds", [None] * len(rig.conds))
    fields = dict(stiff=stiff, pluck=[share(p["pluck"])], embed=p["embed"], w0=w0.T, b0=b0, w1=w1.T, b1=b1, w2=w2.T, b2=b2,
                  body=p["body"], damp=p["damp"], **heard, **{f"attack_{k}": np.transpose(v) for k, v in a.items()})
    if bass:  # its mute is a rule of tools/fit_touch.py's, and it was played at one velocity
        fields.update(w0=np.where(np.arange(len(w0)) == 9, 0, w0.T), b0=b0 + 0.7 * w0[9],
                      touch=p["conds"][1:])
    elif p["conds"].any():  # last, so that a guitar without muted notes can leave them out
        fields.update(mute=p["conds"], attack_mute=kicks)
    if rig.stray:
        fields["stray"] = [rig.stray]
    lines.append(f"constexpr {'BassNet' if bass else 'GuitarNet'} k{strings.capitalize()} = {{")
    for name, values in fields.items():
        v = np.asarray(values, float).ravel()
        lines.append(f"    {{  // {name}")
        lines.extend("        " + ", ".join(map(number, v[i:i + 10])) + "," for i in range(0, v.size, 10))
        lines.append("    },")
    lines.append("};")
    Path(path).write_text("\n".join(lines) + "\n")


BASS = Rig(open=(28, 33, 38, 43), partials=80, win=6144, frames=500, lo=30.0, rest_win=6144, gain=0.72, range_db=90.0,
           fit_to=50, fit_span=(0.01, 0.35), fit_floor=1e-5, fit_zero=True, open_reach=3.0, reach=1.05,
           conds=("mute", "pick", "dark"), pickup=True, places=4, loud=(10.0, 0.25), steps=4000, solid=True)
SETS = {"nylon": (fetch_nylon, load_nylon, ["**/*.mono.aif"], Rig()),
        "steel": (fetch_steel, load_steel, ["**/INSGuitarSteel_*.ogg"], Rig()),
        "electric": (fetch_electric, load_electric,
                     ["**/green/ord/*.wav", "**/directinput_allsinglenotes.wav", "**/directinput_PalmMute.wav"], Rig(stray=0.25)),
        "bass": (fetch_bass, load_bass, ["**/INSBassElectric_*.ogg"], BASS)}


def load_all(load, paths, rig):
    """Every note analysed, and each string's stiffness when open."""
    with ProcessPoolExecutor() as pool:
        notes = [n for some in pool.map(load, paths, chunksize=4) for n in some]
        stiff = []
        for other in range(1 + max(n.other for n in notes)):  # each instrument has strings of its own
            clear = [n for n in notes if n.other == other and not n.conds.get("mute") and 2 <= n.midi - rig.open[n.string] <= 10 and n.vel > 0.5]
            reads = np.array(list(pool.map(partial(open_stiffness, rig=rig), clear, chunksize=4))).reshape(-1, 2)
            stiff.append([np.median(reads[reads[:, 0] == s, 1]) if s in reads[:, 0] else 0 for s in range(len(rig.open))])
            print("open strings' stiffness", " ".join(f"{v:.1e}" for v in stiff[-1]))
        return [n for n in pool.map(partial(analyse, open_stiff=stiff, rig=rig), notes, chunksize=4) if n], stiff


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("strings", choices=SETS)
    ap.add_argument("dir", type=Path)
    ap.add_argument("--out")
    ap.add_argument("--fetch", action="store_true")
    args = ap.parse_args()
    fetch, load, patterns, rig = SETS[args.strings]
    if args.fetch:
        fetch(args.dir)
    notes, stiff = load_all(load, sorted(p for g in patterns for p in args.dir.glob(g)), rig)
    print(f"{len(notes)} notes, {sum(held_out(n['string'], n['midi']) for n in notes)} held out")
    out = args.out or ("src/dsp/bass.inc" if args.strings == "bass" else f"src/dsp/guitar_{args.strings}.inc")
    write(out, args.strings, rig, stiff[0], train_strings(notes, rig), (train_pluck if rig.solid else train_attack)(notes, rig))


if __name__ == "__main__":
    main()

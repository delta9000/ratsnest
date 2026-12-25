#!/usr/bin/env python3
"""Turn a measured HRTF set (a SOFA file) into the table ratsnest places sound with.

  python3 tools/hrtf.py mine.sofa -o ears.wav      your own head, for `file: "ears.wav"`
  python3 tools/hrtf.py kemar.sofa --builtin       rewrite src/dsp/hrtf_table.inc

Needs numpy and h5py (pip install numpy h5py); ratsnest itself needs neither.

What it does to a measurement (docs/explanation/spatial.md says why):
  1. takes the magnitude of every response and, with --builtin, averages the
     left ear with the mirrored right one, so the head is symmetrical;
  2. divides by the average over all directions (diffuse-field equalisation),
     so the measuring loudspeaker, the ear canal and your headphones do not
     colour the mix;
  3. replaces the bass, which short measurements get wrong, with a rigid
     sphere's;
  4. resamples to 48 kHz and writes each direction as a minimum-phase filter.
     The time difference between the ears is not in the filters: the module
     computes it from the head radius, which is fitted here and printed.

The WAV: 48 kHz float, one channel per ear (or one channel for a symmetrical
head), kDirs filters of `taps` samples in a row. Direction order: elevation
-40..90 in steps of 10, and for each, azimuth 0..350 clockwise in steps of 10.
"""
import argparse
import pathlib
import struct
import sys

try:
    import numpy as np
except ImportError:
    sys.exit("error: hrtf.py needs numpy and h5py (pip install numpy h5py)")

RATE, NFFT = 48000, 2048
ELS, AZS = np.arange(-40, 91, 10), np.arange(0, 360, 10)
C = 343.0
FREQS = np.arange(NFFT // 2 + 1) * RATE / NFFT
# Near-field table: angle from the ear's axis, and distance in head radii.
ANGLES = np.arange(0, 181, 15)
RHOS = np.array([1.15, 1.3, 1.5, 1.8, 2.3, 3.2, 5.0, 8.0, 16.0])


def sphere(rho, theta_deg, mu):
    """Pressure on a rigid sphere at angle theta from the direction of a point
    source rho radii away, over the free-field pressure at its centre (Duda and
    Martens, JASA 104(5), 1998, eq. 1). mu = 2 pi f a / c, an array."""
    mu = np.maximum(np.asarray(mu, dtype=float), 1e-3)
    x = np.cos(np.radians(theta_deg))
    n = int(1.3 * mu.max() * 1.2) + 60
    # Ratios h_m(mu rho) / h'_m(mu) by upward recurrence, rescaled to stay finite.
    zr, za = mu * rho, mu
    hr0 = np.exp(1j * zr) / (1j * zr)
    ha0 = np.exp(1j * za) / (1j * za)
    hr1 = hr0 * (1 / zr - 1j)
    ha1 = ha0 * (1 / za - 1j)
    total = np.zeros_like(mu, dtype=complex)
    p0, p1 = 1.0, x
    for m in range(n):
        dh = (m / za) * ha0 - ha1  # h'_m = (m/z) h_m - h_{m+1}
        term = (2 * m + 1) * p0 * hr0 / dh
        total += np.where(np.isfinite(term), term, 0)
        hr0, hr1 = hr1, (2 * m + 3) / zr * hr1 - hr0
        ha0, ha1 = ha1, (2 * m + 3) / za * ha1 - ha0
        p0, p1 = p1, ((2 * m + 3) * x * p1 - (m + 1) * p0) / (m + 2)
        scale = np.maximum(np.abs(ha1), 1.0)
        hr0, hr1, ha0, ha1 = hr0 / scale, hr1 / scale, ha0 / scale, ha1 / scale
    return -(rho / mu) * np.exp(-1j * mu * rho) * total


def unit(az, el):
    """Right, front, up, for a clockwise azimuth."""
    a, e = np.radians(az), np.radians(el)
    return np.stack([np.sin(a) * np.cos(e), np.cos(a) * np.cos(e), np.sin(e)], -1)


def load(path):
    try:
        import h5py
    except ImportError:
        sys.exit("error: reading a SOFA file needs h5py (pip install h5py)")
    with h5py.File(path) as h:
        ir = h["Data.IR"][:]
        pos = h["SourcePosition"][:]
        rate = float(np.ravel(h["Data.SamplingRate"][:])[0])
        kind = h["SourcePosition"].attrs.get("Type", b"spherical")
    if (kind.decode() if isinstance(kind, bytes) else kind) == "cartesian":
        x, y, z = pos.T
        r = np.sqrt(x * x + y * y + z * z)
        pos = np.stack([np.degrees(np.arctan2(y, x)), np.degrees(np.arcsin(z / r)), r], -1)
    # SOFA azimuth runs anticlockwise; ours clockwise, like a pan knob.
    return ir, unit(-pos[:, 0], pos[:, 1]), float(np.median(pos[:, 2])), rate


def path_length(a, distance, cosang):
    """From a point source to a point on a sphere of radius a: straight if the
    point is in sight, else to the edge and round the surface."""
    ang, edge = np.arccos(np.clip(cosang, -1, 1)), np.arccos(a / distance)
    if ang < edge:
        return np.sqrt(distance**2 + a * a - 2 * distance * a * np.cos(ang))
    return np.sqrt(distance**2 - a * a) + a * (ang - edge)


def lag(left, right, rate, up=16):
    """Seconds the left ear lags the right, from the 150 Hz..3 kHz correlation."""
    f = np.fft.rfftfreq(NFFT, 1 / rate)
    cross = np.conj(np.fft.rfft(right, NFFT)) * np.fft.rfft(left, NFFT) * ((f > 150) & (f < 3000))
    x = np.roll(np.fft.irfft(cross, NFFT * up), NFFT * up // 2)
    return (np.argmax(x) - NFFT * up // 2) / (rate * up)


def fit_radius(h, ir, dirs, rate, distance):
    """The head radius with which the filters plus the path difference round a
    sphere best repeat the measured lag between the ears."""
    want, sides = [], []
    for i, el in enumerate(ELS):
        for j, az in enumerate(AZS):
            v = unit(az, el)
            if abs(el) > 30 or abs(v[0]) < 0.15:
                continue
            row = h[i * len(AZS) + j]
            right = row[1] if len(row) > 1 else h[i * len(AZS) + (-j) % len(AZS), 0]
            near = ir[np.argmax(dirs @ v)]
            want.append(lag(near[0], near[1], rate) - lag(row[0], right, RATE))
            sides.append(v[0])
    radii = np.arange(0.070, 0.105, 0.0005)
    # The median: a correlation now and then locks onto the wrong cycle.
    err = [np.median([abs(w - (path_length(a, distance, -s) - path_length(a, distance, s)) / C)
                      for w, s in zip(want, sides)]) for a in radii]
    best = int(np.argmin(err))
    return radii[best], err[best]


def tidy(logmag, radius, distance):
    """Diffuse-field equalise, then blend the bass into a sphere's. logmag:
    [direction, ear, bin] in dB on the ELS x AZS grid."""
    el, az = np.meshgrid(ELS, AZS, indexing="ij")
    weight = np.cos(np.radians(el.ravel())).clip(0.02)
    weight /= weight.sum()
    diffuse = 10 * np.log10(np.einsum("d,deb->b", weight, 10 ** (logmag / 10)) / logmag.shape[1])
    logmag = logmag - diffuse
    grid = unit(az.ravel(), el.ravel())
    mu = 2 * np.pi * FREQS * radius / C
    low = FREQS < 1000
    ball = np.zeros((len(grid), logmag.shape[1], low.sum()))
    for d, v in enumerate(grid):
        for ear in range(logmag.shape[1]):
            ang = np.degrees(np.arccos(np.clip(-v[0] if ear == 0 else v[0], -1, 1)))
            ball[d, ear] = 20 * np.log10(np.abs(sphere(distance / radius, ang, mu[low])))
    ball -= 10 * np.log10(np.einsum("d,deb->b", weight, 10 ** (ball / 10)) / logmag.shape[1])
    fade = np.clip((np.log2(np.maximum(FREQS, 1)) - np.log2(250)) / 1.0, 0, 1)[low]
    logmag[..., low] = fade * logmag[..., low] + (1 - fade) * ball
    return logmag


def minimum_phase(logmag, taps):
    """Real impulse responses with these magnitudes (dB), by the cepstrum."""
    cep = np.fft.irfft(logmag * np.log(10) / 20, NFFT)
    fold = np.zeros(NFFT)
    fold[0] = fold[NFFT // 2] = 1
    fold[1:NFFT // 2] = 2
    h = np.fft.irfft(np.exp(np.fft.rfft(cep * fold)), NFFT)[..., :taps]
    tail = taps // 4
    h[..., -tail:] *= 0.5 + 0.5 * np.cos(np.pi * (np.arange(tail) + 0.5) / tail)
    return h


def table(ir, dirs, distance, rate, taps, mirror):
    f = np.arange(NFFT // 2 + 1) * rate / NFFT
    mag = 20 * np.log10(np.abs(np.fft.rfft(ir, NFFT)) + 1e-9)
    mag = np.stack([[np.interp(FREQS, f, ear) for ear in d] for d in mag])
    # Response jitter narrower than a tenth of an octave is not heard as direction.
    k = np.arange(len(FREQS))
    lo, hi = (k * 2 ** -0.05).astype(int), (k * 2 ** 0.05).astype(int).clip(0, len(k) - 1)
    cum = np.concatenate([np.zeros_like(mag[..., :1]), np.cumsum(mag, -1)], -1)
    mag = (cum[..., hi + 1] - cum[..., lo]) / (hi + 1 - lo)

    out = np.zeros((len(ELS) * len(AZS), 2, len(FREQS)))
    for i, el in enumerate(ELS):
        for j, az in enumerate(AZS):
            near = np.degrees(np.arccos(np.clip(dirs @ unit(az, el), -1, 1)))
            idx = np.argsort(near)[:4]
            w = 1 / (near[idx] + 0.05) ** 2
            out[i * len(AZS) + j] = np.tensordot(w / w.sum(), mag[idx], 1)
    if mirror:
        swap = np.array([i * len(AZS) + (-j) % len(AZS) for i in range(len(ELS)) for j in range(len(AZS))])
        out = 0.5 * (out[:, :1] + out[swap, 1:])
    return minimum_phase(tidy(out, 0.0875, distance), taps)


def near_field(reference):
    """How a sphere's response changes from `reference` radii away to each of
    RHOS, as a first-order high shelf: bass dB, treble dB, corner Hz (for the
    8.75 cm head; the module scales it). 1/r level is left out."""
    f = np.geomspace(60, 14000, 60)
    mu = 2 * np.pi * f * 0.0875 / C
    rows, worst = [], 0
    for ang in ANGLES:
        far = np.abs(sphere(reference, ang, mu))
        for rho in RHOS:
            want = 20 * np.log10(np.abs(sphere(rho, ang, mu)) / far)
            best = None
            for fc in np.geomspace(300, 12000, 40):
                for low in want[:8].mean() + np.arange(-1, 1.01, 0.25):
                    for high in np.arange(want.min() - 6, want.max() + 6.1, 0.5):
                        a, b = 10 ** (low / 20), 10 ** (high / 20)
                        got = 10 * np.log10((a * a + (b * f / fc) ** 2) / (1 + (f / fc) ** 2))
                        e = np.mean((got - want) ** 2)
                        if best is None or e < best[0]:
                            best = (e, low, high, fc)
            rows.append(best[1:])
            worst = max(worst, best[0] ** 0.5)
    print(f"near-field shelves: worst fit {worst:.2f} dB rms")
    return rows


def write_builtin(path, h, radius, reference):
    q = np.round(h * 8192).astype(int)
    with open(path, "w") as out:
        out.write("// Generated by tools/hrtf.py --builtin; do not edit. MIT KEMAR measurements,\n"
                  "// Copyright 1994 by the MIT Media Laboratory (THIRD_PARTY_NOTICES.md).\n")
        out.write(f"constexpr int kTableTaps = {h.shape[-1]};\n")
        out.write(f"constexpr float kKemarRadius = {radius:.4f}f;  // metres\n")
        out.write("constexpr float kNearRho[] = {" + ", ".join(f"{r}f" for r in RHOS) + "};\n")
        out.write(f"// Bass dB, treble dB, corner Hz; {len(ANGLES)} angles x {len(RHOS)} distances.\n")
        out.write("constexpr float kNear[][3] = {\n")
        for low, high, fc in near_field(reference):
            out.write(f"{{{low:.2f}f, {high:.2f}f, {fc:.0f}.0f}},\n")
        out.write("};\nconstexpr short kHrirQ13[] = {\n")
        for row in q[:, 0]:
            out.write(",".join(map(str, row)) + ",\n")
        out.write("};\n")


def write_wav(path, h):
    data = np.moveaxis(h, 1, 2).reshape(-1, h.shape[1]).astype("<f4").tobytes()
    ch = h.shape[1]
    fmt = struct.pack("<HHIIHH", 3, ch, RATE, RATE * ch * 4, ch * 4, 32)
    with open(path, "wb") as out:
        out.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<I", 16) + fmt
                  + b"data" + struct.pack("<I", len(data)) + data)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("sofa", help="the measurement, a .sofa file")
    ap.add_argument("-o", "--out", default="ears.wav", help="the WAV to write (default: ears.wav)")
    ap.add_argument("--taps", type=int, default=64, help="filter length at 48 kHz, a multiple of 8 up to 256")
    ap.add_argument("--builtin", action="store_true", help="rewrite the table compiled into ratsnest")
    args = ap.parse_args()
    if args.taps % 8 or not 8 <= args.taps <= 256:
        sys.exit("error: --taps takes a multiple of 8 up to 256")
    try:
        ir, dirs, distance, rate = load(args.sofa)
    except (OSError, KeyError) as e:
        sys.exit(f"error: cannot read {args.sofa} as a SOFA file: {e}")
    h = table(ir, dirs, distance, rate, args.taps, args.builtin)
    radius, err = fit_radius(h, ir, dirs, rate, distance)
    print(f"{len(ir)} directions at {distance} m, {rate:.0f} Hz")
    print(f"head radius {100 * radius:.2f} cm (set `head: {100 * radius:.2f}`), median lag error {err * 1e6:.0f} us")
    if args.builtin:
        path = pathlib.Path(__file__).resolve().parent.parent / "src" / "dsp" / "hrtf_table.inc"
        write_builtin(path, h, radius, distance / 0.0875)
    else:
        path = args.out
        try:
            write_wav(path, h)
        except OSError as e:
            sys.exit(f"error: {e}")
    print(f"wrote {path}")


if __name__ == "__main__":
    main()

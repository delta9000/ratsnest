"""Measure the Talbot pieces from the engine's WAV taps, before effects.

Run with python3 tools/probe_talbot.py [path/to/ratsnest]; it takes about
half a minute. The default binary is build/ratsnest.
"""

import argparse
import math
import pathlib
import subprocess
import sys
import tempfile

RATE = 48000
ROOT = pathlib.Path(__file__).resolve().parent.parent


def tap(folder, name, seconds):
    # Only ratsnest's own canonical 44-byte mono float32 WAV header.
    data = (folder / f"take.{name}.wav").read_bytes()
    if (data[:4] != b"RIFF" or data[8:16] != b"WAVEfmt " or
            data[20:24] != b"\x03\0\x01\0" or data[36:40] != b"data" or
            int.from_bytes(data[24:28], "little") != RATE or
            len(data) != 44 + seconds * RATE * 4 or sys.byteorder != "little"):
        raise ValueError(f"unexpected {name} WAV format or length")
    values = memoryview(data)[44:].cast("f")
    if not all(map(math.isfinite, values)):
        raise ValueError(f"non-finite {name} samples")
    return values


def amplitude(samples, hz):
    # Direct Fourier projection over an integer number of periods.
    step = math.tau * hz / RATE
    x = sum(s * math.cos(step * i) for i, s in enumerate(samples))
    y = sum(s * math.sin(step * i) for i, s in enumerate(samples))
    return 2 * math.hypot(x, y) / len(samples)


def render(binary, patch, seconds, *taps):
    with tempfile.TemporaryDirectory() as temp:
        folder = pathlib.Path(temp)
        args = [arg for spec in taps for arg in ("--tap", spec)]
        subprocess.run([binary, "render", ROOT / patch,
                        "-d", f"{seconds}s", "--rate", str(RATE), "-o", folder / "take.wav",
                        *args],
                       stdout=subprocess.DEVNULL, check=True)
        return tuple(tap(folder, spec.split("=")[0], seconds) for spec in taps)


def downbeat(binary):
    hit, power, tone = render(binary, "patches/etudes/talbot.patch", 22,
                              "hit", "power=ring.power", "tone=ring.tone")
    bar = 2 * RATE
    print("Plucks (s)", " ".join(f"{i / RATE:g}" for i, x in enumerate(hit) if x > .5))
    print("Start   Beat 1   Beat 3    110 Hz    220 Hz    330 Hz    440 Hz")
    for second in (0, 2, 4, 6, 8, 12, 16, 20):
        n = second * RATE
        amps = [amplitude(tone[n:n + bar], k * 110) for k in range(1, 5)]
        print(f"{second:4}s   {power[n]:.4f}   {power[n + RATE]:.4f}",
              *(f"{a:9.6f}" for a in amps))
    error = max(abs(a - b) for a, b in
                zip(power[6 * bar:7 * bar], power[8 * bar:9 * bar]))
    print(f"Max power difference at 12s vs 16s over {bar} samples = {error:.3g}")


def staircase(binary):
    lit, power, tone = render(binary, "patches/other-staircase.patch", 72,
                             "lit", "power=ring.power", "tone=ring.tone")
    cell = RATE // 20     # 100 bpm, 12 cells per beat
    bar = 48 * cell
    print("\nStart   Open cells   Sum of power   Strongest of 48 harmonics")
    for i in (0, 2, 5, 8, 11, 13, 15, 17, 20, 23, 26):
        start = i * bar
        grid = slice(start + cell // 2, start + bar, cell)
        count = sum(x > .5 for x in lit[grid])
        # Interior 200 ms = 11 cycles at 55 Hz. Search all 48 bins
        # independently of which cells opened the gate.
        window = tone[start + RATE:start + RATE + RATE // 5]
        hz = max(range(55, 48 * 55 + 1, 55), key=lambda f: amplitude(window, f))
        print(f"{start / RATE:5.1f}s  {count:10}   {sum(power[grid]):12.8f}   {hz:5} Hz")
    error = max(abs(a - b) for a, b in zip(tone[:bar], tone[26 * bar:27 * bar]))
    print(f"Max tone difference, opening vs return = {error:.3g}")


def mirror(binary):
    weight, hit, accent, impulse = render(binary, "patches/fifth-mirror.patch", 78,
                                         "weight=net.weight.out", "hit=net.hit.out",
                                         "accent=net.accent.out", "impulse=net.impulse.out")
    bar = 2 * RATE
    cell = bar // 12

    def row(signal, i):
        return signal[i * bar + cell // 2:(i + 1) * bar:cell]

    def notes(signal, i):
        return frozenset(j for j, v in enumerate(row(signal, i)) if v > .5)

    def motion(i):
        return sum(map(abs, impulse[i * bar:(i + 1) * bar]))

    # Identify the triads from their sounded pitch classes, independently
    # of the tracker, fifth counter and both Euclidean rotations.
    names = "C Db D Eb E F Gb G Ab A Bb B".split()
    chords = {frozenset([root, (root + third) % 12, (root + 7) % 12]):
              name + ("m" if third == 3 else "")
              for root, name in enumerate(names) for third in (3, 4)}
    walk = [chords[notes(accent, i)] for i in range(6, 31)]
    print(f"\n{len(set(walk[:-1]))} distinct triads, then return:", *walk)
    print("Move   Chord   Low slots replaced   Total absolute impulse")
    for op, i in zip("RLP", (1, 3, 5)):
        removed = notes(hit, 0) - notes(hit, i)
        print(f"{op:4}   {chords[notes(accent, i)]:5}   {len(removed):18}   {motion(i):22.6f}")
    # Reflect through slot zero. Reversing a Python list would move it.
    base = row(weight, 31)
    print("Answer   Low slots      High slots    Max error vs first answer")
    for i, sign in ((31, 1), (33, -1), (35, 1), (37, -1)):
        error = max(abs(x - base[sign * j]) for j, x in enumerate(row(weight, i)))
        how = "reflected" if sign < 0 else "direct"
        print(f"{2*i:4}s    {str(sorted(notes(hit, i))):14} {str(sorted(notes(accent, i))):13}"
              f" {error:.3g} ({how})")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("ratsnest", nargs="?", type=pathlib.Path, default=ROOT / "build/ratsnest",
                    help="the binary to measure (default: build/ratsnest)")
    executable = ap.parse_args().ratsnest.resolve()
    try:
        downbeat(executable)
        staircase(executable)
        mirror(executable)
    except OSError as e:
        sys.exit(f"probe_talbot: cannot run {executable}: {e.strerror}")
    except subprocess.CalledProcessError as e:
        sys.exit(f"probe_talbot: {executable} render failed with exit code {e.returncode}")

"""Exercise file resolution, take preservation and block rendering through the CLI."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave

cli = Path(sys.argv[1]).resolve()


def run(cwd, *args, success=True):
    result = subprocess.run([cli, *args], cwd=cwd, capture_output=True, text=True)
    assert (result.returncode == 0) == success, (result.stdout, result.stderr)
    return result


def source(path, value):
    with wave.open(str(path), "wb") as wav:
        wav.setparams((1, 2, 8000, 0, "NONE", ""))
        wav.writeframes(struct.pack("<h", value) * 8192)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    library = root / "song" / "lib"
    library.mkdir(parents=True)
    wav = library / "tone.wav"
    source(wav, 8192)
    source(root / "tone.wav", 16384)
    (library / "sample.sub").write_text(
        's = sampler { file: "tone.wav", loop: on }\nmain = output {}\ns -> main\n'
    )
    patch = root / "song" / "score.patch"
    patch.write_text('voice1 = sub { file: "lib/sample.sub" }\nvoice1.main -> out.in\n')
    mix = root / "mix.wav"
    args = ["render", patch, "--rate", "8000", "-d", "1.25s", "-o", mix]
    result = run(root, *args, "--tap", "part=voice1.main", "--stats", "0.6s")
    assert result.stdout.count("1.2s  rms") == 2, result.stdout
    stem = root / "mix.part.wav"
    for path, channels in [(mix, 2), (stem, 1)]:
        audio = path.read_bytes()
        assert len(audio) == 44 + 10000 * channels * 4
        assert audio[44:] == struct.pack("<f", 0.25) * (10000 * channels)

    # A new file follows the umask; an existing one keeps its mode.
    fresh = root / "fresh.wav"
    render = ["render", patch, "--rate", "8000", "-d", "0.1s", "-o", fresh]
    before = os.umask(0o027)
    run(root, *render)
    os.umask(before)
    assert fresh.stat().st_mode & 0o777 == 0o640, oct(fresh.stat().st_mode)
    fresh.chmod(0o600)
    run(root, *render)
    assert fresh.stat().st_mode & 0o777 == 0o600, oct(fresh.stat().st_mode)

    # A missing sample is silent, never the working directory's of the same name.
    wav.unlink()
    run(root, *args)
    assert struct.unpack_from("<f", mix.read_bytes(), 44)[0] == 0.0
    assert str(wav) in run(root, "check", patch).stderr

    # Integer PCM stops at full scale, and says so; float does not.
    patch.write_text("4 -> out.in\n")
    assert "is clipped: it peaks at +12.0 dBFS" in run(root, *args, "--bits", "16").stderr
    assert "clipped" not in run(root, *args).stderr
    patch.write_text("1 -> out.in\n")
    assert "clipped" not in run(root, *args, "--bits", "24").stderr

    # A sub sounds through its outputs; only a patch can leave `out` empty.
    silent = "nothing is cabled into 'out'"
    assert silent not in run(root, "check", library / "sample.sub").stderr
    patch.write_text("o = vco {}\n")
    assert silent in run(root, "check", patch).stderr

    def recorder(destination, value):
        patch.write_text(
            f'r = rec {{ file: "{destination}", secs: 1 }}\n'
            f'{value} -> r.in_l\n{value} -> out.in\n'
        )

    recorder("take.wav", 0.25)
    run(root, *args)
    original = (root / "take.wav").read_bytes()
    recorder("take.wav", 0.75)
    run(root, *args)
    assert (root / "take.wav").read_bytes() == original
    assert struct.unpack_from("<f", (root / "take.2.wav").read_bytes(), 44)[0] == 0.75
    recorder("missing/take.wav", 1)
    assert "missing/take.wav" in run(root, *args, success=False).stderr

    # --seed: the same number gives the same take, another number another one.
    patch.write_text("n = noise {}\nn -> out.in\n")
    takes = {}
    for seed in ("", "1", "1", "9999", "random"):
        seeded = run(root, *args, *(["--seed", seed] if seed else []))
        takes.setdefault(seed, set()).add((root / mix).read_bytes())
    assert all(len(t) == 1 for t in takes.values()) and takes[""] != takes["1"] != takes["9999"]
    picked = seeded.stderr.split()[1]
    run(root, *args, "--seed", picked)
    assert {(root / mix).read_bytes()} == takes["random"], seeded.stderr
    for bad in ("0", "10000", "-3", "2x", "", "99999999999999999999"):
        assert "--seed takes" in run(root, *args, "--seed", bad, success=False).stderr, bad

    # A control tap prints values and stays out of the balance table; a mix
    # that runs away warns, with or without --stats, and still succeeds.
    patch.write_text("o = vco {}\nc = lfo {}\nv = vca { gain: 0.5 }\no -> v.in\nv -> out.in\n")
    out = run(root, "render", patch, "-d", "1s", "-o", mix, "--stats", "0.5s",
              "--tap", "o", "--tap", "v", "--tap", "c", "--values", "vv=v").stdout
    table = out.split("LUFS per window\n")[1].splitlines()
    assert table[0].split() == ["mix", "o", "v"], out
    assert len(table[1].split()) == 4, out
    assert "tap c = c (mono, values)" in out and "tap vv = v (mono, values)" in out, out
    assert out.count("0.5s  start") == 2 and "brightness" in out, out
    patch.write_text("o = vco {}\nv = vca { gain: 1.05 }\no -> v.in\nv -> v.in\nv -> out.in\n")
    quiet = run(root, "render", patch, "-d", "0.5s", "-o", mix)
    assert "the mix runs away: past +40 dBFS" in quiet.stderr, quiet.stderr

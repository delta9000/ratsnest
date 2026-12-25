"""What the CLI says and returns when it is used wrongly, or asked for help."""
from pathlib import Path
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()
plugin = Path(sys.argv[2]).resolve()


def expect(status, *args, err="", out=""):
    got = subprocess.run([cli, *args], cwd=root, capture_output=True, text=True, errors="replace")
    assert got.returncode == status, (args, got.returncode, got.stdout, got.stderr)
    assert err in got.stderr and out in got.stdout, (args, got.stdout, got.stderr)
    # What went wrong is never buried under the whole usage text.
    assert not args or got.stderr.count("\n") <= 3, (args, got.stderr)
    return got


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    text = "o = vco {}\no -> out.in\n"
    (root / "tone.patch").write_text(text)
    (root / "plain.txt").write_text(text)
    (root / "song.trk").write_text("track a note\npattern p 1\n| C4\norder p\n")
    short = ["-d", "10ms"]

    # Help is a success on stdout; a bare `ratsnest` is a usage error.
    expect(2, err="usage:")
    for flag in ["--help", "-h", "help"]:
        expect(0, flag, out="usage:")
    for command in ["check", "render", "describe", "plugins"]:
        expect(0, command, "--help", out=f"ratsnest {command}")
    help_text = expect(0, "render", "tone.patch", "-h", out="--tail").stdout
    assert "describe" not in help_text

    expect(2, "rendr", "tone.patch", err="unknown command 'rendr' (did you mean 'render'?)")
    expect(2, "render", err="render needs a patch")
    expect(2, "render", "-d", "1s", "tone.patch", err="takes its patch first, before any option, not '-d'")
    expect(2, "describe", "vco", "svf", err="unexpected argument 'svf'")
    expect(2, "check", "tone.patch", "--note", err="unknown option '--note' (did you mean '--notes'?)")
    expect(2, "check", "tone.patch", "--notes", "x", err="unexpected argument 'x'")

    expect(2, "render", "tone.patch", "-d", err="-d needs a value")
    expect(2, "render", "tone.patch", "-o", "--stats", err="-o needs a value")
    expect(2, "render", "tone.patch", "--out", "x.wav", err="unknown option '--out' (options: -d, --tail")
    expect(2, "render", "tone.patch", "--bits", "24bit", err="--bits takes 16, 24 or 32")
    for window in ["0", "8x"]:
        expect(2, "render", "tone.patch", "--stats", window, err="--stats takes a positive window")

    # A file that cannot be read says why, and names its neighbour.
    expect(1, "check", "tone", err="no such file (did you mean 'tone.patch'?)")
    expect(1, "check", "nowhere/x.patch", err="no such file\n")
    expect(1, "check", ".", err="it is a directory")
    expect(0, "render", "tone.patch", *short, "-o", "take.wav")
    expect(1, "check", "take.wav", err="it is not a text file")
    expect(0, "check", "song.trk", out="1 rows")
    expect(1, "render", "song.trk", err="is a tracker song, not a patch")

    # A take never lands on a source file.
    expect(2, "render", "tone.patch", *short, "-o", "song.trk", err="over a source file")
    expect(2, "render", "plain.txt", *short, "-o", "./plain.txt", err="over a source file")
    assert (root / "plain.txt").read_text() == text
    expect(1, "render", "tone.patch", *short, "-o", "nowhere/x.wav", err="cannot write 'nowhere/x.wav': No such file")

    expect(1, "plugins", "tone.patch")  # found, but no plugin
    expect(1, "plugins", plugin, "Gian=1", out='"Gain"', err="no param named 'Gian'")

    if "ratsnest play" in expect(0, "--help").stdout:
        expect(1, "play", "song.trk", err="is a tracker song, not a patch")
        for latency in ["256", "256/0", "256/48000x"]:
            expect(2, "play", "tone.patch", "--latency", latency, err="--latency needs frames/rate")
        expect(1, "play", "tone.patch", "--watch", "oo", err="cannot watch 'oo': unknown module or port")

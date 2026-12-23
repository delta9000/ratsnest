"""`check`, `render -d song` and `render -d loop` on small tracker patches."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()


def run(*args, code=0):
    result = subprocess.run([cli, *args], capture_output=True, text=True)
    assert result.returncode == code, (result.stdout, result.stderr)
    return result


def left(path):
    data = path.read_bytes()[44:]
    return struct.unpack(f"<{len(data) // 4}f", data)[::2]


SONG = "track a note cva\npattern p 8 a\n00 | C3 .3\n03 | E3@.3 .8\n07 | G3 1\norder "
# The delay carries the end of one pass into the next.
PATCH = """t = transport {{ bpm: 120, division: 4 }}
song = tracker {{ file: "{file}" }}
t.clock -> song.clock
d = delay {{ time: 40ms, mix: 0.5 }}
v = vca
song.cva1 -> v.in
song.gate1 -> v.cv
v -> d
d -> out
{more}
"""

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "loop.trk").write_text(SONG + "p^2 |: p\n")
    (root / "ends.trk").write_text(SONG + "p p\n")
    loop, ends, midi = root / "loop.patch", root / "ends.patch", root / "midi.patch"
    loop.write_text(PATCH.format(file="loop.trk", more=""))
    ends.write_text(PATCH.format(file="ends.trk", more="e = math { op: mult }\nsong.end -> e.a\n5 -> e.b\ne -> out"))
    midi.write_text(PATCH.format(file="ends.trk", more="m = midi").replace("t.clock ->", "m.gate1 ->"))
    out, long = root / "o.wav", root / "long.wav"

    assert run("check", loop).stdout == "ok\nsong: loops 0:01.000..0:02.000, 16 rows\n"
    assert run("check", ends).stdout == "ok\nsong: 0:02.000, 16 rows\n"
    assert "song: no length (no clock after 0:00.000), 16 rows" in run("check", midi).stdout

    for rate in ("48000", "44100"):
        # One pass, twice over, is what a long render plays from there on.
        run("render", loop, "-d", "loop", "--rate", rate, "-o", out)
        run("render", loop, "-d", "4s", "--rate", rate, "-o", long)
        one, whole, n = left(out), left(long), int(rate)
        assert len(one) == n, len(one)
        assert one + one == whole[2 * n:4 * n]
        assert one != whole[n:2 * n]  # the first pass had another tail in it

        # The file stops on the sample before `end` rises; --tail goes on.
        run("render", ends, "-d", "song", "--rate", rate, "-o", out)
        run("render", ends, "-d", "song", "--tail", "100ms", "--rate", rate, "-o", long)
        song, tail = left(out), left(long)
        assert len(song) == 2 * n and len(tail) == 2 * n + n // 10
        assert max(song) < 4 < tail[2 * n] and tail[:2 * n] == song
        run("render", ends, "-d", "song", "--start", "333ms", "--rate", rate, "-o", out)
        assert left(out) == song[round(.333 * n):]
    # A looping song plays to its first wrap.
    assert "rendered 2.0s" in run("render", loop, "-d", "song", "-o", out).stdout

    assert "no tracker in the patch loops" in run("render", ends, "-d", "loop", "-o", out, code=1).stderr
    assert "has a length" in run("render", midi, "-d", "song", "-o", out, code=1).stderr
    assert "past the end" in run("render", ends, "-d", "song", "--start", "3s", "-o", out, code=1).stderr
    assert "takes no --start" in run("render", loop, "-d", "loop", "--start", "1s", "-o", out, code=2).stderr

"""Package only the example sources and their text dependencies."""
import json
import re
from pathlib import Path

def example(title, seconds, cue, path, *files):
    source = (Path("patches") / path).read_text()
    # Drop the native invocation and listening notes above the program.
    if path.startswith("etudes/"):
        source = source[source.index("t = transport"):]
    # The page has no command line, so drop the native render command too.
    source = re.sub(r"^# \./build/ratsnest render .*\n", "", source, flags=re.M)
    return dict(title=title, seconds=seconds, cue=cue,
                files={"score.patch": source, **{
                    f: (Path("patches") / f).read_text() for f in files}})

master = "lib/master-chain.sub"
print(json.dumps([
    example("Borrowed Downbeat", 22, "At 8 seconds the pluck slips to beat three. Change the first .5 in edits to 0 and compile again to bring it back.", "etudes/talbot.patch"),
    example("First Light", 10, "Two saws drift past each other. Change 110.7hz to 111hz and compile again.", "first.patch"),
    example("Berlin", 32, "Three square waves count to eight. Listen for the slow changes beneath the repeating steps.", "berlin.patch"),
    example("Fifth Mirror", 84, "Twelve slots double as twelve pitches. At 62 seconds the chord plays a rhythm back.", "fifth-mirror.patch", "fifth-mirror.trk", "lib/talbot-net.sub", master),
    example("The Other Staircase", 72, "The pitch rises as the pulses multiply. At 31 seconds, 48 pulses meet in one high E.", "other-staircase.patch", "other-staircase.trk", master)
]))

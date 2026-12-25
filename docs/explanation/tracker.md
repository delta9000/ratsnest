# The tracker: why songs live in a `.trk` file

Writing sound in ratsnest was easy from the start; writing music was hard.
A song with a form used to be a dozen `stepseq` lanes, a tree of `div`
clocks and `switch` tricks, with the melody spread across horizontal arrays
that nobody could read down. The tracker is the answer to that, and its shape
follows from the same rules as the rest of the engine.

The full design is
[`docs/superpowers/specs/2026-10-21-tracker-design.md`](../superpowers/specs/2026-10-21-tracker-design.md).
The format is in [Tracker file format](../reference/tracker-format.md).

## A module and a file, not new syntax

The tracker is an ordinary module, `song = tracker { file: "song.trk" }`.
It reads a separate text file and outputs ordinary signals: `voct`, `gate`,
`vel`, `slide` and seven CV columns per track, plus song-position signals. Nothing
downstream knows a tracker exists, so the notes can drive any module, and a
patch can use two trackers (one for notes, one for the form) or none.

Two other shapes were rejected:

- **A `song { ... }` block in the patch grammar.** Patterns are
  two-dimensional and column-aligned, and the patch grammar is a list of
  statements. Forcing one through the other makes both worse. A separate
  file also keeps the patch about sound and the `.trk` about notes, so a
  change to the melody is a diff in one file.
- **A GUI tracker.** The GUI is shelved, and any future editor would have to
  round-trip through text anyway, because the text is the source of truth.

## Read down the page

Classic trackers put time on the vertical axis and voices in columns, and
that is the one layout where a melody and its harmony line up on screen. The
`.trk` format keeps it: one line per row, `|` between tracks, every value
holds until changed, and empty rows can be left out. A row number is a label,
not a requirement, so a sparse pattern is a few lines.

## Rows per beat is the clock's business

The tracker plays one row per rising edge on its `clock` input. It has no
tempo of its own. That keeps tempo, swing and groove in one place, usually a
`transport`, and lets the same file run at sixteenths, eighths or one row per
four-bar block. A tempo change is a CV column cabled into the transport's
`bpm`.

## Gates that work with any clock

Each new note drops its track's gate for exactly one sample and raises it
again, rather than following the clock's duty cycle. So gate length is the
note's length (until the next note, an `off`, or a `:L` length), the clock
can be a one-sample pulse, and `gateN` can drive `adsr.gate`, `func.trig` or
`lpg.strike` directly. A slur (`~`) changes the pitch with the gate held high.

## Resolved before the audio thread sees it

The whole file is parsed and flattened when it loads: order list, layers,
transposition, chord tones, overlays, ramps and timing offsets all become one
precomputed array of row states. `process()` only counts clock edges and
indexes that array, so the tracker obeys the real-time rule however
elaborate the song is. It is also why every composing feature is a load-time
transform, and why the module's ports never change when you edit the file.

## Composing features earn their place

The features beyond plain rows each remove a kind of copying that made songs
hard to write:

- **Transposition** (`verse^5`) and **sections** let one pattern serve a key
  change.
- **Chord names** (`D3m7`) write a chord in one token, and **chord tones**
  (`from harm`, `t1+12`, or `n1` for the next chord) let one bar of arpeggio
  or bass follow a whole progression.
- **Layers** (`a+b`) and **overlays** (`fill@48`) let short loops and
  one-shot fills sit on a longer pattern without being pasted into it.
- **Free-running layers** (`seven~`) give polymeter without a second
  tracker on a least-common-multiple clock.
- **Scale steps** (`riff^2d`) harmonize or sequence a melody inside its key,
  where a semitone move would leave it.
- **Made patterns** (`back = riff rev`) and **turns** (`riff%4:back`) vary a
  phrase by rule, so a part can answer or echo itself without a second copy
  to keep in step when the first one changes. Rows written on a made pattern
  edit it, so a new ending costs two rows.
- **Lanes**, **note lengths**, **ramps**, **tuplets** (`C4,D4,E4:2`) and
  **sub-row timing** (`x@.15`, `x*3`, `x?.5`) write rhythm and feel in the cell instead of in extra
  patch modules.

What the tracker deliberately does not do is anything a module already does:
there are no pitch or volume effects, no vibrato, no instrument column, and
no per-track polyphony. Patch those (`func` for portamento, `lfo` for
vibrato, `chord` for polyphony) so they stay ordinary, visible cables.

## Notes and form in separate files

A common pattern is two trackers on one `transport`: the notes file clocked
by sixteenths, and a form file clocked by bars or four-bar blocks whose `cva`
columns are section levels, read down like a mix sheet. Those levels are
stepped, so each goes through a `func` slew to become a crossfade. See
[Patch craft](patch-craft.md#writing-a-song-with-tracker) for the habits that
work.

# 3. A song with the tracker

In this tutorial you write a short song: a chord progression, a bassline that
follows the chords, drums, and an arrangement with an intro and a key change.
The notes go in a `.trk` file, read down the page like a tracker; the patch
holds only the sounds. You will use ready-made voices from `patches/lib/`, so
the patch stays short.

You need [2. A sequenced voice](02-a-sequenced-voice.md) behind you. Work in
`patches/mine/`, so the paths to `patches/lib/` below are right.

## Chords first

Create `patches/mine/first-song.trk`:

```text
# first-song.trk -- one row per sixteenth note
track harm  note cva cvb         # 1: root, third, fifth

pattern chords 4x16 harm
1:00 | A3 C4 E4
2:00 | F3 A3 C4
3:00 | C3 E3 G3
4:00 | G3 B3 D4

order chords*2
```

Read it from the top:

- `track harm note cva cvb` declares track 1, named `harm`, whose cells hold
  three values: a note, and two more pitches in its `cva` and `cvb` columns.
  That is a three-note chord on one track.
- `pattern chords 4x16 harm` is a pattern of four bars of sixteen rows, for
  the `harm` track. Rows are labelled `bar:row`, so `2:00` is the first row of
  bar 2. Rows you do not write are empty, and every value holds until
  changed, so each chord lasts a bar.
- `order chords*2` is the arrangement: play `chords` twice, then stop.

Now create `patches/mine/first-song.patch`:

```text
clk  = transport { bpm: 120, division: 4 }
song = tracker { file: "first-song.trk" }
clk.clock -> song.clock

pad = sub { file: "../lib/poly-pad.sub", n: 3, cutoff: 700hz,
            attack: 0.4, release: 1.2 }
song.harm.voct -> pad.p1
song.harm.cva  -> pad.p2
song.harm.cvb  -> pad.p3
song.harm.gate -> pad.gate

pad -> out.in : 0.8
```

The tracker plays one row every time its `clock` rises. The transport's
`clock` output pulses once per sixteenth, so one row is a sixteenth note.
In tutorial 2 the `stepseq` took `clk.gate` instead, because a step
sequencer's gate follows its clock down, and a one-sample pulse would make
one-sample notes. The tracker holds each note until the next one, so it can
take either; the pulse is the usual choice.
The tracker's outputs are named by track: track `harm`'s note is
`song.harm.voct`, its gate `song.harm.gate`, its extra columns
`song.harm.cva` and `song.harm.cvb`.

`pad` is a subpatch: `lib/poly-pad.sub` is a whole polyphonic pad (an
oscillator pair, a filter and an envelope per voice) behind a few inputs.
`n: 3` gives it three voices, and `p1`, `p2`, `p3` set their pitches.
[Subpatch library](../reference/subpatch-library.md) lists every input of
every shipped voice.

Render it:

```sh
mise run render -- patches/mine/first-song.patch -d 18s -o song.wav --stats 2s
```

You hear four chords, twice, and then the song ends: without a loop point,
the tracker stops after its last row and the pad releases.

## A bassline that follows the chords

You could write a bass part for every chord, but there is a shorter way. Add
a second track, declared as reading the first:

```text
track harm  note cva cvb         # 1: root, third, fifth
track bass  note vel from harm   # 2: plays harm's chord tones
```

and one bar of bassline, after the `chords` pattern:

```text
pattern line 16 bass
00 | t1-24 .9
03 | t1-12 .6
06 | t1-24 .8
10 | t3-24 .7
12 | t2-12 .6
14 | off
```

`from harm` lets the bass's cells say `t1`, `t2` and `t3`: the root, third
and fifth of whatever chord `harm` is playing on that row. `t1-24` is the
root two octaves (24 semitones) down. The second value in each cell is the
velocity, 0 to 1. `off` ends the note. In a one-bar pattern the row number is
enough, counted from `00`.

The bass pattern is one bar long and the chords are four, so layer them.
Change the order line to:

```text
order chords+line*2
```

`chords+line` plays both at once. The first pattern sets the length, and
`line` loops inside it, so the same bar of bass plays under all four chords
and follows each one. The `*2` repeats the whole group.

In the patch, add a bass voice:

```text
bass = sub { file: "../lib/synth-voice.sub", cutoff: 300hz, env_amt: 1500hz,
             decay: 0.25, sustain: 0.3, release: 0.08 }
song.bass.voct -> bass.voct
song.bass.gate -> bass.gate
song.bass.vel  -> bass.vel
bass -> out.in : 0.5
```

Render again.

## Drums from lanes

Add two drum tracks to the `.trk`, after `bass`:

```text
track kick  note                 # 3
track hat   note vel             # 4
```

and a one-bar beat:

```text
pattern beat 16 kick hat
lane kick x... x... x... x...
lane hat  ..9. ..9. ..9. 5.9.
```

A `lane` writes one row per character: `x` is a hit, `.` is nothing, and a
digit 1 to 9 is a hit at that velocity (9 is loudest). Spaces are only there
to make the beats readable.

In the patch, add the kit voices:

```text
kick = sub { file: "../lib/kit/kick.sub" }
song.kick.gate -> kick.trig

hat = sub { file: "../lib/kit/hat.sub", decay: 0.1 }
song.hat.gate -> hat.trig
song.hat.vel  -> hat.accent

kick -> out.in : 0.6
hat  -> out.left : 0.15
hat  -> out.right : 0.2
```

and add the beat to the order: `order chords+line+beat*2`. Render again.

## An arrangement

A song needs more than one section. Replace the `order` line with named
sections and a longer order:

```text
section intro chords
section verse chords+line+beat

order intro verse*2 verse^5 verse
```

`section` gives a layer group a name. The order now plays the chords alone,
then the full verse twice, then the verse transposed up five semitones (`^5`),
then the verse in the original key. The bass follows the transposed chords
by itself, because it reads them.

Render the whole song, with four seconds more for the last notes to die away,
and listen to the form:

```sh
mise run render -- patches/mine/first-song.patch -d song --tail 4s -o song.wav --stats 4s
```

The `--stats` timeline shows a quieter intro for the first eight seconds and
the song ending at forty.

## Mix and master

Each part has been going straight to `out`. A finished song goes through a
mastering chain. Delete all five `-> out...` cables, and add these
lines, which send every part through `lib/master-chain.sub` instead:

```text
master = sub { file: "../lib/master-chain.sub", key_bus: 0.3 }
kick -> master.side_l : 0.9
kick -> master.side_r : 0.9

kick -> master.in_l : 0.9
kick -> master.in_r : 0.9
hat  -> master.in_l : 0.2
hat  -> master.in_r : 0.3
bass -> master.in_l : 0.7
bass -> master.in_r : 0.7
pad  -> master.in_l : 0.45
pad  -> master.in_r : 0.45
master.l -> out.left
master.r -> out.right
```

The chain is a DC blocker, an EQ, a glue compressor, a stereo widener, a
soft clipper and a true-peak limiter. The compressor listens to its key
inputs, `side_l` and `side_r`, not to the music it compresses. Cabling the
kick there makes the whole mix dip a little on every kick, the familiar
dance-music pump. `key_bus: 0.3` mixes some of the bus itself into the key,
so a loud passage with no kick is compressed too. With nothing on the key and
`key_bus` at its default of 0, the compressor would never act.

To see it work, play the song and watch the compressor's gain reduction, in
dB, in the status line:

```sh
mise run play -- patches/mine/first-song.patch --watch master.glue.gr
```

It reads 0 through the intro, which has no kick and is too quiet to trigger
the compressor, then jumps to about 7 on each kick.

Press Ctrl-C, render it with `--stats` as before, then try raising every
level into the master: the louder it gets, the harder the limiter works, and
the true peak stays under 0 dBTP. Put the levels back afterwards.

## Edit it while it plays

The song stops after forty seconds, and saving does not restart it. To give
yourself time, loop it first: add `|:` before `verse*2`, and the song repeats
from there forever.

```text
order intro |: verse*2 verse^5 verse
```

```sh
mise run play -- patches/mine/first-song.patch
```

While it plays, change a chord in the `.trk` (try `F3 A3 D4` in bar 2) and
save. The tracker reloads the file and keeps its place in the song. Then
change a velocity in the hat lane.

## What you have

With those last edits undone, your files should match
`patches/tutorial/first-song.patch` and `first-song.trk`. You have:

- written chords, a bassline and drums as a `.trk` file,
- reused one bar of bass across a progression with chord tones,
- layered patterns, named sections, and transposed a section,
- built a song from shipped subpatches and mastered it.

The tracker does a great deal more: note lengths, overlays for fills,
polymeter, swing and ratchets. All of it is in
[Tracker file format](../reference/tracker-format.md), and
[The tracker](../explanation/tracker.md) explains why it is built this way.
To give this song section levels, channel strips and sends, continue with
[Arrange and mix a song](../how-to/arrange-and-mix-a-song.md).
Next, [4. A patch that plays itself](04-a-patch-that-plays-itself.md) makes
music with no score at all.

# Arrange and mix a song

How to turn a tracker song into an arranged, mixed piece: section levels
from a second tracker, a channel strip per part, a kick pump, a reverb send,
and a mastering chain keyed by the kick. It starts where
[tutorial 3](../tutorials/03-a-song-with-the-tracker.md) ends. The finished
example is `patches/tutorial/arranged-song.patch` with
`arranged-song-form.trk`; the shipped subpatches it uses are in
[Subpatch library](../reference/subpatch-library.md).

## 1. Put the form in its own tracker

Keep notes in one `.trk` and levels in another. The notes file runs one row
per sixteenth; the form file runs one row per bar, with one `cva` column per
part, read down like a mix sheet:

```text
# song-form.trk -- one row per bar, one column per part's level
track drums cva    # 1
track bass  cva    # 2
track pad   cva    # 3
track verb  cva    # 4: reverb send

pattern form 5x4
#      drums | bass | pad  | verb
1:00 | 0     | 0    | .8   | .6       # intro: pad alone, wet
2:00 | .9    | .8   | .6   | .3       # verse
3:00 | 1     | .9   | .5   | .25      # verse 2
3:03 | .     | .    | .5>  | .25>     # ramp into the key change
4:00 | 1     | .9   | .9   | .5       # key change: the pad blooms
5:00 | 1     | .9   | .6   | .3       # last verse
5:03 | .6    | .5   | .4   | .6       # last bar: thin out, wetter

order form
```

Make the form as long as the song's order list (here 20 bars: intro, verse,
verse, verse^5, verse). `.` leaves a value unchanged; a trailing `>` ramps
it, one step per row, to the next value written in that column.

Clock both trackers from one `transport`, so they cannot drift apart:

```text
clk  = transport { bpm: 120, division: 4 }
song = tracker { file: "song.trk" }
form = tracker { file: "song-form.trk" }
clk.clock -> song.clock
clk.bar   -> form.clock
```

For four-bar rows, clock the form from `clk.bar` through `div { by: 4 }`.
If every order step of the notes is one section, `song.step_trig -> form.clock`
gives one form row per step instead.

### Or: put the faders in the sections

A form file counts bars on its own, so inserting four bars of verse in the
notes means inserting four rows in the form. To make the two impossible to
misalign, keep the levels in the notes file as one-row patterns and layer one
into each section. A track without `note` carries four levels, and a one-row
layer holds for as long as its section lasts:

```text
# in song.trk
track mixa vel cva cvb cvd      # drums, bass, pad, reverb send

#             drums bass pad verb
pattern mix_intro 1 mixa
0 |           0     0    .8  .6
pattern mix_verse 1 mixa
0 |           .9    .8   .6  .3
pattern mix_big 1 mixa
0 |           1     .9   .9  .5
pattern mix_build 64 mixa       # as long as its section, so it can ramp
00 |          .9    .8   .6  .3
48 |          .     .    .6> .3>

section intro chords+mix_intro
section verse chords+line+beat+mix_verse
section build chords+line+beat+mix_build
section big   chords^5+line+beat+mix_big

order intro verse*2 build big
```

Here `mixa` is the file's fifth track, so the faders are `song.vel5`,
`song.cva5`, `song.cvb5` and `song.cvd5`, and each goes through step 2's slew
like a form column. `vel` takes 0..1, which is all a level needs. The ramp in
`mix_build` runs to the next value written on that track, the first row of
`big`. A second track, `mixb`, gives four more parts.

| Use | When |
|---|---|
| one-row fader patterns | Levels belong to sections. You are still reordering, repeating or resizing them. |
| a form file | Levels move across section lines or differ between two passes of the same section, or you want the whole mix as one sheet. |

The two mix: a section-level fader times a slow form column through a `math
{ op: mult }`.

## 2. Slew each level

Tracker values step. Run each form column through a `func` with no trigger,
which slews toward its input, so a change becomes a fade:

```text
drums_lvl = func { rise: 0.3, fall: 0.3 }
pad_lvl   = func { rise: 1.5, fall: 1.5 }
form.drums.cva -> drums_lvl.in
form.pad.cva   -> pad_lvl.in
```

The `rise` and `fall` times are seconds per full swing: short for drums
that should land on the bar, long for a pad that should swell.

## 3. Give each part a channel strip

`lib/strip.sub` is a mixer channel: a fader (`level` times `gain`), a `duck`
input, a pan, and a post-fader effects send. Strips sum straight into the
master, so a song needs no `mix` module and has no limit on parts.

```text
bass_s = sub { file: "../lib/strip.sub", gain: 1.6 }
bass -> bass_s.in
bass_lvl -> bass_s.level

hat_s = sub { file: "../lib/strip.sub", gain: 0.45, pos: 0.3 }   # panned right

pad_s = sub { file: "../lib/strip.sub", gain: 1.1, send_gain: 1 }
pad -> pad_s.in
pad_lvl -> pad_s.level
verb_lvl -> pad_s.send          # the form rides the send amount too
```

Set `gain` once, by ear and by measurement (step 6), and let the form move
`level`.

## 4. Duck the bass and pad under the kick

`lib/duck.sub` turns a trigger into a gain that dips to `depth_db` and
recovers. Feed it the kick's gate and cable it into each strip's `duck`:

```text
pump_bass = sub { file: "../lib/duck.sub", depth_db: -6 }
pump_pad  = sub { file: "../lib/duck.sub", depth_db: -2 }
song.kick.gate -> pump_bass.trig
song.kick.gate -> pump_pad.trig
pump_bass -> bass_s.duck
pump_pad  -> pad_s.duck
```

The dip is relative, so it stays 6 dB whatever level the form sets. One duck
per depth.

## 5. Add a send effect and the master

The strip's `fx` output is post-fader and post-duck. Feed a reverb from it,
and return the reverb into the master:

```text
room = reverb { model: hall, decay: 0.7, mix: 1 }
pad_s.fx -> room.in_l
pad_s.fx -> room.in_r

master = sub { file: "../lib/master-chain.sub", key_bus: 0.3 }
kick -> master.side_l : 0.9           # the kick keys the glue compressor
kick -> master.side_r : 0.9
bass_s.l -> master.in_l
bass_s.r -> master.in_r
pad_s.l  -> master.in_l
pad_s.r  -> master.in_r
room.out_l -> master.in_l : 0.5
room.out_r -> master.in_r : 0.5
master.l -> out.left
master.r -> out.right
```

Every strip's `l`/`r` sums into `master.in_l`/`in_r`. The master's
compressor listens only to `side_l`/`side_r` and to `key_bus` of the bus
itself; with neither it never acts. `key_bus` keeps it working in sections
without a kick. For a louder club master, use `lib/club-master.sub` the same
way.

## 6. Measure each section

Render with the stats window set to a section, and a tap on every strip:

```sh
mise run render -- song.patch -d song --tail 4s -o song.wav --stats 8s \
    --tap kick=kick_s --tap bass=bass_s --tap pad=pad_s
```

Each tap prints its loudness per section, before the master. Read across a
row to balance parts within a section; read down a column to check that the
form does what you meant (the pad louder at the key change, the drums
absent in the intro). Adjust `gain` for balance, the form for shape, and
render again. For streaming, aim near −14 LUFS integrated and set
`ceiling: -1` on the master (its default is −0.4 dBTP); the master's
`makeup` input sets how hard the mix hits the limiter.

## See also

- [Patch craft](../explanation/patch-craft.md): mastering choices, the
  arrangement habits that read as composed, and "Writing a song with
  tracker".
- `patches/tracker/glasshouse.patch` and `undertow.patch`: full songs built
  this way, with more parts and sends.

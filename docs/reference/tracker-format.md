# Tracker file format (`.trk`)

A `.trk` file is a song as plain text: tracks, named patterns of rows, and
an order list. The [`tracker`](modules.md#tracker) module reads it and turns
each track into ordinary signals, cabled by the track's name
(`song.kick.gate`, `song.lead.voct`) or its number (`voctN`, `gateN`, `velN`,
`cvaN`, `cvbN`, `cvdN`, `cveN`..`cvhN`, `slideN`). Everything here is resolved
when the file loads; the module's ports never change. The
[cheat sheet](#cheat-sheet) has the whole notation on one screen. A first song,
step by step: [Write a song with the tracker](../tutorials/03-a-song-with-the-tracker.md).

## Example

```text
# song.trk -- one row per sixteenth
track kick  note            # 1: song.kick.gate, or song.gate1
track bass  note vel        # 2: song.bass.[voct, gate, vel]
track harm  note cva cvb    # 3: root, third, fifth as v/oct

pattern beat 16 kick        # one bar, loops under longer patterns
00 | x
04 | x
08 | x
12 | x

pattern verse 64 bass harm  # four bars; step length comes from here
00 | D2  .9     | D3  F4  A3
08 | off        | .
16 | Bb1        | Bb2 D4  F3
32 | F2         | F3  A4  C4
48 | C2         | C3  E4  G3
62 | ~D2                         # slur: new pitch, no re-attack

order verse*2               # order lines add up
order |: verse+beat*3       # '|:' = loop point; without one the song ends
```

## Cheat sheet

One statement a line; `#` at the start of a word starts a comment. Names are
lowercase (`a-z`, `0-9`, `_`); tracks come before the first pattern.

```text
track <name> <fields> [len L] [late D] [from a[,b]]   fields: note vel cva cvb cvd cve cvf cvg cvh
key <root> <scale>                      key D dorian
pattern <name> <rows> [tracks]          rows: 64, 4x16 (bars), 3x14+18
pattern <name> = <source> <operations>  rev ^N ^Nd rot late to drop vel len rows rep pad only inv rekey stretch
[row] | cell | cell                     one cell per track; row: 12 or bar:row 1:12
lane <track> x..x 9.0_                  hits, one character a row
lane <track>.<field> 0.3a               values, one character a row
section <name> <layers>                 a named layer group
order <entries>                         what plays, in order; lines add up
```

| In a cell | Means | See |
|---|---|---|
| `C4` `Cs4` `Bb3` `.25` | new note (a number is v/oct, A3 = 0) | [Notes and values](#notes-and-values) |
| `x` | new note at the held pitch | |
| `~D4` | slur: new pitch, no re-attack | [Slides](#slides) |
| `off` or `===` | note off | |
| `.` or `-`, any number of them | nothing here: what was there holds | |
| `C4+7` `E4-14c` `C4+5/4` | offset in semitones, cents, a ratio | [Tuning](#tuning) |
| `D3m7` | a chord over `note cva cvb cvd` | [Chord names](#chord-names) |
| `t1`..`t4`, `t5`..`t8`, `t` | tones of the first `from` track, of the second, the whole chord | [Chord tones](#chord-tones) |
| `n1`..`n8`, `n` | the same, of the next chord | [The next chord](#the-next-chord) |
| `C4:2` | length in rows | [Note length](#note-length) |
| `x@.25` `x@-.25` | late, early, in parts of a row | [Sub-row timing](#sub-row-timing) |
| `x*3` `x?.5` | ratchet, chance | [Sub-row timing](#sub-row-timing) |
| `C4,D4,E4:2` | tuplet over two rows | [Tuplets](#tuplets) |
| `.2>` (a value) | ramp to the field's next value | [Ramps](#ramps) |
| `a`..`z` (a cv value) | 10..35, except `n` and `t` | [Drum lanes](#drum-lanes) |
| `_` | empties what came with a copy | [Patterns from patterns](#patterns-from-patterns) |

| In a layer | Means | See |
|---|---|---|
| `a+b` | together; the first sets the step's length | [The order list](#the-order-list) |
| `a^5` `a^2d` | up 5 semitones, 2 scale steps | [Transpose](#transpose), [Scale steps](#scale-steps) |
| `a>3` | 3 rows later, wrapping round | [Shifted layers](#shifted-layers) |
| `a@8` `a@2:00` `a@-4` | once, from that row; from 4 rows before the step | [Overlays](#overlays) |
| `a@8!` | the same, silencing the layers under it | [Overlays](#overlays) |
| `a~` `a~0` | loops across steps; coming in on its row 0 | [Free-running layers](#free-running-layers) |
| `a%4` `a%4:b` `a%8:-` | every 4th pass only; `b` on those; a rest on every 8th | [Every Nth pass](#every-nth-pass) |

| In `order` only | Means |
|---|---|
| `a+b*3` | the whole group three times |
| `(a b)^2*3` | a run of entries, transposed and repeated |
| `\|:` | the loop point |

A note's suffixes go in any order, and so do a layer's marks, before the `*N`.
A mark given twice is an error; `^2d^5` is two marks.

## Declarations

### Tracks

`track <name> <fields>` declares tracks 1..16 in order (the patch cables them
by [name](modules.md#tracker)), before the first pattern. The fields are what
its cells hold, in the order they are written there: `note`, `vel`, and the
value columns `cva`, `cvb`, `cvd`, `cve`, `cvf`, `cvg`, `cvh`.
`note cva cvb cvd` carries a four-note chord on one track. Three options may
follow: [`len`](#note-length), [`late`](#late-and-early-tracks) and
[`from`](#chord-tones).

### Patterns and rows

`pattern <name> <rows> [tracks]` (1..1024 rows, or [bars](#bars)) over the
listed tracks (default all). Rows are `[n] | cell | cell`; a row number is
optional (decimal, increasing) and rows never written are empty, so patterns
can be sparse. Cells hold whitespace-separated field tokens; trailing ones may be
omitted; `#` after a space starts a comment.

### Notes and values

Note tokens: `C4`, `Cs4`, `Bb3` (the DSL's spelling, always v/oct with A3 = 0,
octaves 0..9) or a number in v/oct = new note; `x` = new note at the held
pitch; `~D4` = slur (pitch change, no re-attack); `off`/`===` = note off;
`.`, `...`, `-`, `---` = empty. Values fill the track's fields in declared
order, so a `note vel` cell is `C4 .8`, never `.8 C4`. `vel` is a number in
0..1 (1 until first written); the cv columns take numbers or note names (0
until written). Note names are uppercase. **Every value holds until changed.**

### Chord names

`D3m7` in the note field writes the root there and the chord's other notes to
the track's `cva`, `cvb` and `cvd`, exactly as if spelled out, so `^N`,
`t1`..`t4` and copies treat it the same. The octave is always written, and a
digit never follows it: `G2dom7`, not `G27`. The cell's other values go to the
fields that are left, in order:

```text
track harm note vel cva cvb cvd
pattern p 4 harm
| D3m7 .8          # D3 .8 F3 A3 C4
| ~G2dom7:2        # suffixes and slurs work as on a note
```

Notes in semitones above the root:

| Name | Notes | Name | Notes | Name | Notes |
|---|---|---|---|---|---|
| `maj` | 0 4 7 | `maj6` | 0 4 7 9 | `dom7sus4` | 0 5 7 10 |
| `m` | 0 3 7 | `m6` | 0 3 7 9 | `dom7b9` | 0 4 10 13 |
| `dim` | 0 3 6 | `dom7` | 0 4 7 10 | `dom7s9` | 0 4 10 15 |
| `aug` | 0 4 8 | `maj7` | 0 4 7 11 | `add9` | 0 4 7 14 |
| `sus2` | 0 2 7 | `m7` | 0 3 7 10 | `dom9` | 0 4 10 14 |
| `sus4` | 0 5 7 | `mmaj7` | 0 3 7 11 | `maj9` | 0 4 11 14 |
| `pow` | 0 7 | `m7b5` | 0 3 6 10 | `m9` | 0 3 10 14 |
| | | `dim7` | 0 3 6 9 | `dom13` | 0 4 10 21 |

Ninth chords other than `add9`, and `dom13`, leave out the fifth. Columns left
over take the chord's notes again an octave up, so a triad on four columns
doubles its root (`C3maj` is C3 E3 G3 C4) and `pow` its root and fifth. More
notes than the track has columns is an error. All of the track's `cva`, `cvb`
and `cvd` are chord columns here; levels belong in `vel` or `cve`..`cvh`,
which a chord never touches.

### Tuning

A note name takes an offset, in `note` and the cv columns: whole semitones
(`C4+7`), cents (`E4-14c`, `C4+1.5c`) or a frequency ratio (`C4+5/4` is a 5/4
above C4, `C4-3/2` a 3/2 below), up to four octaves. The result is a written
pitch, so `^N` and `^Nd` move it and it keeps its cents. This is how to write
a just chord: `| C4 C4+5/4 C4+3/2`. As bare numbers in cv columns the same
pitches would stay put under `^N`. A chord name takes no offset.

### Slides

Output `slideN` is 1 while track N's sounding note was slurred into (`~D4`)
and 0 otherwise, so portamento can follow the slurs themselves rather than a
flag column; it stays right when a pattern is turned round with `rev`.

### Key

`key <root> <scale>` names the scale that `^Nd` steps through, for the
patterns written after it. The root is a note without an octave (`E`, `Fs`,
`Bb`); the scale is `major`, `minor`, `dorian`, `phrygian`, `lydian`,
`mixolydian`, `locrian`, or its semitones rising from 0
(`key A 0 2 3 5 7 8 11`). Optional; the first one comes before the first
pattern, and a later one changes the key for what follows. It changes no note
by itself.

### The order list

`order` lists what plays, one entry after another; several `order` lines add
up. An entry is

- `name`: a pattern or a [section](#sections), once.
- `a+b`: layers. The first sets the step's length and the others loop inside
  it. A longer one is an error, not a silent cut, so list the longest layer
  first. Layers may not share tracks.
- `a+b*3`: the whole layer group three times (up to 4096), so `*N` goes last.
  Each repeat is its own `step`.
- `(verse chorus*2)*3`: a run of entries, repeated. Groups nest and may span
  `order` lines. `(verse chorus)^3*2` also adds 3 semitones (`^2d`: scale
  steps) to every entry in it, on top of its own `^N`, as a section's `^N`
  does; chord tones follow their source.
- `|:`: the loop point, once, before an entry and outside any group. Without
  it the song ends.

A song is at most 65536 rows.

## Composing features

All resolved when the file loads; the ports never change. Cells first, then
patterns, then the order list.

### Note length

`track hat note len 1` makes every note sound one row; or per cell, `C4:3`,
`x:2`, `~D4:4`. Fractions work (`C4:.5`, `C4:1.5`, `len .5`): any length over
0 up to 4096. The gate drops L rows after the note starts, so a late note
keeps its length, unless another note, slur or `off` on that track comes
first. Rows are song rows, so a looping layer's note can ring into the next
step. With no length a note holds until one of those.

### Tuplets

`C4,D4,E4:2` spreads its notes evenly over the cell's length, here a triplet
over two rows; without a `:L` they share one row, whatever the track's `len`.
No spaces; 2 to 16 of any note token (`C4`, a number, `x`, `~D4`, `t2+12`),
`off` for a rest, or `.` to hold the note before: `C4,.,E4` is a shuffle.
Chord names and a bare `t` do not go in one. Suffixes come once, at the end,
and are the whole tuplet's: `@D` moves it, `?P` rolls once for all its notes,
and `*N` is an error (write `x,x,x`). The cell's values land with the first
note. The next note, slur or `off` on the track cuts what is left of it, and
the row after holds the last pitch. `^N`, `^Nd`, `inv`, `rekey` and `stretch`
treat each note like any other. Chord tones all read the tuplet's own row.

```text
pattern fill 4 lead snare
00 | C4,D4,E4:2 .8 | x,x,x:2 .7   # three in the time of two rows
02 | G4,.,F4       | x*4:.5       # long, short; a tight roll
```

### Sub-row timing

These are suffixes on a note token, in any order with `:L`. `C4@.25` lands the
row's change (pitch, gate, values) a quarter of a row late, `C4@-.25` a
quarter early, in the row before it (flams, laid-back or pushed hits, per-note
swing; between -1 and 1), and `off@.5` cuts a note mid-row. `x*3` ratchets:
three hits spread evenly over the rest of the row (1..16), each held until the
next, or with a length under a row for that share of its slot: `x*4:.5` is a
staccato roll. `x?.5` sounds half the time; a miss keeps the gate low until
the track's next note or `x`. The draws come from config `seed` (default 1),
so renders repeat; rising `reset` rewinds them, while a looping song draws
fresh each pass. `*N`/`?P` go on notes and `x`, not slurs or `off`. Fractions
are of a row's length as measured off the clock (the row two back, which is
the row's own length on a straight grid and under `transport` swing), so they
follow tempo; the first two rows after load land on their edge.

```text
pattern roll 16 snare hat
00 | x        | x
02 | .        | x?.6         # ghost hats, different every pass
04 | x@.15    | x*2          # a laid-back snare; a hat ratchet
12 | x*4      | x*3@.5       # a snare roll into the next bar
```

An early note at the song's first row, or on the first row after a `reset`,
has no row before it and sounds on the edge. The first row after `|:` does
sound early each time the song wraps. A note never overtakes the one before it
on its track: at the earliest it lands with it, and replaces it. In the first
two rows after load, with no row measured yet, a length ending inside a row
lasts to the row's end and a tuplet or ratchet plays its first note.

Worked: `patches/tracker/rollcall.patch`.

### Late and early tracks

`track snare note vel late .08` plays everything the track does (notes,
`off`s, values, the ends of lengths) that part of a row late; `late -.05` is
early. Track, copy (`late D`) and cell (`@D`) add up. A sum of a whole row or
more, either way, is an error: write the note on the next row instead. `*N`
spreads over the row left after the cell's own `@`, then the track moves it as
it is.

### Ramps

A trailing `>` on a `vel` or cv value (`.2>`, `A3>`) glides linearly, one step
per row, to the next value written in that field on that track, in this
pattern or a later one. If the pattern repeats first, the ramp carries on:
with `| .2>` in `up` and `| .8` in `top`, `order up*4 top` is one climb over
four passes. Still open at the end of a song with a `|:`, it lands on the
value at the loop's start, at the wrap; otherwise it is an error that none
follows. Within a pattern that value cannot be a chord tone. Still stepped per
row: slew with `func` for a smooth fade.

### Chord tones

`track arp note vel from harm` names an earlier track with `note` (and any of
`cva`, `cvb`, `cvd`) as its source. It may name two: with `from root,harm`,
`t1`..`t4` read `root` and `t5`..`t8` read `harm`. In `arp`'s cells `t1`,
`t2`, `t3`, `t4` are harm's resolved note, cva, cvb, cvd on that song row
(after harm's `^N`), with an optional offset (semitones, cents or a ratio:
`t1+7`, `t1-14c`, `t1+5/4`) and length: `| t1+12 .8`, `| ~t4-12:2`. They work
in the note field (a note; `~t2` slurs) and in the cv columns. One 16-row riff
then loops under every chord: `order chords+arp`.

### Whole chords

A bare `t` in the note field copies the (first) source's whole chord: `t1` to
`note`, `t2`..`t4` to `cva`, `cvb`, `cvd`, for each of those the source has.
The track must have them too. An offset moves every note, and the cell's other
values go to the fields that are left:

```text
track harm note cva cvb cvd
track stab note vel cva cvb cvd len 1 from harm
pattern comp 8 stab
2 | t .8
5 | t+12 .5
```

### The next chord

`n1`..`n4` (`n5`..`n8` for a second source, bare `n` for the whole chord) read
like the `t` tones, but from the source's next chord: its first later note,
slur or `x` on which `note`, `cva`, `cvb` or `cvd` differs from now, in
whichever pattern or section that is. A chord struck again is not a change,
nor is a value written without a note. At the song's end they look round the
`|:` loop; with no change to come they read the current chord. `| n1-1` is a
bass note leading into the next root, `| n` a stab that anticipates the chord.

### Drum lanes

Inside a pattern, `lane kick x... x... x..x x.0.` writes one row per character
from row 0 (spaces ignored): `.` empty, `x` hit, `1`–`9` hit at vel n/9 (if
the track has `vel`), `0` off, `_` empties a cell that came with a copy.
`lane brk.cva 0.3. a.2.` writes one value field instead: `0`–`9` then `a`–`z`
are 0..35, for slice or degree numbers (`lane brk.vel` reads `0`–`9` as
ninths), and `_` empties that field of a copy. A row cell takes the same
letters in its `cva`..`cvh` fields: `| x a` is slice 10, `a>` ramps from it.
`n` and `t` are chord tones there: write 23 and 29. Lanes and row lines mix;
writing the same cell twice is an error. A hit lane's track takes note
suffixes, for all its hits: `lane snare@.1?.8 ....x...` (`@D` also moves its
`0`s).

### Bars

`pattern verse 4x16 bass harm` is four bars of 16 rows (64). Its row labels,
and `@R` overlays over it, may then be `bar:row`, bar from 1 and row from 0:
`3:06` is row 38. Plain numbers still work. Bars of different sizes are joined
by `+`: `pattern odd 3x14+18 bass` is three bars of 14 rows and one of 18, and
`4:17` is its last row. A plain `64` has no bars. In a layer group the bars
are those of the first looping layer that has bars and the step's length, so
`tempo+verse+fill@4:00` counts in `verse`'s.

### Patterns from patterns

`pattern <name> = <source> <operations>` copies an earlier pattern and applies
the operations left to right. The result is an ordinary pattern: `^N`, `@R`,
`~`, sections and further `=` all work on it. Rows or lanes written below it
edit the copy field by field: what a cell writes replaces what was copied
there and the rest stays, `_` in the note field empties the cell and `_` in a
value field that field, so "the same phrase with a new ending" is a copy and
two rows.

| Operation | Effect |
|---|---|
| `rev` | Plays it backwards. Whole notes flip: each keeps its length and starts where it used to end (on the first of the rows it sounded in, so a `:.5` hit stays on its row), slurs stay slurs, ramps run the other way, a tuplet's notes run backwards. A ramp must end inside the pattern. |
| `^N`, `^Nd` | Transposes by N semitones or N scale steps, moving what the same mark moves in the order list. It also goes on the source's name: `low = theme^-12 rev`. Scale steps move written notes only, not chord tones. |
| `rot N` | Moves everything N rows later (earlier if negative), wrapping round. |
| `late D` | Moves everything D of a row later, or earlier if negative (-1 to 1): `late .1`. It adds to each cell's own `@`. |
| `to <track>` | Puts the pattern on another track, which must declare every field the pattern writes, and the same `from` if it uses chord tones. A pattern of several tracks takes as many names, in its order: `to a,b`. |
| `drop <field>[,f]` | Leaves out those value fields (`vel`, `cva`..`cvh`), so that a chord riff can go to a bass track without them: `bassline = riff drop cva,cvb to bass`. |
| `vel G` | Multiplies every velocity by G (0..1). A note with none written counts as 1. |
| `len N` | Makes every note N rows long (over 0, up to 4096; `len .5`), and spreads every tuplet over N. A copy keeps its source's lengths, not the new track's `len`, so this is how an echo of a long tune is cut short. |
| `rows A..B` | Keeps rows A to B, both included, as a shorter pattern. `bar:row` works. |
| `rep N` | N times end to end, to at most 1024 rows. |
| `pad N` | Adds empty rows at the end, up to N rows in all, or up to `BARSxROWS` (`pad 4x16`). A last note with no length rings through them. |
| `only <track>[,b]` | Keeps those tracks, in the order given. |
| `inv <note>` | Turns the tune upside down around that note: by scale steps if the source has a `key`, else by semitones. |
| `rekey` | Moves the tune to the `key` now in force, note for note by scale degree, to the nearest root: the same theme in the minor. A note outside the old scale stays as far from the root if the new scale has it there (B in C minor is still B in C major), else as far from the scale note below. |
| `stretch N` | N times slower (2..16): augmentation. Ramps still move every row. |

```text
pattern back  = riff rev
pattern ghost = riff rot 3 to echo vel .5   # a quiet canon on track `echo`
pattern long  = riff^2d rep 4 pad 5x16      # four times a third up, then a bar's rest
```

A copy keeps its source's bars where they still fit. `rep` repeats them,
`pad N` goes on in bars like the last one, `rows` keeps those it leaves whole,
`rev` reverses their order, and `stretch 2` makes two bars of each.

Each copied note carries the pitch and values it held in the source, so an `x`
or a missing `vel` survives being moved. A note nothing ends lasts until the
next note or the pattern's end, and `rev` flips that whole span, so give drum
tracks `len 1` if their hits should mirror row for row. Row 0 then lands on
the last row; `rev rot 1` keeps hits on the beat on the beat. `rev` rounds
away the `@D` of an `off`. `rot` wraps a tail round to the start; `len` first
if it should not. `inv` and `rekey` need written notes, not chord tones. A
copy also stays in the key its source was written in, for `^Nd` and `inv`,
until `rekey` moves it.

### Transpose

`^N` transposes a layer in the order list: `order verse verse^5 bass^-2+beat`
(semitones, ±48). It moves the note field and any cv value written as a note
name; plain numbers in cv columns stay put, since they are levels.

### Scale steps

`riff^2d` moves a layer (or a section) N steps along its key's scale instead
of N semitones, so it stays in the key: `riff+harm^-2d` is a harmony in
thirds, `order riff riff^1d riff^2d` a rising sequence. It moves the same
values `^N` does. A note outside the scale keeps its distance from the scale
note below, and a detuned one (`E4-14c`) counts as its nearest semitone and
keeps its cents. `^2d^5` does both, steps first, and a section's `^N` carries
the scale along: in `verse^2` the steps inside `verse` follow the new key. A
chord tone moves from where its source lands, so `arp^2d` is a third above the
chord as played. Worked: `patches/etudes/scale-steps.patch`.

### Sections

`section verse mel+pad+bass+beat` names one layer group (with `^N` and `@R` as
usual); then `order verse*2 chorus verse^2+fill@48`. A section's `^N` moves
every written pitch in it once: chord tones already follow their transposed
source, so it skips them (a layer's own `^N` still applies). Sections share
the pattern namespace and hold patterns, not other sections.

### Overlays

In a layer group, `name@R` plays once from row R of the step (not looping),
over the earlier layers: `order verse+beat+fill@48`. Only overlays may share
tracks; the first layer cannot be one. An overlay with something written past
the end of the step is an error; empty rows may hang over. Several overlays
stack in the order written.

- A cell with a note, slur or `off` replaces the whole cell under it. A cell
  with values alone (`| . . 3`, or a `lane bass.cva`) changes just those
  fields and keeps the note under it. Under an empty cell the layers below
  sound. Each part keeps its own layer's `^N`.
- The values and pitch an overlay writes stay in force for its own length, so
  an `x` under it takes its pitch: `stab+chord@0` plays the rhythm of `stab`
  on the notes of `chord`. After that, the next note of the layers below goes
  back to what those layers last wrote, as if the overlay had not been there.
  Until that note the values hold. A ramp of the layers below runs on
  underneath.
- `fill@48!` (solo) silences every track the earlier layers play, for the
  overlay's length: notes already sounding end at row 48, and a track cut
  mid-note stays silent until its next note. On tracks the fill does not name,
  cells with values alone still play, so tempo and mix lanes keep running.
- `pick@-4` (pickup) starts 4 rows before the step, over the end of the step
  before it, and may run on into its own step: `order verse chorus+pick@-4`.
  It takes `^N`, `%N` and `!` like any overlay (`!` silences every other track
  until its step starts). A pickup into the loop's first step also sounds at
  the end of the song, before the wrap. Rows that would fall before the start
  of the song are not heard, which is an error if that pickup is never heard
  whole.

### Shifted layers

`riff>3` plays a layer 3 rows later, wrapping round within its pattern
(`riff>-1`: a row earlier), exactly as a `rot 3` copy would. It goes on
looping and `~` layers, not on an `@` overlay or a section. A phase that
creeps a row per bar needs no copies: `order a+b a+b>1 a+b>2 a+b>3`.

### Free-running layers

In a layer group, `name~` loops on the song's row count instead of restarting
each step, so its phase carries across steps and sections (it may outlast the
step; it may not share tracks, be the first layer, or be an `@` overlay). `~`
because it already means "carries on" (a slur). A 7-row figure over 16-row
bars:

```text
pattern bar 16 kick         # the one-bar groove, restarted every step
pattern seven 7 bell        # 7 rows: realigns with the bar every 7 bars
section verse bar+seven~    # put it in every step that should hear it
order verse*7 verse^5*7
```

`~` marks a pattern, never a section use (`order verse~` is an error: mark the
patterns inside the section). A song that loops (`|:`) must loop a multiple of
every free layer's length in the looped part, since the wrap would otherwise
jump its phase; the check names those layers and the shortest span that fits
them all. A `~N` layer that rests somewhere in the looped part is exempt, but
must come round to the row it plays at `|:`.

`name~N` comes in on its own row N (or `bar:row`) at the first step that plays
it, and runs free across the following steps that keep it. After a step
without it, it comes in on row N again: `order verse chorus+seven~0*4` starts
the figure from its top with the chorus.

### Every Nth pass

`layer%N` plays only on the layer's every Nth pass, and `layer%N:other` plays
pattern `other` instead on those passes (it needs the same rows and tracks).
`layer%8:-` is the reverse: the layer rests on every 8th pass. A pass is one
loop of the layer: a one-bar riff in a four-bar step makes four passes, and
they count on across the entry's `*N` repeats. An `@R` overlay makes one pass
per step, and a `~` layer counts from the top of the song (a `~N` layer from
where it came in). The count restarts at each order entry, and an N the entry
never reaches is an error (not inside a section).

```text
section verse chords+riff%4:back+beat      # bar 4 of 4 is backwards
order   verse+fill@3:08%2*4                # the fill in repeats 2 and 4
```

A `^N` or `>N` on the layer moves both patterns: in `riff%2:other^1d`, `riff`
goes up as well. To move only the alternate, copy it first:
`pattern up = other^1d`, then `riff%2:up`.

`%` goes on patterns, not on a section's name. A layer that is silent between
turns leaves its track holding whatever it last played, like any track no
layer writes; end its notes with a length. Worked:
`patches/tracker/undertow-rules.patch`.

## Timing

Row 0 sounds on the first edge (t = 0 under a `clock`/`div` chain;
before it gates are low). A re-articulated note drops its gate for the edge
sample only, so gates work with any clock duty, one-sample pulses included;
slurs keep the gate high; `off` drops it on its row. Without `|:` the edge
after the last row ends the song: gates fall, values hold, `end` stays high
until `reset`; with it the song wraps (`end` pulses), and every row plays as
it did the first time, so a note still held at the song's end stops at the
wrap if none sounded into the loop's start. A coincident reset and
clock edge plays row 0 of step `start`. No pitch or level effects, tempo or
polyphony per track: patch modules to the CVs (`func { slew: time }` for portamento,
`lfo` for vibrato, a `cvd` column into `clock.bpm` for tempo changes). Full design:
`docs/superpowers/specs/2026-10-21-tracker-design.md`; a worked port:
`patches/mainstage-trk.patch`.

## Warnings

`check`, `render` and `play` warn, without failing, about

- a pattern or section that is never played;
- a note with no length that rings on for 16 rows or more after its pattern
  stops, because nothing else plays on its track. Give it a length or an
  `off`. The warning is at the note's own line, and names the note as written,
  its row, and the pattern; if the end of the step cut a looping layer short
  before the row that would have ended the note, it says after which row:

  ```text
  song.trk:8:6: warning: 'C4' on row 0 of 'l', track 'lead', has no length and rings on for 32 rows after the step's end cuts 'l' short after row 3 (end it with 'off' or a length: C4:4, 'len 4')
  ```

  Notes on one line are reported once. An `x` counts only on a track that also
  writes a note name, a cv value (a slice, a chord) or a length
  by hand (`x:2`) somewhere in the song. On any other track it is taken for a
  drum hit, whose length is mostly unheard: a held sample played by bare `x`
  alone is not reported.
- a chord that leaves an old note in place: a new note with some of `cva`,
  `cvb`, `cvd` spelled as pitches, while a later one still holds a pitch from
  a different chord (`| D3 F3 A3 C4`, then `| E3 G3 B3`). Write that note too,
  or use a chord name.
- a layer moved by `^` whose track writes the same cv column both as notes
  and as plain numbers, since only the notes move.

  Those two are reported once per track.
- a number past 10 in a note field (`60`): numbers are v/oct, so that is 60
  octaves up, not a MIDI note. Once per track.
- a declared value column that the patch never reads: neither by name, nor by
  number, nor as a bank. Only a patch's check can tell; a track that others
  read chord tones `from` may leave `cva`, `cvb` and `cvd` uncabled.
- an `x` that sounds before any pitch on its track, which plays A3, if the
  track reads chord tones (`from`) or writes pitches elsewhere in the song.
  Write the first note as a pitch (`C3`, `t1`). Drum tracks are not reported.

`ratsnest check song.trk` prints a song's length and each track's range and
longest note without a patch, and `--notes` lists every note
with its values, chance, delay and ratchets, and every value change and ramp
([`check`](cli.md#check)). A `.trk` has no tempo, so its length in seconds
comes from the patch that clocks it: `ratsnest check song.patch` prints it, and
[`render -d song`](cli.md#render) renders to it.

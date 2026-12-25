# Recipes

Short, working answers to "how do I build X from the modules that exist?".
Each one is a fragment to paste into a patch; module details are in
[the module reference](../reference/modules.md). Names a fragment uses but does
not declare (`src`, `kick`, `bus_l`) are your own modules, and `lib/` paths are
relative to your patch: these work from `patches/`.

- **Rhythm and notes:** [Euclidean variation](#euclidean-variation),
  [generative melody](#repeatable-generative-melody),
  [slides that survive `rev`](#slides-that-survive-rev),
  [gradual phasing](#gradual-phasing), [hits at film times](#hit-film-times)
- **Drums and samples:** [a drum voice as a subpatch](#a-drum-voice-as-a-subpatch),
  [choke a hat](#choke-an-open-hat-with-a-closed-one-libkithatsub),
  [slice a swung break](#slice-a-break-that-already-swings)
- **Voices:** [sympathetic strings](#sympathetic-strings-rings-recipe),
  [a bass with a steady sub](#a-bass-whose-sub-never-moves-libreesesub)
- **Effects:** [flanger](#flanger-delay--lfo),
  [guitar pedals](#guitar-pedals-from-existing-modules),
  [guitar amp](#build-a-guitar-amp),
  [tempo-following dub echo](#a-dub-echo-room-that-follows-the-tempo-libtape-echosub)
- **Dynamics and mixing:** [sidechain ducking](#sidechain-ducking),
  [multiband compression](#multiband-compression-crossover--compressor),
  [dynamic EQ](#dynamic-eq-follow---eq-gain),
  [crescendo in decibels](#a-crescendo-in-decibels-math--op-db-),
  [strips and mastering](#strips-ducks-and-a-keyed-master)

## Flanger (`delay` + `lfo`)

A flanger is a short modulated delay with feedback — cable it from `delay`:

```text
lfo = lfo { freq: 0.3hz }
fl  = delay { time: 0.003, feedback: 0.55, mix: 0.5, slew: 0.0005, tone: 12000 }
src -> fl.in
lfo -> fl.time : 0.0025    # swing ~±2.5 ms around a 3 ms base
fl  -> out.in : 0.5
```

Keep `slew` near 0, or the delay's time smoother smears the sweep. A single
positive-feedback delay line has no true through-zero and no hollow
negative-feedback flange; those would need a dedicated setup.

## Bowed string, with a body (`bow`)

The gate moves the bow arm and `speed` is the loudness, so shape that and
not a `vca` afterwards:

```text
arm = adsr { attack: 0.12, decay: 0.6, sustain: 0.75, release: 0.15, curve: lin }
vio = bow { position: 0.13, brightness: 0.8, noise: 0.3 }
box = sub { file: "lib/violin-body.sub" }     # or cello-body.sub
song.gate1 -> arm.gate
song.voct1 -> vio.v_oct
arm -> vio.speed : 0.6
vio -> box.in
box.l -> out.left : 0.2
box.r -> out.right : 0.2
```

For a guitar put `lib/guitar-body.sub` or `lib/nylon-body.sub` after a `pluck`.
For a whole section or strummed chords, start from `lib/chords/strings.sub`,
`lib/chords/steel.sub` or `lib/chords/nylon.sub`.

## A genre kit to start from (`patches/kits/`)

Ten kits (dub techno, deep house, trance, drum and bass, synthwave, lo-fi,
ambient, rave, funk and disco, rock and metal), each with drums, bass, lead and
four chord sounds, mixed and playing 16 bars. Copy the `.patch` and `.trk`
together, then change the notes. To swap a chord sound, change its file name:
everything in `lib/chords/` has the same ports.

## Euclidean variation

```text
clk = clock { bpm: 240 }
e = euclid { steps: 16, hits: 5, rot: 3 }
coin = bern { prob: .8, seed: 4 }
clk -> e.clock
e.trig -> coin.gate
coin.a -> drum_env.trig
```

## Repeatable generative melody

```text
t = turing { len: 8, prob: .1, seed: 12 }
q = quant { scale: [0, 2, 3, 5, 7, 9, 10] }
clock -> t.clock
t.out -> q.in : .4
q -> osc.v_oct
```

## Sidechain ducking

```text
m = mix { levels: [.8, .6] }
kick -> m.in1
pad -> m.in2
kick_env -> m.lvl2 : -.3
```

This subtracts a fixed amount, so a pad at a lower level ducks deeper. For a dip
set in dB, use [`lib/duck.sub`](../reference/subpatch-library.md#libducksub).

## Multiband compression (`crossover` + `compressor`)

Split, compress each band on its own terms, sum by cabling the bands to one
input. Here the lows are held steady and the highs are only tamed:

```text
xo = crossover { low: 150, high: 3000 }
bus_l -> xo.in_l
bus_r -> xo.in_r
lo = compressor { threshold: -20, ratio: 4, attack: 30ms, release: 200ms }
hi = compressor { threshold: -26, ratio: 3, attack: 2ms, release: 60ms }
xo.low_l -> lo.in_l
xo.low_r -> lo.in_r
xo.high_l -> hi.in_l
xo.high_r -> hi.in_r
lo.out_l -> sum.in_l
xo.mid_l -> sum.in_l
hi.out_l -> sum.in_l
lo.out_r -> sum.in_r
xo.mid_r -> sum.in_r
hi.out_r -> sum.in_r
sum = stereo {}     # or the master chain's inputs
```

## Dynamic EQ (`follow` -> `eq` gain)

The `eq` gains are inputs, so an envelope can ride one. A bell that cuts
harsh 3 kHz only when 3 kHz is loud (key it from a band-pass of the same
bus so it hears only that band):

```text
key = svf { cutoff: 3000, res: 0.3 }
bus_l -> key.in
det = follow { mode: rms, attack: 5ms, release: 80ms }
key.bp -> det.in
dyn = eq { mid2_freq: 3000, mid2_q: 1.4 }
bus_l -> dyn.in_l
bus_r -> dyn.in_r
det.env -> dyn.mid2_gain : -24   # 0.25 of envelope -> -6 dB
```

## Sympathetic strings (Rings recipe)

Rings' sympathetic model is just coupled strings — string 0 feeds the others
at low gain, tuned to intervals, ringing longer:

```text
main = string { seed: 2 }
s1 = string { seed: 3, damping: 0.85 }
s2 = string { seed: 4, damping: 0.85 }
seq -> main.v_oct
seq -> s1.v_oct
0.58496 -> s1.v_oct          # +7.02 st: a just fifth, log2(3/2)
seq -> s2.v_oct
1 -> s2.v_oct                # +1 octave
gate -> main.strike
main.out -> s1.in : 0.1      # Rings couples at 0.2/n
main.out -> s2.in : 0.1
main.out -> m.in1
s1.out -> m.in2 : 0.6
s2.out -> m.in3 : 0.6
```

Detune shimmer: duplicate a string and add `0.001 -> dup.v_oct`.

## A drum voice as a subpatch

`patches/lib/kick.sub` packages the kick-solo recipe behind three params
and two ports:

```text
clk = clock { bpm: 120 }
k  = sub { file: "lib/kick.sub" }             # from patches/
k2 = sub { file: "lib/kick.sub", tune: G1, click: 0.5 }
clk -> k.trig
k -> out.in
```

## Guitar pedals from existing modules

Several classic pedals need no new module — they compose from what's here.
After any distortion, `lib/cabinet.sub` takes off the fizz above 5 kHz the way
a guitar speaker does ([library page](../reference/subpatch-library.md#libcabinetsub)).
For a whole amp, see [below](#build-a-guitar-amp).

- **Tremolo:** `lfo -> vca.cv` (1–25 Hz `lfo`; depth = cable gain).
- **Ring mod:** `math { op: mult }` with an audio-rate carrier on the second
  input (`carrier -> rm.b`).
- **Auto-wah:** `follow -> svf.cutoff : 2500` (the depth is in Hz; without one
  the filter hardly moves), read `svf.bp` (an `lfo` instead of `follow` gives a
  fixed-rate wah). Q via `svf.res`.
- **Octave-up (Octavia):** `math { op: abs } -> dcblock` (a full-wave
  rectifier; note it aliases on bright input).
- **Fuzz:** `overdrive { model: fuzz }`, or cascade two `overdrive`
  stages with a filter between them.

## Build a guitar amp

An amp is a chain: gain stages, tone controls, power amp, speaker. For metal,
use the finished head and cabinet:

```text
pedal = overdrive { model: midhump, drive: 0.15, tone: 0.3, level: 0.6 }
amp = sub { file: "lib/metal-amp.sub", depth: 0.8, presence: 0.2 }
cab = sub { file: "lib/cab-4x12.sub" }
gtr -> pedal.in        # every string summed into one guitar first
pedal -> amp.in
amp -> cab.in
cab -> out.in : 0.5
```

For other styles there are `lib/clean-amp.sub`, `lib/chime-amp.sub` (edge of
breakup) and `lib/crunch-amp.sub` (classic rock); `patches/amps.patch` plays
one phrase through all three, soft then hard. They need no pedal, and each has
a cabinet that suits it: `cab-4x10`, `cab-2x12` and `cab-4x12-vintage`.

The mic matters as much as the cabinet. If a high-gain guitar is fizzy, put a
ribbon mic on it, or blend one with the mic that is already there:

```text
ribbon = sub { file: "lib/mic-ribbon.sub" }
cab -> ribbon.in
cab    -> out.in : 0.25
ribbon -> out.in : 0.25
```

`lib/mic-position.sub` moves the mic. `slide: 2` puts it two inches nearer the
edge of the speaker, which is darker and thicker; `slide: -1` goes the other
way.

`patches/metal-riff.patch` is the metal rig with a riff and a noise gate. To design your
own amp, wire the same [modules](../reference/modules.md#tube) differently.
This is an older, crunchier one: fewer stages, no cold one, more mids, and a
power amp that does part of the clipping.

```text
v1 = tube { stage: warm }
v2 = tube { stage: bright, drive: 26, tight: 80hz }
tone = tonestack { model: crunch, bass: 0.5, mid: 0.7, treble: 0.6 }
power = poweramp { drive: 12, sag: 0.5 }
gtr -> v1.in
v1 -> v2.in
v2 -> tone.in
tone -> power.in
power -> cab.in
```

More gain comes from more stages, not from one stage driven harder. If low
notes get muddy, raise `tight` on the second stage and put the lows back with
`depth`.

## Choke an open hat with a closed one (`lib/kit/hat.sub`)

Two instances of one hat file, with every closed hit cutting the open ring:

```text
chat = sub { file: "lib/kit/hat.sub", decay: 0.22 }
ohat = sub { file: "lib/kit/hat.sub", decay: 0.45 }
pat.trig -> chat.trig
open_pat.trig -> ohat.trig
pat.trig -> ohat.choke
bern.a -> chat.accent        # per-hit dynamics from any 0..1 source
```

Cabling `accent` replaces the sub's 0.7 default; add a constant cable to
keep a base. `hat_model.sub` is a brighter, ring-modulated alternative with
the same ports. The other kit voices are in the
[Subpatch library](../reference/subpatch-library.md); a full groove is
`patches/kit.patch`.

## Slice a break that already swings

A `sampler` with `slices: 16` cuts equal sixteenths. If the recording swings
and the `transport` that triggers the slices has `swing` too, the swing is
applied twice: every second hit is late inside its slice and the slice starts
late as well. The slice before it runs out first, leaving a hole of `swing` ×
one sixteenth (18 ms at 130 BPM and `swing: 0.16`).

Cut in eighths instead. Every slice then starts on an even sixteenth, which
swing never moves, and carries the recording's own swing inside it. The rest
of the kit can keep the transport's:

```text
t    = transport { bpm: 130, division: 4, swing: 0.16 }
song = tracker { file: "break.trk" }
t.clock -> song.clock
brk = sampler { file: "samples/break.wav", slices: 8 }   # one bar, in eighths
song.gate1 -> brk.trig       # lane brk     x.x. x.x. x.x. x.x.
song.cva1  -> brk.start      # lane brk.cva 0.1. 2.3. 4.5. 6.7.
```

Played in order, that gives the recording back. If you need sixteenth cuts,
set `swing: 0` and let the break supply the feel. A break that was recorded
straight can take sixteenth slices under a swung transport; the same short
gaps then come with the swing.

## Slides that survive `rev`

A slide lane beside the notes has to be reversed by hand whenever the pattern
is. A slur (`~A3`) needs no lane: `rev` keeps slurs as slurs, and the tracker's
`slide` output is 1 while the sounding note was slurred into. Let it open the
glide:

```text
song = tracker { file: "acid.trk" }
v = sub { file: "lib/synth-voice.sub" }
song.acid.[voct, gate, vel] -> v.[voct, gate, vel]
song.acid.slide -> v.pitch.rise : 0.12   # seconds per octave
song.acid.slide -> v.pitch.fall : 0.12
```

```text
track acid note vel
pattern riff 16
00 | A2 .9
02 | C3
03 | ~A3             # slides up a sixth, 90 ms
04 | off
06 | E3              # after a rest: no slide
08 | D3
10 | ~G3             # slides
12 | A2:2
14 | C3:2
pattern back = riff rev
order riff back
```

`v.pitch` is the glide slew inside `synth-voice.sub`; leave its `glide` param
at 0, because the two add up.

## Hit film times

Cues given in seconds need a clock that counts seconds. Give them their own
tracker beside the song's, one row per tenth of a second:

```text
tick = clock { bpm: 600 }                 # 10 rows a second
cues = tracker { file: "cues.trk" }
tick -> cues.clock
cues.gate1 -> boom.trig
```

```text
track hit note len 1
pattern reel1 1000        # 0:00 to 1:40; row = seconds x 10
000 | x                   # 0:00.0
124 | x@.5                # 0:12.45
999 | x@.25               # 1:39.925
pattern reel2 1000        # 1:40 to 3:20
500 | x                   # 2:30.0
order reel1 reel2
```

`@.5` lands a hit between two rows, so any time can be written. A pattern holds
at most 1024 rows, which is 102.4 s; use 1000-row patterns, so that each
starts on a round 100 s, and list them in `order`. The music keeps its own
`transport` and tempo.

## Gradual phasing

Two players on one riff, the second pulling ahead until it locks in a
sixteenth early, as in Steve Reich's tape and piano phasing. Give each player
a `transport` and add a little tempo to the second for a counted number of
bars:

```text
a    = transport { bpm: 144, beats: 3, division: 4 }
b    = transport { bpm: 144, beats: 3, division: 4 }
form = tracker { file: "phase-form.trk" }
a.bar -> form.clock                  # one form row per bar of the first player
form.cva1 -> b.bpm                   # sums onto 144
one = tracker { file: "riff.trk" }
two = tracker { file: "riff.trk" }
a.clock -> one.clock
b.clock -> two.clock
```

```text
# phase-form.trk
track push cva          # bpm added to the second player
pattern form 24
00 | 0
04 | 1.5                # eight bars of drift
12 | 0                  # locked, one sixteenth ahead
order form
```

The gain over the drift is `push / bpm` × bars × beats per bar × 4 sixteenths.
Turned round, one sixteenth takes

```text
push = bpm / (bars x beats x 4)      # 144 / (8 x 3 x 4) = 1.5
```

For a looping 12-row riff, twelve such drifts bring the two back into unison.
After the eight bars above the two clocks pulse together again, to within one
sample.
Step the value without a slew, so the bars count exactly. Any other amount of
tempo leaves the players between sixteenths.

## A dub echo room that follows the tempo (`lib/tape-echo.sub`)

```text
room = sub { file: "lib/tape-echo.sub", verb_decay: 0.9 }
send -> room.in
bpm_lane -> room.bpm          # echo times track a tempo ramp
room.l -> out.left
room.r -> out.right
```

Dotted-eighth and dotted-quarter echoes, a phase sweep on the long return,
and a plate fed by both. Keep the dry signal off it and send only what
should echo.

## A bass whose sub never moves (`lib/reese.sub`)

```text
bass = sub { file: "lib/reese.sub", saw_cut: 300 }
song.bass.voct -> bass.voct
wob -> bass.cut_mod : 150         # Hz on the saws' cutoff
bass.sub_out -> sub_strip.in      # duck the sine and the saws separately
bass.saw_out -> saw_strip.in
```

All modulation reaches the detuned saw pair; the sine sub stays clean, so the
low end holds steady in mono.

## Strips, ducks and a keyed master

Channel strips, kick ducking, sends and the mastering chain are a whole job
of their own: [Arrange and mix a song](arrange-and-mix-a-song.md).

## A crescendo in decibels (`math { op: db }`)

A gain ramped evenly from 0 to 1 does most of its audible rise at the start:
it is at -12 dB a quarter of the way in. Ramp decibels instead, and convert:

```text
# song.trk
track swell cva
pattern build 64
 0 | -40>
63 | 0
```

```text
smooth = func { rise: 30ms, fall: 30ms, slew: time }  # rounds the row steps
gain = math { op: db }
amp = vca { gain: 0 }
song.cva1 -> smooth.in
smooth -> gain.a
gain -> amp.cv
pad -> amp.in
```

`slew: time` starts on the lane's first value; the default `rate` would start
at 0 dB, full level, and creep down at 1 dB per `fall`. -40 dB is quiet, not
silent: start from -80 for a fade out of nothing.

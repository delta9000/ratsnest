# Recipes

Short, working answers to "how do I build X from the modules that exist?".
Each one is a fragment to paste into a patch; module details are in
[the module reference](../reference/modules.md).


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

Several classic pedals need no new module — they compose from what's here:

- **Tremolo:** `lfo -> vca.cv` (1–25 Hz `lfo`; depth = cable gain).
- **Ring mod:** `math { op: mult }` with an audio-rate carrier on the second
  input (`carrier -> rm.b`).
- **Auto-wah:** `follow -> svf.cutoff`, read `svf.bp` (an `lfo` instead of
  `follow` gives a fixed-rate wah). Q via `svf.res`.
- **Octave-up (Octavia):** `math { op: abs } -> dcblock` (a full-wave
  rectifier; note it aliases on bright input).
- **Big Muff fuzz:** `overdrive { model: muff }`, or cascade two `overdrive`
  stages with a filter between them.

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
the same ports. The eight kit voices are listed in
[Subpatch library](../reference/subpatch-library.md); a full groove is
`patches/kit.patch`.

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
song.voct2 -> bass.voct
wob -> bass.cut_mod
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

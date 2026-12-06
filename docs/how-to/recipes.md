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

## Physical drumkit (`lib/kit/*.sub`)

Nine kit voices (six physically modeled, one noise clap, one ring-modulated
hat, one crash cymbal) sharing one contract: `trig` fires, `accent`
(0..1, latched per hit) drives level and strike brightness, `tune`/`decay`
shape the body (`decay` is 0..1 ring on the modal voices, seconds on the
clap, the ring-mod hat and the crash). `crash.sub` (with `choke`) is the
driven-hash construction of `hat.sub` tuned low with a long wash. Two hat flavours: `hat.sub` (darker, acoustic-
leaning, driven modal bank) and `hat_model.sub` (brighter, TR-808/electronic,
ring-modulated square pairs under a noise wash). Closed/open hats are two
instances of one file, choke-coupled:

```text
chat = sub { file: "lib/kit/hat.sub", decay: 0.22 }
ohat = sub { file: "lib/kit/hat.sub", decay: 0.45 }
pat.trig -> chat.trig
open_pat.trig -> ohat.trig
pat.trig -> ohat.choke       # every closed hit chokes the open ring
bern.a -> chat.accent        # per-hit dynamics from any 0..1 source (cabling accent replaces the sub's 0.7 default — add a constant base cable to keep one)
```

Full groove: `patches/kit.patch`.

## Song subpatches (`lib/master-chain.sub`, `lib/tape-echo.sub`, `lib/reese.sub`)

Three shared voices for song-length patches, extracted by copy from
`mainstage`, `antigravity-dub` and `nightbus` (which still carry their own
inline versions — the duplication is deliberate, not an oversight).

```text
room = sub { file: "lib/tape-echo.sub", verb_decay: 0.9 }
bpm_lane -> room.bpm          # echoes follow a clock that ramps
bass = sub { file: "lib/reese.sub", saw_cut: 300 }
mast = sub { file: "lib/master-chain.sub", ceiling: -0.4 }
kick_drive -> mast.side_l     # external sidechain: unpatched = no pump
mast.l -> out.left
mast.r -> out.right
```

`master-chain.sub` is the full `dcblock -> eq -> glue comp -> stereo -> clip
-> limiter` bus and owns the ceiling (never scale it again with `out.level`).
`tape-echo.sub` is the dub room — dotted-eighth and dotted-quarter echoes, a
phase sweep on the long return, and a plate fed by both; its `bpm` is an
input so delay times track a tempo ramp. `reese.sub` keeps the split-bass
discipline: the sine sub is untouched by every modulation the saws receive,
and `sub_out`/`saw_out` come out separately so they can be ducked at
different depths.

`master-chain.sub` takes `width` (default 1.15) and `makeup` (dB, default
3.0) as **inputs**, so a form lane can ride them (`lane -> mast.width : 1.3`;
a fixed value is a constant cable, `1.1 -> mast.width`); `key_bus` mixes the
bus itself into the compressor key and `true_peak` (default `on`) sets the
limiter's detector. `club-master.sub` is its loud preset (serial clipper, bus-assisted
key, true-peak limiter at −1 dBTP: about −8.5 LUFS on a techno mix).

## Building a song's voices and mix (`lib/synth-voice.sub`, `lib/strip.sub`, `lib/duck.sub`)

`synth-voice.sub` is a whole subtractive voice — two oscillators and a sine
sub, svf/ladder low-pass with envelope and tracking, ADSR, velocity and
level — so a part is one instance and its `voct`/`gate`/`vel` cables.
`strip.sub` is a channel: `in` (or `in_l`/`in_r`), `level` × `gain` ×
`duck`, equal-power `pan`/`pos`, and a post-fader, post-duck `fx` send;
strips sum straight into the master's inputs, so `mix`'s eight slots no
longer bound a song. `duck.sub` turns a kick gate into a relative gain
(`depth_db` at the dip) for a strip's `duck`:

```text
pump = sub { file: "lib/duck.sub", depth_db: -9, release: 0.3 }
song.gate1 -> pump.trig
bass = sub { file: "lib/synth-voice.sub", blend: 0, sublvl: 0.6, sub_oct: 0, cutoff: 200 }
song.voct2 -> bass.voct
song.gate2 -> bass.gate
bass_s = sub { file: "lib/strip.sub", gain: 0.8 }
bass -> bass_s.in
pump -> bass_s.duck
bass_s.l -> mast.in_l
bass_s.r -> mast.in_r
```

Interfaces and measured levels: `.claude/skills/ratsnest-synthesis/
references/lib-voices.md`; worked songs: `patches/tracker/glasshouse.patch`,
`undertow.patch`.

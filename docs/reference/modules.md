# Modules

Every module in the runtime registry: its inputs (with their default bases),
outputs, configs, ranges and behavior. It documents what is implemented, not
what is planned. `tests/test_docs.cpp` fails if a registered module is
missing here or from the palette below.

Read [Patch syntax](patch-syntax.md) first for the signal conventions and the
grammar; `voice`, `sub`, `subdef`, `param`, `input` and `output` are
described there, since they exist only at compile time. For the exact
machine-readable interface of any module, run `ratsnest describe <type>`; for
its section of this page alone, `ratsnest describe <type> --doc`
([CLI](cli.md#describe)).

An input named here without a default reads 0 when unpatched. Config `seed`
defaults to 1; what it does on reload and in a voice group is in
[Patch syntax](patch-syntax.md#voice-groups).

## Quick palette

| Area | Modules |
|---|---|
| Sources | `vco`, `additive`, `talbot`, `lfo`, `noise`, `dust`, `random`, `sampler`, `modal`, `string`, `piano`, `guitar`, `bass`, `cello`, `drum`, `fm` |
| Tone/dynamics | `vca`, `adsr`, `func`, `lpg`, `svf`, `ladder`, `fold`, `drive`, `overdrive`, `tube`, `tonestack`, `poweramp`, `crush` |
| Routing | `math`, `xfade`, `mix`, `logic`, `switch`, `sh`, `quant`, `retune`, `follow` |
| Sequencing | `transport`, `scene`, `phrase`, `clock`, `div`, `euclid`, `bern`, `turing`, `stepseq`, `tracker`, `tempo`, `alloc`, `chord`, `midi` |
| Effects/I/O | `channel`, `clipper`, `saturate`, `compressor`, `gate`, `transient`, `crossover`, `dcblock`, `delay`, `echo`, `eq`, `grains`, `limiter`, `reverb`, `chorus`, `phaser`, `soundboard`, `scope`, `stereo`, `place`, `stage`, `rec`, `extin`, `plugin`, `out` |
| Modelled strings | `pluck`, `bow`, `body` |

## Clocks and resets

`tracker`, `stepseq`, `scene`, `switch`, `euclid`, `phrase`, `div` and `bern`
share one rule for their clock (`in` on `div`, `gate` on `bern`) and `reset`.
A reset rewinds, and the next clock edge plays the first step. On the same
sample as a clock edge, that edge plays it. **One or two samples after an edge,
the reset still belongs to that edge:** the first step starts at once and
lasts until the next edge like any other. So a table
clocked by the transport can be reset by a tracker's `gateN`, which on
back-to-back notes rises one sample after the edge. The step the edge first
advanced to shows for that sample or two.

## `vca`

`vca { gain: 1, response: lin }` — inputs `in` 0, `cv` 0, `gain` 1;
output `out`. Gain is `clamp(gain + cv, 0, 8)`, squared for `response: exp`.
Typical use: `env -> amp.cv` with `gain: 0`; without it the vca never closes, and
`check` warns.

## `out`

`out` is built in: cable to it by that name and never declare it (a declared
`o = out {}` is just another node, and `check` warns that nothing reaches the
output). Inputs `in` 0 (both channels), `left` 0, `right` 0, `level` 1; engine outputs
`l`, `r`. It sums mono into each side and applies level. Example:
`mix.out_l -> out.left`, `mix.out_r -> out.right`.

For more than two channels, cable to `ch1`..`ch16` (each 0 unpatched). `ch1`
and `ch2` are the left and right channels and add to `left` and `right`. The
highest one cabled sets how many channels `render` writes and `play` opens;
with none past `ch2` it is stereo. `ch3`..`ch16` are also engine outputs.
Channel order and names are in the [CLI reference](cli.md#more-than-two-channels).

Graph output and float WAVs
preserve finite values beyond ±1; use an explicit limiter for peak control.
Only the live audio-device boundary clips to ±1. Internal sums are not normalized.
A cable loop with gain over 1 grows to the limit of a float. Modules with
memory store at most ±1e6 (+120 dB) of it and work again once it stops;
reverb tails and level meters fall from there at their own rate.

## `vco`

`vco { freq: 220hz, wave: sine, pw: 0.5, phase: 0 }` — inputs `freq`, `v_oct`, relative
linear `fm`, `pw`, `pwm`, rising-edge `sync`, phase offset in cycles; output `out`. Waves: `sine`,
`tri`, `saw`, `pulse`. Effective Hz = `freq * 2^v_oct + fm * freq`, clamped
to `+/-0.45*rate`. `+1` v/oct doubles pitch. FM is through-zero: where `fm` (or
`freq`) takes the frequency below zero the phase runs backwards, so `fm` swinging
past `+/-1` adds sidebands while the mean pitch stays put.
Linear FM depth scales with the `freq` base, not the tracked pitch, so a fixed
`fm` cable gives a brighter index on low notes than high ones. Pulse width is
`pw + pwm` clamped to `0.05..0.95` (non-finite reads 0.5).
Sine is analytic. Free-running triangle, saw, and pulse morph between shared
Fourier-series tables whose highest partial stays below Nyquist; fast FM, PWM
and phase modulation still create discontinuities and can alias.
Hard sync restarts the cycle at the sub-sample time the `sync` input crossed
0.5 (interpolated between samples), and from the first sync on that vco draws
ideal waveforms and band-limits every step with a minimum-phase BLEP (no added
latency). A saw synced to a sine or saw master keeps its aliasing near
-60 dB (a bare reset left -15 dB); a band-limited pulse master's ringing edge
times the restart less exactly (about -29 dB). The triangle's corners are not
corrected while synced (about -44 dB).
The saw's Fourier reconstruction has brief Gibbs peaks up to about `+/-1.2`,
and a band-limited pulse rings up to about `+/-1.3`; leave headroom downstream
if it must reach the live device unclipped. Phase wraps in cycles; `freq: 0`
holds the oscillator while `phase` can drive it externally.
The 220 Hz default makes `A3v` sound A3; another base deliberately transposes. A pulse at `pw != 0.5` carries a DC offset of about
`2 * pw - 1` that low-pass filters (`svf.lp`, `ladder`) pass straight through;
keep `pw` at `0.5` or block DC downstream if the path is DC-coupled.

## `additive`

`additive { freq: 220hz, levels: [0.6, 0.3, 0.15] }` — a free-running sine
bank with 1..128 partials. Inputs `freq` 220 Hz, `v_oct` 0, `gain` 1
(clamped −8..8), `tilt` 0 (dB/oct, clamped ±48), `phase` 0 (cycles added to
every partial), and rising-edge `sync` 0. Output `out` is the straight sum,
without normalization or embedded envelopes. Patch an external envelope into
`gain` with declared `gain: 0`, or use a VCA after the bank.

`levels` sets signed amplitudes in −1..1 (default `[1]`). Optional `ratios`
sets positive frequency multipliers (default 1,2,3,...); optional `phases`
sets offsets in cycles (default all zero). Supplied arrays must match the
length of `levels`; ratios are limited to 1000000. Arrays are static configs.
Use gain for overall articulation and tilt for live spectral changes:
each amplitude is multiplied by `10^(tilt * log2(ratio) / 20)`, with that dB
adjustment bounded to ±120. A −6.0206 dB/oct tilt halves successive octaves.

Partial Hz = `freq * 2^v_oct * ratio`. Base freq clamps to `0..sample_rate`,
v_oct to ±24. Partials fade linearly between 0.45 and 0.5 times sample rate
and are silent at/above Nyquist; their phase continues advancing. This protects
steady partials, not sidebands from fast gain/pitch/phase modulation.
Sync resets all accumulators; configured offsets still apply. On reload,
phase follows array position; new positions start at zero. A stopped bank
(`freq: 0`) can produce DC according to its phases.

## `talbot`

One bank of 48 harmonics supplies both a rhythm and a pitched sound. Strike
once, spread the pulse into copies, turn the phase of one copy, then return
the spread to zero. The phase edit survives and changes how the copies add.

```text
t = transport { bpm: 120 }
d = stepseq { steps: [0, .25, 0, .25] }
t.bar -> d.clock
r = talbot { strike: 1, freq: 110hz }
t.bar_phase -> r.phase
d -> r.spread
pluck = lpg { decay: .16 }
r.tone -> pluck.in : 2
r.power -> pluck.cv : 2
pluck -> out.in : .6
```

- `phase` (0) selects a point on the rhythmic cycle. Use `transport.bar_phase`
  to scan once per bar. `spread` (0) changes the phase of harmonic *k* by
  *k² × spread* cycles. Both inputs wrap at one cycle. They change the
  readout continuously and leave the stored amplitudes alone.
- A rising `strike` (0) replaces the bank with a single unit pulse at the
  **current phase and spread**. The bank starts empty. `strike: 1` fires
  once on load. Starting at zero spread, try .25 for two pulses, .333333333
  for three, .125 for four or .5 to shift halfway round the cycle.
- A rising `turn` (0) rotates the complex amplitude at the current point by
  `angle` (.5) cycles, sampled on the edge. A simultaneous strike happens
  first. The other 47 points spaced 1/48 cycle apart at that spread are
  unchanged. Between those points the waves interfere. Undo a turn at the
  same phase and spread with the negative angle, newest edit first.
- Default output `power` is `real² + imag²` (0..1). `real` and `imag` are
  bipolar. After a strike, power summed over 48 equally spaced points at
  fixed spread is one, up to rounding. For exact gates sample power on a
  clock. Continuous scans have narrow peaks and smaller sidelobes.
- `tone` reads the same dispersed bank at an independent oscillator phase.
  `freq` (220 Hz, clamped to 0..sample rate) times 2^`v_oct` (0, ±24)
  sets the harmonic spacing. Each sine has weight 0.113/k and fades from
  .45 to .5 times sample rate, so `tone` stays within ±1 after any edits.
  A fresh strike peaks near ±.35, so give the cable some gain (about 2) as
  in the example. At zero Hz the oscillator holds and can output DC. Sharp
  edits can click and fast modulation can alias. The power sum says nothing about perceived volume.

The bank, oscillator phase and trigger history survive reload. No configs.
See [the listening experiment and equations](../research/talbot.md), or run
`patches/etudes/talbot.patch` to hear the edit at a fixed 110 Hz.

The [Talbot and Tonnetz subpatch](../../patches/lib/talbot-net.sub) uses
two banks. Feed `clock`, `bar` and `phase` from `transport.clock`, `.bar`
and `.bar_phase` with `beats: 3, division: 4`. Begin with `edge` zero.
On later bars choose 0 for relative, 1 for leading-tone exchange or −3 for
parallel. `low` gates the pentatonic notes, `high` gates the triad, `shared`
selects common chord tones and `motion` gives signed impulses for changes.
Set `record` to zero for a whole bar to hear the stored pattern at `focus`.
See [Fifth Mirror](../../patches/fifth-mirror.patch) for an example.

## `lfo`

`lfo { freq: 1hz, wave: sine, phase: 0 }` — inputs `freq`, rising-edge `reset`,
phase offset in cycles; bipolar output `out`. Double-precision accumulation
keeps minute-long periods accurate. Waves: `sine`, `tri`, `saw`, `square`.
Negative `freq` clamps to 0 (stopped; it never runs backward). The waves are
naive (not band-limited): at audio rates `saw` and `square` alias — use `vco`.
Example: `slow -> filter.cutoff : 300`.

In a [voice group](patch-syntax.md#voice-groups) every copy starts in phase, so
eight of them summed peak at eight times one. `bed.spread -> bed.slow.phase : 0.4375`
spaces eight copies evenly around the cycle; for `n` copies the depth is
`(n - 1) / (2 * n)`.

**Starting value at `phase: 0`** (measured) — this matters whenever an LFO is
the structure of a piece rather than a wobble:

| wave | value at t=0 | then |
|---|---|---|
| `saw` | −1 | ramps up to +1 |
| `tri` | +1 | ramps down, then back |
| `square` | +1 | holds, then flips |
| `sine` | 0 | rises |

So a single `saw` at 0.0033 Hz is a monotonic −1 → +1 ramp across five
minutes: the cheapest "one thing changes slowly" arc there is. A `tri` at the
same rate ramps the wrong way first.

## `clock`

`clock { bpm: 120, run: 1 }` — inputs `bpm`, `run`, rising-edge `reset`;
outputs 50%-duty `out` and normalized `run`. Stop forces clock low but holds
phase, so `out` rises again on resume if it stopped in its high half. `out`
makes one cycle per beat, starting high. Negative BPM clamps to 0 (holds). Use
BPM 240 for eighth-note gates at a musical 120 BPM. For bars, swing or MIDI
sync use `transport`.

## `transport`

`transport { bpm: 120, run: 1, beats: 4, bars: 4, division: 4, swing: 0 }` is a
shared musical clock. BPM counts quarter notes. Config `beats` is quarter notes per bar
(1..32), `bars` is bars per phrase (1..256), and `division` is subdivisions per
quarter note (1..32). Thus 6/8 uses `beats: 3`, and
`division: 2` produces eighth notes, `division: 3` triplets. This is a quarter-note count, not a meter label.
For 5/8 or 7/8 count eighths instead: `beats: 5` at twice the BPM.

Outputs `clock`, `beat`, `bar`, and `phrase` are **one-sample pulses**, including
at the first running sample. `gate` is high for half of each subdivision;
`beat_phase`, `bar_phase`, and `phrase_phase` are ramps from 0 up to (not including)
1. `running` reports playback state. Use `clock` for sequencing and `gate` when
note duration should follow the subdivision. Use `phrase_phase` into an
`lfo { freq: 0 }` phase input for tempo-locked slow modulation.

Input `swing` clamps to 0..0.75 and delays every second subdivision in a pair;
0.5 produces a 3:1 pair. An odd `division` cannot be split into pairs within
a beat, so it ignores `swing` and stays even. Swing is latched at beat boundaries. Downbeats, bars,
and phrase duration stay fixed. `run: 0` (or BPM <= 0) stops pulses and gate,
freezing phase; resume continues there without an extra clock pulse. A gate may
rise on resume if paused in its high half. Rising `reset` rewinds to the first
beat, even while stopped; the downbeat fires when running. BPM clamps to 0..1000;
invalid BPM stops. Timing/phase survive reload; configuration changes reinterpret
that position. Output `bpm` is the tempo in use; `restart` is a one-sample
pulse whenever the transport rewinds to the top (the `reset` input, a MIDI
start, or a song position of zero), for a `tracker`'s `reset`.

Config `follow` (`off`, the default, or `midi`) hands tempo, run and position
to an outside clock. With `follow: midi` the transport reads MIDI clock (24
per quarter note), start, continue, stop and song position from the engine's
MIDI input: a drum machine or DAW sending clock into `ratsnest-midi` live,
and the host's transport inside `ratsnest.clap`, which turns it into the same
messages. Beats land on every 24th clock; between clocks the phase runs at
the measured tempo and never passes the next one, so a jittery clock cannot
push it ahead or back. Start rewinds to the first beat and plays from the
next clock; continue plays from where it stopped or from the song position.
Until the first such message arrives (offline, or nothing connected) it
free-runs on its own `bpm` and `run`; from then on it ignores them. A clock
with no start or continue stops it: joining a sequencer that is already
running, press start there again. `reset`
and `swing` still apply. Example: `transport { follow: midi, division: 4 }`.

## `scene`

`scene { bars: [4,8,4], request: -1, hold: 0 }` advances an arrangement from
bar-clock edges. Config `bars` is required: 1..64 positive integer durations
(1..65536 bars each); config `end` is `wrap` (default) or `hold`. Connect `transport.bar` to `clock`.

Outputs: zero-based `index`, entry pulse `trig`, zero-based local `bar`, and
`pending` (-1 means none). First clock enters scene zero; durations expire into
the next scene and the final scene wraps to the first, or with `end: hold`
repeats until a request, launch or reset. Connect `index` to addressed `switch`
modules to select section harmony, density, levels, and freeze controls from one
shared address. Switches support eight alternatives each; larger forms can nest them.

Changing input `request` queues a scene for the next bar; another request replaces
it. Setting -1 cancels a pending request. A rising `launch` queues the current
request again, allowing restart of the same scene. Requests clamp to valid indices.
The request arriving on a bar edge wins on that edge. `hold: 1` repeats the current
scene's duration without an entry trigger; an explicit launch still wins. Rising
`reset` clears position and pending state; the next bar starts scene zero unless
a new request is also made. Pending selection and position survive reload.

Discrete inputs (including scene requests) jump on live parameter edits rather
than sliding through intermediate indices. `describe` exposes this as
`glide: false`. Cable values remain audio-rate; this flag only controls engine
parameter glides. Scene indices are numeric; named scene authoring is not yet a
DSL feature. See `patches/keepsake.patch` for discover/bloom/dissolve sections.

## `phrase`

`phrase { length: 16, freeze: 0, rotate: 0, transpose: 0 }` captures a control
phrase into 256 preallocated slots. Each rising `clock` advances one step and,
when `freeze` is low, writes `in`. `freeze: 1` loops the captured values without
writing. `length` is rounded/clamped to 1..256; unwritten slots contain zero.
Optional config `values: [...]` initializes up to 256 slots; set `freeze: 1` to
play them unchanged. It does not set length automatically.

`out` reads the current slot, `tap1..tap3` the preceding slots (wrapping within
length); integer `rotate` shifts the read position, leaving write position alone.
`transpose` adds to all four values (v/oct when carrying pitch). Outputs `trig`
and `eoc` mark clock edges and wraps; `position` is the zero-based write/play step.
Rising `reset` rewinds without erasing memory; a coincident clock reads/writes
step zero. Frozen playback, read rotation, and transpose remain independent.
Live memory and position survive reload. Editing an entry of `values` replaces
that slot; slots whose entry did not change keep what was captured.

## `div`

`div { by: 2 }` — inputs `in`, rounded positive `by`, rising-edge `reset`;
output `out`. Produces an approximately 50%-duty divided gate: high from the
first input edge for half of every `by` edges, rounded up (2 of 3 for `by: 3`).
`by: 1` therefore goes high and stays there, with no further edges; cable the
source directly instead. Coincident reset and input edge counts as step zero.

## `func`

`func { rise: 0.01, fall: 0.1, curve: lin, cycle: off, slew: rate }` — inputs rising-edge
`trig`, slew `in`, rise/fall seconds; outputs unipolar `out` and two
one-sample pulses: `eor` when the rise reaches 1, `eoc` when the fall reaches 0.
Curves (as in `adsr`): `lin`, `exp`, `log`, `quad`; cycle: `off`/`on`. A trigger
mid-cycle rises again from the current level. `cycle: on` starts a new rise at
the end of each fall, but needs one trigger to begin: `trig: 1` gives it one at
load, and without any it never moves. With nothing patched to `trig`, `out`
slews toward `in` at the rise/fall rates. This is the intended way to smooth
stepped CV (section fades, portamento).

Config `slew` says what those times mean without a trigger; triggered rises
and falls ignore it. `rate` (default) moves in a straight line, `rise`/`fall`
seconds per 1.0, starting from 0: at 0.1 s an octave of pitch takes 100 ms, a
semitone 8.3 ms, and a level lane in dB 4 s for 40 dB. `time` is an RC approach
that covers 99% of any distance in `rise` or `fall` seconds, and it starts on
the input's first value. Use `time` for an acid-style slide (try 60 ms; every
interval takes as long) and for lanes in dB, Hz or any unit other than 0..1.

## `svf`

`svf { cutoff: 1000, res: 0, v_oct: 0 }` — inputs `in`, cutoff Hz,
resonance `0..1`, octave tracking `v_oct`; outputs `lp`, `bp`, `hp`.
Effective cutoff = `cutoff * 2^v_oct`, clamped to `5..0.45 * sample_rate`
(`v_oct` clamps to ±24). Small-signal response at the cutoff: −6 dB at
`res: 0`, unity at 0.5, +14 dB at 0.9, +23 dB at 0.95. Damping grows with the
band-pass level (scaled by `res`, so `res: 0` is exactly linear and unchanged),
which keeps loud resonance bounded: a 0.8 sine at the cutoff peaks at 1.7 at
`res: 0.9` and 2.2 at `res: 1` (a ±4 input: 3.5 / 3.7). Above about **0.97 it
self-oscillates** with no input into a clean sine of about ±1 on all three
outputs (THD ≈0.4 % `lp`, 1.3 % `bp`, 4 % `hp`), within ~1 cent of the
effective cutoff from 55 Hz to 3.5 kHz — at `res: 1` it is a sine oscillator
played through `v_oct`. From silence it builds up from −120 dB in a fixed
number of cycles: about 50 at `res: 1` (0.05 s at 1 kHz, 0.85 s at 55 Hz),
160 at 0.98; an input starts it sooner. Input still mixes in, and a loud input pulls the
oscillation's level around. Patch note pitch into `v_oct` for musical
tracking. Modulate `cutoff` for additive Hz movement, or `v_oct` for
proportional movement; both remain audio-rate.

## `noise`

`noise { color: white, seed: 1 }` — no inputs; bipolar `out`.
Colors describe approximate power-spectrum slopes:

| Color | Slope | Construction / use |
| --- | --- | --- |
| `white` | 0 dB/oct | Uniform random samples; broad hiss and excitation |
| `pink` | −3 dB/oct | Economy pink filter; balanced octave energy |
| `brown` | −6 dB/oct above 10 Hz | Leaky integration; rumble, finite DC power |
| `blue` | +3 dB/oct below Nyquist | Differentiated pink; brighter air |
| `violet` | +6 dB/oct below Nyquist | Differentiated white; high-frequency emphasis |

Slopes are approximations over the audio band, not exact at DC or Nyquist.
Every color keeps its level per Hz at any sample rate: white is scaled by
`sqrt(rate / 48 kHz)`, the pink filter's corners stay at their 48 kHz Hz, and
brown's 10 Hz corner is in Hz. Colors have different RMS levels; there is no
loudness matching or hard clipping. At 48 kHz and below, white/violet are
bounded by ±1 (at 96 kHz white by ±1.41, violet by ±2.83); filtered colors may
exceed ±1. Equal seeds and rates reproduce streams;
filter/RNG state survives reload. Use `random` for slow wandering CV.

## `dust`

`dust { rate: 10hz, seed: 1 }` — audio-rate input `rate` is average events per
second, clamped to `0..sample_rate`. Outputs `out` (uniform bipolar random
impulses, zero between events) and `trig` (1 on event samples, otherwise 0).
An event lasts one 48 kHz sample at any rate (2 samples at 96 kHz; below
48 kHz one sample, scaled by `rate / 48 kHz`), so a click carries the same
energy everywhere.
This is a Bernoulli trial per sample; timing is irregular, not a clock.
Adjacent events can keep `trig` high across samples, so rising-edge destinations
can merge them at high rates. Zero rate silences both outputs. Seeded and
state-migratable. Use `out` to excite a resonator or filter for crackle; use
`trig` for sparse irregular envelope strikes.

## `math`

`math { op: add }` — inputs `a` 0, `b` 0; output `out`. Ops: `add`, `sub`,
`mult`, `min`, `max`, `abs`, `clip`, `wrap`, `exp2`, `db`. `abs`, `exp2` and `db` ignore b;
clip/wrap use `abs(b)` as the symmetric range. `mult` is ring modulation.
Set `b` or patch it: at its default 0, `mult`, `clip` and `wrap` output
silence. `exp2` computes `2^a` (a clamped to ±126;
non-finite a gives zero). For absolute pitch-to-Hz conversion, feed note CV
into `exp2.a`, then cable its output at depth 220 into a destination with Hz
base zero. Prefer a filter's `v_oct` input for direct key tracking.
`db` computes `10^(a/20)`, decibels to gain: 0 gives 1, -6 gives 0.5, -40 gives
0.01 (a clamped to ±240; non-finite a gives zero). See
[A crescendo in decibels](../how-to/recipes.md#a-crescendo-in-decibels-math--op-db-).

## `xfade`

`xfade { law: linear }` — inputs `a` 0, `b` 0, `mix` 0.5 (`0..1`); output
`out`. Default linear interpolation preserves identical signals and works for
CV. `law: equal_power` gives each input −3 dB at midpoint, useful for unrelated
audio; correlated inputs can gain 3 dB at the midpoint.

## `drive`

`drive { amount: 0.5, mode: soft, quality: raw }` — inputs `in`, amount `0..1`; output
`out`. The pre-gain is `1 + 9 * amount`, so `soft` computes
`tanh(in * (1 + 9 * amount))` and `hard` clamps the same product to `-1..1`.
Note even `amount: 0.1` is a ~2x boost into the curve; on a full mix that is
a limiter, not glue. Config `quality` is `raw` (default) or `clean`. Raw is the
original zero-latency path, including its useful aliasing character. Clean runs
the same curve through an 8x elliptic oversampler, has a four-sample peak
latency (0.083 ms at 48 kHz), and costs more CPU. Its reconstruction filter can
ring beyond `+/-1` on transients even though the shaping curve itself is
bounded, so leave downstream headroom. Align parallel raw/clean paths manually;
the graph does not add hidden delay compensation.

## `fold`

`fold { quality: raw }` — inputs `in` 0, non-negative `fold` 1, symmetry offset
`sym` 0; output `out` nominally folded into `-1..1`. What folds is
`in * fold + sym`, so `fold: 1` passes a ±1 input unchanged. Config `quality` is `raw`
(default) or `clean`. Raw preserves the original zero-latency corner-rich
character. Clean combines first-order antiderivative antialiasing with 8x elliptic
oversampling and has a four-sample peak latency (0.083 ms at 48 kHz). It is the
more CPU-intensive option and is intended for exposed or high-frequency folds.
Its reconstruction filter can overshoot the nominal range on transients; leave
downstream headroom. Align parallel paths manually. Best paired with a triangle
oscillator and modulated fold.

## `crush`

`crush { bits: 8, rate: 12000hz }` — inputs `in` 0, `bits` 8, `rate` 12000 Hz;
output `out`. Bit depth and sample-rate reduction: the lo-fi sampler sound.
`rate` (clamped to 1 Hz..the engine rate) clocks a sample-and-hold, so the
output steps at that rate and folds everything above half of it back down
as aliasing; the hold length is in Hz, so it sounds the same at any engine
rate. `bits` (clamped `1..24`) rounds the held value to `2^bits` steps
across `-1..1`, with zero a level (1 bit is a three-level `-1, 0, 1`). Input
past ±1 clips to the top level, so `out` never leaves `-1..1`. `bits` may
be fractional, so modulating it sweeps the grit smoothly. Both are
deliberate distortion: no dither and no anti-alias filter. Put an `svf`
after it to tame the fold-back, or before it for an older sampler's dull
input. `bits: 24, rate: 48000hz` at 48 kHz passes the input nearly
untouched.

## `sh`

`sh { mode: sample }` — inputs `in`, `trig`; output held `out`. `sample`
captures on trig rising edges; `track` follows while trig is high and holds
while low.

## `ladder`

Inputs `in` 0, `cutoff` 1000 Hz, `res` 0 (`0..1`), `drive` 0 (`0..4`),
`v_oct` 0; four-pole low-pass output `out`. Effective cutoff = `cutoff * 2^v_oct`,
clamped to `5..0.45*rate` (`v_oct` clamps to ±24). `drive` saturates the
input (0 is an exact bypass); the feedback path has its own tanh saturator,
so resonance is bounded: a 0.8 sine at the cutoff peaks at 1.5 at `res: 0.9`
and 2.2 at `res: 1` (a ±4 input: 4.0 / 5.5). Small-signal gain at the cutoff:
−12 dB at `res: 0`, −4 dB at 0.5, +6 dB at 0.75, +21 dB at 0.9. Above about
**0.93 it self-oscillates** with no input into a clean sine (THD ≈0.25 %) that
reaches ±1 at `res: 1`, within 0.5 cent of the effective cutoff — play it as
an oscillator through `v_oct`. From silence it builds up from −120 dB in
about 50 cycles at `res: 1` (0.05 s at 1 kHz, 0.9 s at 55 Hz), 200 at 0.95,
and far more right at the edge; an input starts it sooner. The passband still drops as `res` rises, but
only partly (input gain `1 + 0.6·k·res²` against the loop's `1/(1+k)`): at
100 Hz, cutoff 1 kHz, −5.6 dB at 0.25 (uncompensated −5.9), −7 dB at 0.5
(−9.5), −6 dB at 0.75 (−12), −4.5 dB at 0.9 (−13). At `res: 0` it is
unchanged. Example: `env -> filter.cutoff : 1800` adds Hz;
`notes.cv -> filter.v_oct` tracks pitch by octaves without a negative cutoff.

## `lpg`

Inputs `in`, continuous `cv`, rising-edge `strike`, `damp` 0.5, `decay` 0.25 s;
output `out`. Strike excites a vactrol-like amplitude/brightness decay; CV can
hold it open. `cv` clamps to `0..1`, opens with a fixed ~2 ms rise and closes
at `decay`; a strike
ramps the gate fully open over a fixed 2 ms (linear), then decays: still a
percussive "bonk", without the click an instant opening made on bass-heavy
sources. `decay` is the one-pole time constant (≥ 1 ms; about −60 dB
after 7× it). The two-pole, non-resonant lowpass sweeps from 30 Hz closed to
`30 * 2^(9 − 6*damp)` Hz open: `damp: 0` reaches ~15 kHz, `1` only ~240 Hz.

## `random`

`random { rate: 1hz, smooth: 1, seed: 1 }` — internally clocked bipolar
generator. Outputs cosine-interpolated `out` and raw `stepped`; smooth clamps
to `0..1`; negative `rate` clamps to 0 (holds). It has no clock input — for
clocked random values use `noise -> sh` or `turing`.

## `quant`

`quant { scale: [0,2,3,5,7,9,10], root: 0, transpose: 0 }` — inputs `in`
v/oct, root semitones relative to A, transpose v/oct; outputs quantized `out`
and one-sample `changed`. Scale entries are integer semitones reduced modulo 12;
an empty scale is chromatic. Ties snap down, in every octave. Fractional scale entries are rejected.

Config `mode: continuous` (default) updates every sample. `mode: clock` captures
pitch, root, mask, and degree only on rising `clock`; output starts at zero and
holds between edges. `mask` (default 4095) is a 12-bit allowed-note mask relative
to the root (bit 0, worth 1, is the root; bit 7, worth 128, the fifth), intersected with the configured scale. An empty intersection holds
the previous pitch. `degree` (rounded, -128..128) transposes through the remaining
scale degrees *after* quantization, including across octaves. `transpose` remains
pre-quantization v/oct. Root clamps to +/-1200 semitones and the relative input to
+/-12000 semitones. `changed` detects final pitch changes, including root changes,
and is silent on the first captured note. Use the clock to articulate repeated
notes; `changed` deliberately does not retrigger them.

## `retune`

`retune { cents: [0, 231, 474, 717, 955], period: 1200 }` plays a scale of any
number of steps, at any spacing. Inputs `in` (v/oct, read as a count of scale
steps, one per semitone, step 0 at A3) and `root` (v/oct, added to the result);
output `out` (v/oct).

Config `cents` (required, 1..128 finite entries) places each step above the
root; the list repeats every `period` cents (default an octave), above and
below. So with the five steps here, `As3v` in gives 231 cents, `D4v` 1200 and
`Gs3v` -245. Transposing or inverting the input by semitones, such as a tracker's
`^N`, moves the tune by that many scale steps. Between two steps the pitch is
interpolated, so bends and glides survive. Entries in ratios need converting:
cents = 1200 x log2(ratio).

```text
# Bohlen-Pierce: 13 equal steps to the twelfth (3:1)
bp = retune { cents: [0, 146.304, 292.608, 438.913, 585.217, 731.521, 877.825,
                      1024.130, 1170.434, 1316.738, 1463.042, 1609.347, 1755.651],
              period: 1901.955 }
```

Use `quant` to snap a free voltage to a twelve-tone scale. Demo:
`patches/slendro.patch`.

## `mix`

Eight inputs `in1..in8` and additive level CVs `lvl1..lvl8`; configs `levels`
(missing = 1) and `pans` (`-1` left, `0` center, `1` right; missing = center).
Outputs `out_l`, `out_r`. Each gain is `clamp(level + lvl, 0, 8)`. Pans are
equal-power, so a centered input reaches each side at −3 dB (0.707). Negative
level CV is useful for sidechain ducking. `levels`/`pans` are configs: a live
edit jumps (no glide), and pans cannot be modulated — cross two `vca`s for an
auto-pan.

## `channel`

`channel { level: 0, balance: 0, mute: 0, send: -96, send_mode: post }` is a
stereo channel or bus. `in_l` and `in_r` stay separate; connect a mono source to
both explicitly. Level and send are dB (-96..24); -96 is silence. Stereo balance
(-1..1) attenuates the opposite channel, with unity on both channels at center.
This is a balance control, not a constant-power mono panner. Gain, balance, mute,
and send changes are smoothed over 5 ms. No normalization or clipping is applied.

`out_l/out_r` are the main outputs; `send_l/send_r` feed a shared effect. Config
`send_mode: pre` taps before fader/balance, while `post` taps after; mute affects
both. Effects returns can feed another channel. Both meters read `out_l/out_r`,
after the fader and mute. `peak` is a stereo sample-peak
meter in dBFS with 300 ms decay; `rms` is stereo mean-square power smoothed over 300 ms,
converted to dBFS. Neither is LUFS or true peak. Meter floor is -240 dBFS.

## `scope`

`scope { label: name }` — input `in`, no output. A named end point for a
measuring cable; it never alters the signal path. Nothing displays its value or
label yet, and `play --watch` cannot name it because it has no output: watch the
source instead. Offline, `render --tap 'lvl=->s'` measures everything cabled
into a scope `s` ([CLI](cli.md#render)).

## `delay`

Inputs `in` 0, `time` 0.4 s (`0..10`), `pitch` 0 v/oct, `feedback` 0.35
(`0..1.2`), equal-power `mix` 0.5, feedback `tone` 8000 Hz (`20..0.45*rate`),
`slew` 0.1 s (one-pole time constant of the time glide); output `out`.
Effective time is `time * 2^-pitch` (at least 2 samples). The dark,
DC-blocked, tanh-saturated feedback can self-oscillate above 1: what is in the
line then grows and holds instead of fading, but an empty line stays silent
until something is played into it. `tone` sits in
the feedback path only: the first echo is undarkened, later repeats darken. Example: `{ time: 375ms, feedback: .65, mix: 1 }`.
Mono; for a stereo or ping-pong echo use `echo`.

## `echo`

`echo { mode: ping }` — stereo echo: two `delay` lines (same Hermite read,
time glide, dark DC-blocked tanh feedback). Inputs `in_l`, `in_r`, `time`
0.375 s (`0..10`), `feedback` 0.4 (`0..1.2`), equal-power `mix` 0.5, feedback
`tone` 6000 Hz, `spread` 0 (`0..1`: the right side's time is
`time * (1 + spread)`), `slew` 0.1 s; outputs `out_l`, `out_r`. Config `mode`:
`ping` (default) feeds `(in_l + in_r) / 2` into the left line (so cable a mono
source to both inputs, or its echoes are 6 dB down) and cross-feeds
the lines, so repeats alternate left, right, left at `time`; `stereo` keeps
the sides apart (no crosstalk), and with `spread` gives a Haas-style offset.
No `pitch` input: modulate `time` instead. Example: `echo { time: 375ms,
feedback: .55, tone: 3000, mix: .3 }` on a send.

## `adsr`

Inputs `gate`, `attack` .005 s, `decay` .15 s, `sustain` .7 (`0..1`, live),
`release` .3 s; unipolar `out`. Retriggers and releases from the current level
rather than jumping. Segment times are durations, whatever the start level; 0
is a one-sample jump.

Config `curve` bends every segment by progress `x` through it, always
arriving on its target exactly at the segment time: `lin` is linear; `exp` is
a true RC exponential, normalized to land on time — decays and releases run
`(1 − e^(−kx)) / (1 − e^(−k))` with `k = ln 1000`, so the stage time is the
−60 dB time (T60): 0.03 of the way left at half the decay (−30 dB), the
natural percussive/plucked fall. Attacks use `k = ln 3`, the analog shape
that charges toward 1.5 and stops at 1 (convex: 0.63 at half the attack).
`log` is `√x` (0.29 left at half the decay); `quad` is `x²` (slow start: a
soft swelling attack, but decays and releases that hang near the top, then
drop — 0.75 at half the decay time; this was `exp` before it became a true
exponential). An `exp` decay reaches −20 dB at a third of the stage, `quad`
at 95%: write about 3x the time for the same heard length
(`docs/explanation/patch-craft.md` has the conversion and level makeup).

## `reverb`

`reverb { model: plate }` — a stereo space. Inputs `in_l`, `in_r`, `decay` .5
(`0..0.9995`, the tank loop gain), `damp` .25 (`0..1`, tank high-frequency
loss), equal-power `mix` .3, `freeze` gate; outputs `out_l`, `out_r`. Configs:
`model` (below), `size` 1 (`0.25..4`, scales every delay but the predelay, so
the space and its decay time), `predelay` .02 s (`0..0.25`), input `bandwidth` .9995
(`0..1`), `mod_rate` 1 Hz (`0..20`), `mod_depth` 13 samples (`0..100`).
Freeze smoothly mutes input and makes the tank lossless while held.

*   `plate` (default): the Dattorro plate. Dense and bright from the first
    millisecond, no early reflections. The tank input is the mono sum; the
    stereo image comes from the output taps.
*   `hall`: true-stereo early reflections (eight taps per side; the far
    wall's taps cross sides, quieter) into an eight-line feedback delay
    network with a Householder mix and per-line damping. A left source stays
    left in the reflections and spreads in the tail. `decay` is matched to
    the plate's tail time (RT60 ≈ 1.0 s at .3, 1.4 s at .5, 2.9 s at .8,
    7 s at .95 at `size` 1, a little shorter than the plate past .5) and the
    tail sits within about 3 dB of the plate's level. `size: 0.4` is a room
    (RT60 ≈ 0.6 s at `decay` .5), `size: 2` a big hall (≈ 3 s).

Old patches keep the plate, bit-identical.

## `euclid`

Inputs `clock`, rising-edge `reset`, `steps` 16 (`1..64`), `hits` 4
(`0..steps`), wrapped `rot` 0. Outputs one-sample `trig` and clock-width `gate`.
At `rot: 0` the first step is a hit; `rot` moves the pattern that many steps
earlier (3 hits in 8 fall on steps 0, 3, 6, and with `rot: 1` on 2, 5, 7).
Example: `euclid { steps: 16, hits: 5, rot: 3 }`.

## `bern`

`bern { prob: .5, seed: 1, length: 0 }` routes each rising `gate` to either
`a` or `b`, retaining the input gate width. `prob` is the probability of A.
Held output `value` exposes the random draw (0..1; A wins when it is below
`prob`), useful for pitch and accents.

`length` (rounded 0..65536) repeats the random stream every N incoming edges;
0 free-runs. Rising `reset` rewinds the current seed; rising `reroll` selects a
new deterministic seed and rewinds. Both take effect before a coincident gate.
Probability changes do not change the sequence of random values: even 0 and 1
consume one draw per edge.
For a beat-length loop, reset from `transport.phrase` and clock from its regular
subdivision output. Clocking only on Euclidean hits counts *hits*, not elapsed
musical time. The decision for an already-high gate stays fixed until the next
edge. Random state, loop position, and held decision survive reload.

## `logic`

`logic { op: and, threshold: .5 }` — inputs `a`, `b`, threshold; normalized
gate `out`. Ops `and`, `or`, `xor`, `not`, `cmp`; Boolean ops threshold inputs,
not negates a, and cmp tests `a > b`.

## `switch`

Eight signal inputs, plus `clock`, rising-edge `reset`, zero-based `addr`, and
`n` 8 (`1..8`); output `out`. Config `mode`: `seq` (the **default**) advances
on clock and ignores `addr`; `addr` reads the live address (rounded, clamped
to `0..n-1`) and ignores the clock. A selector driven by a lane must say
`switch { mode: addr }`, or it sits on `in1` forever, silently. Config `fade`
(seconds, default `0.005`, clamped `0..1`): a selection change slews the
step between the old and new input out linearly over `fade`, so switching
running audio does not click. **Routing pitch CV or gates, set `fade: 0`**
— the instant cut: a slewed pitch glides through wrong notes (an `sh`
sampling on the same clock edge catches it mid-slew) and a slewed gate
crosses 0.5 late. Without a selection change the output is the selected
input exactly. Examples: `switch { mode: seq, n: 4 }` (audio),
`switch { mode: seq, n: 8, fade: 0 }` (an arp's pitch).

## `turing`

`turing { len: 8, prob: .1, seed: 1 }` — inputs `clock`, `write`, `clear`,
length `1..16`, mutation probability. Outputs `out` (the last eight
bits as 0..1; a shorter loop repeats inside them, so it spans the range too),
one-sample `trig` when a high bit enters (named `pulse` before 2026-11), and current `bit1..bit8` gates, which hold between clocks. Prob 0 locks a
loop. `write` and `clear` act only on a clock edge that finds them high:
write forces a high incoming bit; clear zeros the whole register.

## `stepseq`

Configs `steps` CV array, `gates` array (missing = on),
`lens` (clock ticks per step, missing = 1), `ties` (missing = 0), `vels`
(missing = 1), `dir` (`forward`, `reverse`, `pingpong`, `random`), `seed`.
Inputs `clock`, reset, `len` (0 = full array; counts steps, not ticks),
transpose. Outputs held `cv`, one-sample `trig`, `gate`, forward/reverse
wrap `eoc`, and held `vel`.

An omitted or empty `steps` supplies zero pitches for the longest of
`gates`/`lens`/`ties`/`vels`, or `[0]` if all are empty. This lets rhythm-only
patterns such as `stepseq { gates: [1, 0, 1, 0] }` run all four steps.
An explicit nonempty `steps` sets the pattern length; extra companion entries
are ignored. Shortening `len` or hot-reloading a shorter note list moves a
removed current step to the last remaining step, starting its tick count
over and preserving clock-edge memory.

```text
s = stepseq { steps: [0, .25, .58333], gates: [1, 0, 1] }
clock -> s.clock
s.cv -> osc.v_oct
s.trig -> env.trig
```

The four arrays are parallel to `steps`; together they are a note list. A
step lasts `lens[i]` rising clock edges, and its `gate` stays high across the
clock's low halves until the step's **last** tick, where it follows the clock
down so the next step re-articulates. A step marked in `ties` continues the
previous note: no `trig`, and the gate never drops into it — a tie when the
pitch is the same, a slur when it moves. (A tied step after a rest simply
starts a note; the lookahead is forward-order, so slurs are a `forward`
feature.) `vel` holds `vels[i]` for the step, for accents. Note lengths round
to the nearest integer and clamp to `1..2147483647`; non-finite lengths use 1.

```text
# 4/4 at a sixteenth clock: half note, quarter slurred into an eighth,
# a sixteenth rest, an accented sixteenth. 16 ticks, five entries.
mel = stepseq { steps: [D4v, F4v, E4v, 0, A4v], gates: [1, 1, 1, 0, 1],
                lens: [8, 4, 2, 1, 1], ties: [0, 0, 1, 0, 0],
                vels: [.8, .7, .7, 0, 1] }
```

## `tracker`

[Write and render a one-bar score](../first-tracker-song.md). Use `file` to load the score. The loader fills the internal `text` field. Run `ratsnest check song.patch` on the patch that owns the score to validate both.

`tracker { file: "song.trk", seed: 1 }` plays a song written as a plain-text pattern
file: tracks, named patterns of rows, and an order list. Each rising `clock`
edge plays one row (rows-per-beat is the clock's business). Inputs (all
discrete) `clock`, rising-edge `reset`, and `start` (the order step `reset`
rewinds to, 0-based, rounded and clamped). Outputs, per track n = 1..16:
`voctn`, `gaten`, `veln`, `cvan`, `cvbn`, `cvdn`, `cven`, `cvfn`, `cvgn`,
`cvhn`, `sliden` (1 while the note was slurred into; banks like `alloc`'s;
grouped per track, track n's ports together; undeclared tracks output 0, and
a cable from one is an error at check time); then `step` (order step), `pattern` (file index of the
step's first pattern), `row` (row within the step), one-sample `step_trig`
and `row_trig`, and `end` (one sample each time a looping song wraps; held high
after the last row of one that does not loop). A bare `song` reads `voct1`.
Config `seed` draws the note chances (`x?.5`); `reset` rewinds them.

Cable a track by name, `<tracker>.<track>.<column>`: with `track kick note`
declared second, `song.kick.gate` is `song.gate2`, and stays right when a
track is added above it. The columns are `voct`, `gate`, `vel`, `slide` and
the value columns the track declares (`song.kick.cva` on a track without
`cva` is an error, as it would always read 0). Names work wherever a source
is written: port lists (`song.lead.[voct, gate] -> v.[voct, gate]`), inside
a `sub` and to its outputs, and `--tap k=song.kick.gate`. `song.kick` alone
is an error: name the column. They become the numbered port when the patch
loads, so a renamed track must be renamed in its cables too. If a track is
named like a port (`track gate1`), `song.gate1` is still the port and
`song.gate1.gate` the track's gate.

The `file:` path is quoted and resolves against the directory of the file
that declares the module (like a `sub`; a path passed in as a param starts at
the [file it was typed in](patch-syntax.md#param)). The loader reads
it at build time, reports `.trk` mistakes as `song.trk:line:col`, embeds the
song as config `text`, and `play` **watches it**: saving the `.trk`
hot-reloads, keeping the order step and row (clamped to the edited song).

The song format itself (tracks, patterns, order lists, transposition, note
lengths, chord tones, overlays, polymeter, keys and scale steps, made
patterns, every-Nth-pass layers, lanes, sub-row timing, ramps) and its timing rules are in [Tracker file format](tracker-format.md).

## `tempo`

Inputs `bpm` 120 and `beats` 1; outputs `seconds = 60 * beats / bpm` (at most
86400) and `hz = 1 / seconds` (0 when `beats` is 0). `beats` clamps to 0..1024.
Beat values: quarter 1, eighth .5, dotted eighth .75, sixteenth .25. Example:
`tempo { bpm: 120, beats: .75 }` produces .375 seconds.

## `alloc`

`alloc { n: 4, mode: rr }` — inputs `gate`, `voct`, `vel` 1; output banks
`gate1..16`, `voct1..16`, `vel1..16`, `spread1..16` (`n` `1..16`; bipolar constants spread
over -1..+1; 0 when n = 1). Each rising gate claims the next voice (`rr`)
or all voices (`unison`) and latches `vel`. A voice's gate follows `gate` while
it is the newest claim and drops when the next voice is claimed, so the overlap
you hear is release tails. It tracks `voct` while its gate is high and holds it
after, so those tails keep pitch. Strum polyphony from any mono sequencer; see
[Voice groups](patch-syntax.md#voice-groups).

## `chord`

`chord { n: 4, strum: 0 }` — inputs `gate`, `vel` 1, `strum` 0 (seconds),
`p1..p8` 0 (v/oct); the same output banks as `alloc` (`gate1..16`, `voct1..16`,
`vel1..16`, `spread1..16`; only the first `n` are used), so `voice { notes: ch }` stamps one voice per chord
tone (`n` 1..8, inherited by the group; default 4). Voice i sounds `p<i>`
while `gate` is high. Each rising gate latches `vel` for every voice and
restarts the strum: voice i's gate rises `(i − 1) × strum` seconds late
(`strum` clamped to ±0.5; negative is a down-strum, voice n first). A voice
tracks its pitch while its gate is high — a tracker slur (`~`) moves it with
no retrigger — and holds it while low, so release tails and not-yet-strummed
voices keep their old pitch. The tracker's one-sample gate drop on a new
note retriggers every voice. Unpatched pitches read 0 (A3): patch one per
voice. Built for a tracker chord track (`note cva cvb cvd` -> `voctN`,
`cvaN`, `cvbN`, `cvdN`); cabling a small constant onto a `p` detunes that
voice (`0.005 -> ch.p2`). See [Voice groups](patch-syntax.md#voice-groups) and
[`lib/poly-pad.sub`](subpatch-library.md).

## `midi`

`midi { channel: 0, voices: 1, mode: last, bend: 2, cc: [] }` — no inputs;
output banks `gate1..16`, `voct1..16`, `vel1..16`, plus `bend`, `at`, `cc1..cc4`.
It turns MIDI from the engine's `midi-in` port into signals; the guide is
[Play from a MIDI keyboard](../how-to/play-a-midi-keyboard.md). Offline, `render --midi song.mid` plays a Standard MIDI
File (format 0/1, any tempo map; each event lands on its own sample) into
every midi module; without it a midi module outputs defaults there — a
keyboard nobody is playing.

There are deliberately **no** mono convenience outputs named `gate`/`voct`/
`vel`: those bare spellings are reserved by the voice-group bank-resolution
rule (`alloc`/`midi` expose only banks so `poly.voct` can resolve to
`voct<i>` per instance and shadow nothing). A mono synth is `voices: 1` and
`mid.gate1` — explicit, per design rule 4. Bind straight into a voice group:
`keys = voice { notes: mid }`.

- `voct<i>` = `(note − 57) / 12` (MIDI 57 / A3 = 0.0 at 220 Hz); `vel<i>` is
  velocity `0..1`. Both hold after note-off so release tails keep pitch.
- Pitch bend (scaled by `bend` semitones, default 2, clamp `0..24`) is added
  into every `voct` output; the `bend` output carries that same bipolar value
  in v/oct units (`bend / 12` at full deflection) for routing elsewhere.
- `voices` `1..16`: each note-on claims a free voice round-robin; at capacity
  it steals the **oldest** sounding voice, inserting a one-sample gate gap so
  envelopes retrigger. A note-on that reuses a voice released on the same
  frame (a sequencer's note-off + note-on pair) gets the same gap, and so
  does a note struck again while it still sounds, which keeps its voice. Note
  identity is tracked, so note-off drops the right voice.
- `mode` applies only at `voices: 1`: `last` = newest key wins and previous
  held keys restore on release (legato — the restore does **not** re-gap or
  retrigger); `lowest` = the lowest held key sounds (bass-pedal style). A
  press after every key was released on the same frame is a new note and
  retriggers.
- `cc: [74, 1]` maps `cc1` to controller 74, `cc2` to the mod wheel, etc.
  (≤ 4 entries, each clamped `0..127`, only the first four read); each `cc<k>`
  is `0..1`, smoothed by a fixed ~3 ms one-pole. Unmapped slots output 0.
- `at` is channel pressure `0..1`. Sustain (CC 64) defers note-offs until the
  pedal releases; it can also be mapped like any controller (`cc: [64]`) to
  drive a `piano`'s or `soundboard`'s `pedal`. `channel` `0` = omni (default), else `1..16`; velocity-0
  note-ons are note-offs. CC 123 (All Notes Off, also implied by 124..127)
  releases every key, still honoring a held pedal; CC 120 (All Sound Off)
  drops every gate at once. All tracker state survives hot reload. Editing
  `voices` or `channel` releases the held notes the new setting cannot track
  (fewer voices, one voice, another channel), so none hangs.

## `dcblock`

`dcblock` — inputs `in_l` 0, `in_r` 0, `cutoff` 10; outputs `out_l`,
`out_r`. A first-order high-pass filter that removes DC offsets below the
cutoff frequency (clamped `1..40` Hz; changes are smoothed around 20 ms, but
the first sample starts at the patched cutoff, so there is no startup sweep). Protects speakers
and downstream dynamics processors from sub-bass drift. Silence is exact, and
all internal filter states migrate during hot reload.

## `stereo`

`stereo` — inputs `in_l` 0, `in_r` 0, `width` 1, `balance` 0, `mono` 0, `swap` 0;
outputs `out_l`, `out_r`, `mid`, `side`, `corr`. A stereo field utility.
*   `width` (clamped `0..2`, default 1): Adjusts Mid/Side width. `0` = mono, `1` = identity,
    `2` = doubled side (and zero mid). Smoothed around 20 ms.
*   `balance` (clamped `-1..1`, default 0): Equal-power balance panner. `-1` = hard left,
    `1` = hard right, `0` = center (which attenuates each side by -3 dB). Smoothed around 20 ms.
*   `mono` (default 0): Gate. While `>0.5`, both outputs carry the average of left and
    right, taken after `balance`.
*   `swap` (default 0): Gate. While `>0.5`, swaps the left and right outputs.
*   `mid` / `side`: Outputs. `(l + r) / 2` and `(l - r) / 2` of what leaves `out_l` and `out_r`.
*   `corr`: Output. Real-time stereo correlation value between `-1.0` (fully out
    of phase) and `1.0` (identical in phase), accumulated using a 300 ms exponential window.
    0 when either side is silent.

## `place`

`place { az: 90, dist: 0.3 }` — puts one mono sound somewhere around the
listener's head, for headphones. Inputs `in` 0, `az` 0, `el` 0, `dist` 1;
outputs `l`, `r`, `room`. For a whole mix, speakers or a room, use
[`stage`](#stage); the guide is
[Place sounds around you](../how-to/place-sounds-around-you.md).

*   `az`: degrees round the head. 0 is ahead, 90 the right ear, -90 the left,
    180 behind. It wraps, so a rising ramp circles clockwise for ever.
*   `el` (clamped `-90..90`): degrees up. 90 is overhead. The built-in
    measurements stop at -40; below that a source keeps its -40 tone and moves
    only in time between the ears.
*   `dist` (clamped `0.1..100`): metres from the middle of the head. The ear is
    at about 0.08, so 0.12 is a few centimetres from it.
*   `l`, `r`: what each ear hears. No room: `place` alone sounds dry and close.
*   `room`: `in` at the level a shared reverb should get. It stays put as a
    source moves away while `l` and `r` fall, and falls as one comes inside
    1 m. Cable it to a reverb or to `stage.room_in`.
*   `rolloff` (config, `0..2`, default 1): level beyond 1 m falls as
    `dist^-rolloff`. 1 halves it for each doubling, as in the open air; 0 keeps
    the level fixed.
*   `approach` (config, `0..1`, default 0): how much of the natural rise inside
    1 m to keep. At 0 the nearer ear stays as loud as it was at 1 m and the
    farther ear and the room fall away instead, so close does not mean loud.
    At 1 it is physical: almost 30 dB louder at 0.12 m than at 1 m.
*   `doppler` (config, `off`/`on`, default `off`): with `on`, sound takes
    `dist / 343` seconds to arrive, so moving sources bend in pitch and a jump
    in `dist` chirps.
*   `file` (config): a head table made by `tools/hrtf.py`, for ears other than the
    built-in ones. Relative to the patch. A file that is not such a
    table prints a warning and the built-in head is used.
*   `head` (config, cm, default 8): head radius, which sets the time between
    the ears. Give the one `tools/hrtf.py` prints for your table.

Every input can be modulated at audio rate, but a place is taken up every
32 samples at 48 kHz (0.67 ms) and glided to in between. A sound directly to
one side reaches the far ear 0.65 ms late. Delay through the module is 8
samples plus 0.23 ms.

## `stage`

`stage { az1: -30, dist1: 2, az2: 90, dist2: 0.2 }` — the final mix as a
place: up to 16 mono sources round the listener in one room, for headphones
and, if you list some, for any set of loudspeakers. With no settings at all it
is headphone stereo: `voice -> s.in1`, `s.[l, r] -> out.[left, right]`.

Per source, `N` from 1 to 16:

*   `inN` 0, `azN` 0, `elN` 0, `distN` 1: as on [`place`](#place).
*   `lvlN` 1 (clamped `0..8`): its level.

The whole stage:

*   `in_l` 0, `in_r` 0: a stereo signal added as it is, for parts that should
    stay ordinary stereo and for `place` outputs. On speakers these play from
    30 degrees left and right.
*   `room_in` 0: extra mono signal for the room, such as `place.room`.
*   `level` 1 (clamped `0..8`): the final level, room and bed included.
*   `width` 1 (clamped `0..4`): multiplies every `az`, stopping at the side.
    0 folds the stage to straight ahead; sources behind stay behind.
*   `depth` 1 (clamped `0..100`): multiplies every `dist`.
*   `turn` 0: degrees added to every `az`: the stage revolves round the listener.
*   `room` 0.3 (clamped `0..8`): level of the room, both echoes and tail. 1 is
    what a real room of this size and decay would give, 0 is none.
*   `decay` 0.4 s (clamped `0.05..20`): time for the tail to fall 60 dB.
*   `damp` 0.4 (clamped `0..1`): how dull the walls are.
*   `size` (config, `[width, depth, height]` in metres, `1.5..60` each, default
    `[6, 8, 3]`): the room. The listener is in the middle. A source past a wall echoes as
    if just inside it.
*   `rolloff`, `approach`, `doppler`, `file`, `head`: as on `place`, for every
    source.

Speakers (config):

*   `speakers`: the direction of each loudspeaker in degrees, up to 16, in any
    order. The first is `ch1`. Without this, `ch1`..`ch16` are silent.
*   `heights`: how high each one is, in degrees up from ear level (default 0).
*   `distances`: metres from the listener to each (`0.1..50`). Near ones are
    delayed and turned down to match the farthest. Leave it out if they are
    equally far.

Outputs: `l`, `r` are always the headphone mix; `ch1`..`ch16` are the speaker
feeds, to cable to `out.ch1`... Both are there at once. A source between
speakers plays from the two or three round it at constant power. Speakers have
no ear filters and no `approach`: a source inside 1 m sounds no closer than the speaker
itself, so close work is for headphones.

A slot whose input is silent costs nothing once its echoes are done. Sixteen
moving sources take about a quarter of one core here, sixteen still ones about 13%.

## `compressor`

`compressor { sidechain: internal }` — inputs `in_l` 0, `in_r` 0, `side_l` 0,
`side_r` 0, `threshold` -18, `ratio` 4, `knee` 6, `attack` 0.01, `release` 0.1,
`makeup` 0, `mix` 1; outputs `out_l`, `out_r`, `gain`, `gr`. A stereo-linked,
feed-forward log-domain compressor.
*   `sidechain`: Config. Can be `internal` (uses audio inputs `in_l`/`in_r` as the detector level)
    or `external` (uses sidechain inputs `side_l`/`side_r`).
*   `threshold` (clamped `-120..0`, default -18): Target threshold in dBFS.
*   `ratio` (clamped `1..1000`, default 4): Compression ratio.
*   `knee` (clamped `0..40`, default 6): Soft-knee width in dB. `0` = hard knee.
*   `attack` / `release` (clamped `0.0001..10`, default 0.01 / 0.1): Time constants in seconds
    of the branching one-pole on gain reduction (dB). The detector target is
    peak-held for `min(release, 20 ms)` before release starts, so the gain does
    not ripple through the troughs of bass (a 50 Hz sine at 1 ms attack stays
    under 0.1 % THD) and steady tones settle at the static curve of their peak.
*   `makeup` (clamped `-40..40`, default 0): Output gain makeup in dB.
*   `mix` (clamped `0..1`, default 1): Linear dry/wet interpolation (no gain boost for identical signals).
*   `gain`: Output. Linear gain reduction factor (excluding `makeup` and `mix`).
*   `gr`: Output. Current gain reduction in positive dB.

## `gate`

`gate { sidechain: internal }` — stereo-linked noise gate / downward
expander. Inputs `in_l` 0, `in_r` 0, `side_l` 0, `side_r` 0, `threshold` -40
dBFS (`-120..0`), `ratio` 10 (`1..1000`: below the threshold the cut
grows by `ratio - 1` dB per dB under, so 2 is a gentle expander and 10 and up
a gate), `range` 60 dB (`0..120`, the most it cuts: 12 for
a duck that never closes), `attack` 0.001 s (opening), `hold` 0.02 s
(`0..0.25`, capped at 16384 samples), `release` 0.1 s (closing; like
`attack`, `0.0001..10`); outputs
`out_l`, `out_r`, `gain` (linear), `gr` (dB of cut), `open` (1 while the
held level is at or above the threshold, else 0: a gate signal from audio).
The detector is the louder side's peak, held for `hold` so it does not
chatter through zero crossings or a short dip; set `hold` to at least half
the lowest period you gate. `sidechain: external` keys it from
`side_l`/`side_r` instead (a kick opening a pad, a drum bus gated by its
own close mic).

```text
g = gate { threshold: -45, range: 30, release: 80ms }
snare_room -> g.in_l
snare_room -> g.in_r
```

## `transient`

`transient` — stereo-linked transient shaper. Inputs `in_l` 0, `in_r` 0,
`attack` 0 dB (`-24..24`), `sustain` 0 dB (`-24..24`); outputs `out_l`,
`out_r`, `gain` (linear). A fast and a slow envelope follower disagree at an onset;
`attack` is the gain added (or, negative, taken) at the sharpest onsets,
fading as the slow follower catches up over about 20 ms. Two followers with
a short and a long release disagree in a decay; `sustain` is the gain
reached deep in a tail (a gap of 12 dB counts as full). A steady tone is left
alone, level-independent: there is no threshold. Both at 0 is an exact
pass. `attack: 6` puts snap back on a soft kit; `sustain: -9` dries a
roomy one; `sustain: 6` blooms a pluck.

## `crossover`

`crossover` — three-band Linkwitz-Riley (24 dB/oct) band split. Inputs
`in_l` 0, `in_r` 0, `low` 200 Hz, `high` 2000 Hz (each `20..0.45*rate`; `high`
is held at or above `low`); outputs `low_l`, `low_r`, `mid_l`, `mid_r`,
`high_l`, `high_r`. The three bands sum back to the input's magnitude
exactly (within 0.05 dB; the sum is an allpass, so phase shifts around the
splits). Each band is −6 dB at its split. Process each band, then sum the
bands by cabling them to the same input. For two bands, set `high` = `low`
and cable both `mid` and `high` into the upper one; leaving `mid` out dips the
sum 2.5 dB at the split. [Recipes](../how-to/recipes.md): multiband compression and dynamic EQ.

## `eq`

`eq` — inputs `in_l` 0, `in_r` 0, `hp_freq` 0, `low_freq` 120, `low_gain` 0,
`mid1_freq` 500, `mid1_gain` 0, `mid1_q` 0.707, `mid2_freq` 2500, `mid2_gain` 0,
`mid2_q` 0.707, `high_freq` 10000, `high_gain` 0, `lp_freq` 0, `low_q` 1,
`high_q` 1; outputs `out_l`, `out_r`.
A stereo parametric mastering equalizer with 20 ms parameter smoothing; the
first sample starts at the patched settings, so there is no startup sweep.
Consists of six cascaded biquad sections per channel:
1.  **HPF**: `hp_freq: 0` bypasses it (the default). Positive values enable a second-order high-pass, clamped `5..0.45*rate`, Q fixed to `0.707`.
2.  **Low Shelf**: Low shelving filter. Frequency clamped `5..0.45*rate`, gain clamped `+/-24` dB. `low_q` (`0.3..3`, default 1) shapes the corner: 0.707 is the plain shelf with no bump, the default 1 has a slight resonant bump past the corner (the original shelf, bit-identical), 2 and up a pronounced passive-EQ-style bump and dip; under 0.707 the shelf is gentler and wider.
3.  **Mid1 Peaking**: Peaking/bell filter. Frequency clamped `5..0.45*rate`, gain clamped `+/-24` dB, Q clamped `0.1..18`.
4.  **Mid2 Peaking**: Peaking/bell filter. Frequency clamped `5..0.45*rate`, gain clamped `+/-24` dB, Q clamped `0.1..18`.
5.  **High Shelf**: High shelving filter. Frequency clamped `5..0.45*rate`, gain clamped `+/-24` dB. `high_q` as `low_q`.
6.  **LPF**: `lp_freq: 0` bypasses it (the default). Positive values enable a second-order Butterworth low-pass, clamped `5..0.45*rate` (−3 dB at the corner, 12 dB/oct): tame a top end, or with `hp_freq` make a band.

Zero-gain sections are optimized with exact bypass coefficients.

## `clipper`

`clipper { mode: hard }` — inputs `in_l` 0, `in_r` 0, `threshold` -1, `drive` 0,
`mix` 1; outputs `out_l`, `out_r`. An oversampled stereo mastering clipper.
*   `mode`: Config. Can be `hard` (hard digital clipping at threshold) or `soft`
    (normalized tanh soft clipping at threshold).
*   `threshold` (clamped `-120..0`, default -1): The level it clips at, in dBFS. Filtering back
    down from 4x can overshoot it, by 2 dB on a sine driven 12 dB past it, so put a
    [`limiter`](#limiter) last when the ceiling matters.
*   `drive` (clamped `-40..40`, default 0): Input gain boost applied before clipping in dB.
*   `mix` (clamped `0..1`, default 1): Linear dry/wet interpolation (no gain boost for identical signals).

Internally oversampled at 4x by two polyphase allpass half-bands (flat to
20 kHz, images and aliases between 22 kHz and the 4x Nyquist down 99 dB).
The `mix` blend happens at 4x, so dry and wet leave through the same filters
in phase: a parallel blend has no comb, and `mix` 0 is that flat round trip.
`hard` mode adds first-order antiderivative anti-aliasing for the partials
past the 4x Nyquist.

## `saturate`

`saturate` — stereo bus saturation. Inputs `in_l` 0, `in_r` 0, `drive` 0 dB
(`-12..36`), `bias` 0 (`-1..1`), `mix` 1 (linear dry/wet); outputs `out_l`,
`out_r`. A tanh curve at 4x oversampling (the clipper's oversampler, with
`mix` blended at 4x so dry and wet stay in phase), level-compensated: small signals
pass at unity whatever the `drive`, and `drive` lowers the level where it
bends (about `1/drive`: at 12 dB a −12 dBFS peak comes out 2.4 dB lower),
so turning it adds harmonics and density, not loudness. `bias` offsets the
curve for even harmonics (a tube-ish second harmonic; 0 is purely odd); the
DC that makes is removed by a 5 Hz high-pass. Unlike `clipper` it has no
ceiling: it is colour before the clipper and limiter, not a peak control.
`drive: 3, bias: 0.2` is glue on a bus; `drive: 12, mix: 0.4` is parallel
grit.

## `limiter`

`limiter { true_peak: on }` — inputs `in_l` 0, `in_r` 0, `threshold` -0.1, `release` 0.05; outputs `out_l`, `out_r`, `gain`, `gr`.
A stereo-linked peak limiter with a fixed 2.0 ms lookahead.
*   `true_peak`: Config, `on` (default) or `off`: detect inter-sample peaks (below).
*   `threshold` (clamped `-24..0`, default -0.1): Target ceiling threshold in dBFS.
*   `release` (clamped `0.001..2`, default 0.05): Release time in seconds.
*   `gain`: Output. Current linear gain reduction factor.
*   `gr`: Output. Current gain reduction in positive dB.

With `true_peak: off` it guarantees a hard sample-peak ceiling at the threshold with a 2.0 ms lookahead
(96 samples at 48 kHz, which is also its latency). The gain reduction each
sample needs is peak-held over the lookahead (or `min(release, 20 ms)` if
longer, so bass does not ripple the gain), released with the `release` time
constant, then box-filtered over the whole lookahead: the gain ramps down
across the full 2 ms and arrives exactly as the peak does. A 50 Hz sine under
6 dB of reduction stays below 0.01 % THD.

With `true_peak: off` it limits sample peaks only, and the waveform a DAC
reconstructs between samples can overshoot the threshold: by 1.6–2.3 dB on
dense masters, by 3 dB on a sine at fs/4 whose samples straddle its crests.
`true_peak: on` feeds the same detector a 4x-oversampled estimate (ITU-R
BS.1770-4 Annex 2 style: a 12-tap-per-phase polyphase interpolator), holding
the reconstructed peak under the threshold: steady tones up to about
0.36 fs (17 kHz at 48 kHz) stay under it; a lone crest falling between the
4x points can still pass by up to 0.2 dB, as in any 4x meter. It costs 6 more samples of latency
(2.125 ms at 48 kHz) and three 12-tap dot products per channel per sample.
It is the default; `off` is for a limiter used as an
effect, or where the 0.125 ms of extra latency matters.

## `follow`

`follow { mode: peak }` — envelope follower / audio→CV bridge. Inputs `in` 0,
`attack` 0.01 s, `release` 0.1 s (both clamped `0.0001..10`), `thresh` 0.1
(`0..8`); outputs unipolar `env` and `gate`. It rectifies `in` (peak: `|in|`; rms: `in²`), smooths it with an
asymmetric one-pole attack/release detector, and emits the linear amplitude as
`env` (`≥ 0`, `0..1` for input within ±1, unclamped above — a hot signal reads
honestly). `gate` rises when `env` exceeds `thresh` and falls at `0.75 · thresh`
(fixed hysteresis, so it does not chatter near the threshold). Config `mode`:
`peak` (transient-reactive, for ducking off a kick) or `rms` (energy/loudness,
for following a sustained part). No sensitivity knob — scale a weak source at
the cable. Example — audio-derived sidechain duck:

```text
f = follow { mode: peak, attack: 5ms, release: 120ms }
kick -> f.in
pad  -> m.in2
f.env -> m.lvl2 : -0.4
```

## `sampler`

`sampler { file: "kick.wav", loop: off, slices: 1, play: trig }` — WAV file playback. Inputs `trig` 0,
`pitch` 0 (v/oct, clamped ±24), linear `level` 1, `start` 0, `reverse` 0; outputs `out`, `eos`, `out_l`, `out_r`.
Loads the file at graph build; `out` is any channel count mixed to mono, `out_l`/`out_r` are the sides
of a stereo file (any other file gives `out` on both). It plays back with 4-point
Hermite interpolation. Playback rate is `(file_rate / engine_rate) * 2^pitch`, so a file
recorded at any rate plays at correct pitch and `+1 v/oct` doubles it. Faster
than unity (pitched up, or a file recorded above the engine rate) it reads
pre-filtered half-rate copies built at load (clean up to five octaves up), crossfading
between neighbours, so partials pushed past Nyquist fade out instead of
folding back as inharmonic tones; at or below unity it reads the file itself. A rising
edge on `trig` restarts from the beginning at full level while a voice still
sounding fades out over a fixed 5 ms, so a
retrigger does not click. **It also plays once at load, whether or not `trig`
is patched.** To keep a hit silent until its first trigger, use `play: gate`
(which also stops it when the gate falls) or put a gated `vca` after it.
A live edit that turns `loop` on, or names a file where the last one was
missing, starts it too.
Config `loop`: `off` stops at the end and emits a one-sample `eos` pulse; `on`
wraps. Both seams — the loop wrap and the end of a one-shot — slew out their
step over 5 ms instead of cutting (the output stays continuous; timing and
`eos` are unchanged), so a file not cut on a loop point bumps rather than
clicks. Config `play`: `trig` plays on whatever `trig` does after its rise;
`gate` sounds only while `trig` is high and fades out over the same 5 ms when it
falls (no `eos`), waits for its first gate instead of playing at load, and with
`loop: on` gives a held loop that stops. Quote the WAV path. Relative paths start in the directory of the
declaring patch or subpatch, wherever the command runs. Absolute paths work directly. A missing,
empty or unreadable WAV reports its path and produces silence. Reads PCM 16/24/32-bit and 32-bit float WAVs.

**Chopping.** `start` is read on each `trig` and says where to begin. With
`slices: N` (1..1024) the file is N equal pieces, `start` is the piece's number
from 0, and only that piece plays (`loop: on` loops it); a sliced file waits
for its first `trig`, and a number past the last piece is silent. With one
slice `start` is a fraction of the file and playback runs to its end (`loop:
on` then wraps to the top of the file, not to `start`). Slices
played in order at pitch 0 give back the original without gaps or clicks.

**Reverse.** `reverse` above 0.5 plays the file, or the chosen slice, from its
end to its start. It is read when the note starts, like `start`, so a tracker
column can turn single hits round. `start` still counts from where playback
begins: `0.25` skips the last quarter of a reversed file. Loops, `eos` and
pitch work the same both ways.

```text
brk = sampler { file: "samples/break.wav", slices: 32 }
song.gate1 -> brk.trig      # lane brk.cva 0123 4a6. ...
song.cva1 -> brk.start
song.cvb1 -> brk.reverse    # 1 = this hit backwards
```

```text
s = sampler { file: "samples/loop.wav", loop: on }
clk -> s.trig
0.083333 -> s.pitch     # +1 semitone
s.out -> amp.in
```

## `rec`

`rec { file: "take.wav", secs: 30 }` — records a signal to a WAV file. Inputs
`in_l` 0, `in_r` 0, `gate` 1; no outputs (a sink, like `scope`). While `gate`
is high it captures the stereo input into a preallocated buffer (`secs` seconds,
clamped `1..600`), and writes a 32-bit float stereo WAV to `file` when the graph
is torn down (session end, by Ctrl-C, `kill` or logout, or hot reload). With `gate` unpatched it records
continuously until the cap. For an offline `render`, this drops one clean take
alongside the main mix (to measure a part offline, `render --tap` needs no
`rec` in the patch; see [CLI](cli.md#render)). A topology reload starts a new take. The outgoing and
incoming recorders both capture during the crossfade. Each completed take gets
the first available filename: `take.wav`, `take.2.wav`, `take.3.wav`, and so on.
The recorder reports its final path or write error. Quote output paths;
relative recording destinations start in the working directory.

```text
r = rec { file: "take.wav", secs: 20 }
mix.out_l -> r.in_l
mix.out_r -> r.in_r
```

## `plugin`

`plugin { file: "Surge XT", id: "", params: [], set: [], midi: off }` hosts a
third-party CLAP plugin, headless. Inputs `in_l` 0, `in_r` 0, `gate` 0, `voct` 0,
`vel` 0.8, `p1..p8` 0; outputs `out_l`, `out_r`. Details and limits:
[CLAP reference](clap.md); a walk-through:
[Load a CLAP plugin into a patch](../how-to/host-clap-plugins.md).

- `file` is a bare name looked up as `<name>.clap` in `$CLAP_PATH`, `~/.clap`,
  `/usr/lib/clap`, `/usr/local/lib/clap`, or a path (`~/` allowed). `id`
  picks one plugin from a multi-plugin file (default: the first).
  `ratsnest plugins` lists what is installed; `ratsnest plugins <file>` lists
  ids and params.
- `params` names (quoted; or numeric ids) the params `p1..p8` drive, in
  order. Each is normalized `0..1` across the param's range (stepped params
  round) and sent when it changes. A listed param is always driven, so set
  its base (`p1: 0.4`); `ratsnest plugins <file>` prints each default as a
  p base. Unlisted params keep the plugin's defaults.
- `set` fixes any number of params once, at load: `"Name=value"` strings,
  the value written as the plugin displays it (`"A Osc 1 Type=Wavetable"`,
  `"A Filter 1 Cutoff=800 Hz"`) or as a number in the param's own range.
  Applied in order, so a type can come before the params it renames;
  `params:` binds afterwards and may name those. This is the patch's
  preset: `ratsnest plugins <file> "Name=value"...` lists the params as the
  sets leave them.
- `gate` rising through 0.5 plays `voct`'s note (`0` = A3, MIDI 57) at
  velocity `vel`; falling releases it. The nearest semitone is the note, and
  the rest of the pitch follows as a tuning expression, held notes included,
  if the plugin takes CLAP notes ([Notes](clap.md#plugin-module-hosting)). A new
  semitone while the gate is high is a slur (new note on, then the old one
  off), so a tracker `~` glides a mono/legato plugin patch; keep vibrato
  wider than a quarter tone off `voct` (drive a pitch param instead). `vel`
  rests at 0.8 and cables add to it: write `vel: 0` where one drives it. Mono. With `midi: on`, keyboard MIDI goes straight to
  the plugin too, for polyphony.
- Blocks of 64 samples: everything into the plugin (audio, notes, params)
  comes out 64 samples later (1.3 ms at 48 kHz).
- A plugin that is missing, will not load, lacks a listed param, or cannot
  take a `set` value prints a warning and runs silent; the patch still checks and plays. A topology
  reload starts the plugin fresh; param edits glide.

```text
synth = plugin { file: "Surge XT", midi: on, voct: -2 }
seq.gate -> synth.gate
seq.cv -> synth.voct
synth.out_l -> out.left
synth.out_r -> out.right
```

## `extin`

`extin` — external audio capture from PipeWire. No inputs; output `out` (mono,
±1). Live only: under `play` it captures from a PipeWire input port (wire it to
a source in your patchbay); under offline `render` there is no capture
transport, so it outputs silence (exactly like `midi`). Latency is about one
audio block. Underruns emit silence, overruns drop the oldest samples. If
playback stalls while capture runs on, the backlog adds delay; whatever goes
unused for 2 s, beyond 5 ms kept for jitter, is then skipped with a 5 ms slope.
Route it like any source:

```text
ext = extin
ext.out -> filter.in
filter.lp -> out.left
```

## `grains`

`grains { secs: 4, seed: 1 }` — granular processor: a classic open-source core (record/
freeze buffer + grain scheduler + 64-voice grain player) with the blend
section left to cables (`xfade`/`mix` for dry/wet, `delay` or a patched
feedback loop, `reverb`, `stereo`). Mono `in`, stereo out. Inputs: `in` 0,
`freeze` gate 0 (halts recording; grains keep reading; unfreeze crossfades
back over ~5 ms; frozen from the first sample it holds an empty buffer and is
silent, so let it record before the gate rises), rising-edge `trig` (seeds exactly one grain), `position`
0.5 (0 = newest audio / file start, 1 = oldest / file end — freezing never
re-maps it), `scatter` 0 (per-grain random position offset), `size` 0.1 s
(5 ms..2 s, capped at a quarter buffer), `pitch` 0 v/oct (±4 oct, plain
resampling — upward shifts alias, like the hardware), `density` 10 grains/s
(0..200; 0 = external `trig` only), `jitter` 0.5 (0 = periodic stream, 1 =
Poisson cloud; the mean rate stays `density`), `shape` 0.5 (window morph:
0 boxcar → 0.5 triangle → 1 Hann), `spread` 0.5 (random pan width; 0 =
center), `reverse` gate (latched per grain; plays the window backward).
Outputs `out_l`, `out_r`, and a one-sample `onset` pulse per seeded grain.
Configs: `secs` buffer length 0.25..60 s, default 4, rounded up to a power of
two samples (at 48 kHz the default holds 5.46 s, which is where `position` 1
reads); `file` (quoted WAV path, first 60 s) preloads
the buffer (same path rules as `sampler`), disables the record head, and makes `in`/`freeze` inert (missing
file = silence) — for even slices of a break, `sampler { slices: }` is
simpler; `seed` (default 1) makes every random draw repeatable, and each voice
of a `voice` group gets its own stream from it. All grain
parameters latch at onset, so `sh`/`random` into `position`/`pitch` with a
clocked `trig` gives per-grain modulation compositionally. Extra seeds beyond
64 voices drop silently; output is loudness-normalized (`1/√N`). Determinism
means two instances fed the same input and freeze gate hold identical
buffers — multi-player-per-buffer patches for free.

```text
g = grains { secs: 4, seed: 7 }
src -> g.in
hold -> g.freeze
drift -> g.position : 0.3
g.out_l -> verb.in_l : 0.8
g.out_r -> verb.in_r : 0.8
```

## `modal`

`modal { modes: 64 }` — physical resonator: a parallel bank of up to 128
bandpass modes on a stretched-harmonic series (Rings' modal model). Inputs
`in` 0 (excitation audio through a brightness-tracked lowpass), `freq` 220 Hz,
`v_oct`, rising-edge `strike` (internal mallet: a filtered, energy-normalized
impulse), `structure` 0.25 (partial spacing: below 0.25 compressed/drum-like,
0.25..0.3 perfectly harmonic, then stretching toward bell/bar at 1),
`brightness` 0.5 (spectral tilt of decay and exciter color), `damping` 0.5
(decay time, exponential across ~4 decades of Q), `position` 0.25
(strike-position comb; 0.5 nulls the even partials, the fundamental always
sounds). Outputs `out` plus `odd`/`even` partial groups (`out = odd + even`).
Config `modes` 2..128, default 64, rounded up to even — the voice-quality/CPU knob — or
`ratios: [1, 1.594, 2.136, ...]` (mutually exclusive with `modes`): explicit
mode placement at multiples of the fundamental, list order = mode index
(list the fundamental first; the position comb and odd/even split follow list
order). With `ratios` given, `structure` becomes a stretch/compress warp
`w = 2^((structure - 0.25) * 2)` on the listed ratios — exact as written at
the 0.25 default. Each ratio clamps to at most 64; an empty list, more than
128 entries, a non-positive entry, or combining with `modes:` is a patch error. The drumkit voices in
`patches/lib/kit/` are built on this (membrane and metal ratio sets; see
docs/attribution.md). Bowed and blown textures come from `noise -> vca -> m.in` with slow `vca.cv`.
Like Rings, it reads `freq`/`v_oct`/`structure`/`brightness`/`damping` every 32
samples (`position` is ramped per sample; `strike` and `in` are sample-exact).
A `strike` also reads them on the spot, at most once per 32 samples, so a hit
sounds the pitch and tone that arrive with it. Modes still ringing move to the
new pitch and add to the hit, in or out of phase;
the fundamental clamps to a quarter of the sample rate (12 kHz at 48 kHz).
Rings runs at 48 kHz; here the Q ladder is scaled by `rate / 48 kHz` so a
mode's decay is the same in seconds at every rate.

## `string`

`string { seed: 1 }` — extended Karplus-Strong string (Rings' string models).
Inputs `in` 0 (excitation audio, brightness-tracked lowpass + DC blocker),
`freq` 220 Hz, `v_oct`, rising-edge `strike` (seeded noise-burst pluck shaped
by position and brightness), `structure` 0.25 (bipolar dispersion: below 0.24
a curved-bridge nonlinearity — gongs, sitars; 0.24..0.26 pure string; above
0.26 dispersion, which draws the partials together instead of stretching them
like a piano's: at 0.3 the 12th sounds at 11.8 times the fundamental, at 0.4 the
2nd to 4th at 1.96, 2.82 and 3.63, and higher settings are clangorous; above
~0.82 adds rattle noise that also shakes the pitch),
`brightness` 0.5 (loop FIR tone and exciter color), `damping` 0.5 (decay
0.07 s..~18 s, exponential; ≥ 0.95 crossfades to infinite sustain — a drone),
`position` 0.25 (pluck point and pickup comb). Outputs `out` (pickup-combed
voice, Rings' mix) and `aux` (raw pickup tap; `out + aux` is the bare loop).
Config `seed` (default 1): equal seeds repeat plucks exactly; each voice of a
`voice` group gets its own stream from it. Reaches ~5.9 Hz at 48 kHz
and clamps at a quarter of the sample rate. The fundamental lands within a cent
of the pitch asked for, whatever `brightness`, `damping` and `structure` do to
the loop, up to where the rattle starts; the curved bridge detunes hard, high
plucks by a few cents (9 flat at 1760 Hz and `structure` 0).
Like Rings, controls are read every 32 samples and the loop delay, pickup
position, dispersion and phase compensation are ramped per sample; `strike` and
`in` are sample-exact, and a `strike` also reads the controls on the spot, at
most once per 32 samples, so a pluck takes the pitch and tone that arrive with it.
Away from 48 kHz the loop FIR's rolloff, the pluck burst's level and the pluck
comb's longest period are rescaled so a pluck sounds the same at any rate.

## `pluck`

`pluck { seed: 1 }` — a guitar string: pulled aside, let go, and losing its
overtones at the rate measured on a recorded classical guitar. `string` is the synthetic
cousin, with a harp-to-drum range; `pluck` is for something that should pass as
strings. Inputs `in` 0 (audio driven into the string), `freq` 220 Hz, `voct`,
`strike` (a rising edge plucks), `vel` 0.8 (level, and brightness with it),
`position` 0.18 (where it is plucked, as a share of its length; harmonics at
multiples of 1 / position go missing), `hardness` 0.5 (0 is a thumb, 0.5 a
fingernail, 0.7 a pick), `decay` 8 s (time for the fundamental of A3 to fall
60 dB; lower strings ring longer, higher ones shorter), `highs` 1 (how long
the overtones last, `0.05..20`; 8 is a steel string), `mute` 0 (a hand on the string: 0.3 is a palm
mute, 0.7 stops it), `stiffness` 1 (stretches the overtones; 0 is a perfect
harmonic series), `noise` 0.3 (the scrape of the pluck),
`pickup` 0 (0 hears the bridge, as an acoustic guitar's body does; above 0 it
is a magnet that share of the string from the bridge, 0.12 near the bridge,
0.24 near the neck, `0..0.5`). Output `out`.

Without `pickup` it needs a box: run it through `lib/guitar-body.sub` or
`lib/nylon-body.sub`. With `pickup` run it through an `svf` near 3 kHz for the
coil, then an `overdrive` and `lib/cabinet.sub`. Several strings into one amp
is one guitar; do not give each its own.

A strike latches `voct`, `vel`, `position`, `hardness` and `noise`. A
pitch that is still sliding when the strike arrives plucks a string of the
wrong length and thumps, so let pitch jump on struck notes and slide on tied
ones (`lib/lead-guitar.sub` shows how). The other inputs are read every 32
samples and the pitch ramps between.

## `bow`

`bow { seed: 1 }` — a bowed string: two waveguides that meet under the bow,
where the string sticks to the hair and slips. Inputs `freq` 220 Hz, `voct`,
`speed` 0 (how fast the bow moves, and so the level: 0 lifts it and the string
rings down; negative is the other stroke), `pressure` 0.4 (a share of the most a
clean note can take at that speed and place; below about 0.25 the note thins
to a whistle, above about 0.8 it growls and goes flat), `position` 0.15 (share of
the string between bow and bridge, `0.02..0.5`; harmonics at multiples of
1 / position go missing, and playing closer needs more pressure),
`brightness` 0.6 (loss filter, 1.5 to 17 kHz), `decay` 1 s (how long the
fundamental rings once the bow leaves), `noise` 0.1 (grain of the hair, `0..1`;
`seed` picks its stream). Output `out`: the force on the bridge, near ±1 at
`speed` 1 before any body. It is a thin sawtooth on its own: run it through
`lib/violin-body.sub`.

Cable an envelope to `speed`, not to a `vca` after it, or the attack has no
bite. The higher the note, the less pressure it takes: `voct -> x.pressure :
-0.05` keeps a wide part clean. The note lands within 5 cents of the pitch asked
for up to about 900 Hz and sags further above that when pressed, as real strings
do. `speed`, `pressure` and `noise` are read every sample, the rest every 32 and
ramped. The string runs at twice the sample rate. Example: `patches/bow.patch`.

## `body`

`body { freqs: [...], levels: [...], q: 20 }` — the wooden box of an
instrument: up to 96 resonances at fixed frequencies (Hz) and levels (dB, the
gain at the peak). They share one `q`, so a mode at 100 Hz rings for 0.4 s
and one at 3 kHz for 0.015 s, which is how wood behaves; `modal` gives its
modes about equal ring times and sounds like metal. Inputs `in` 0, `size` 0
(octaves: 1 is a box twice as big, an octave lower), `width` 0.6 (0 is mono;
above 500 Hz the two sides hear the modes in different phase). Outputs `l`,
`r`. No dry signal passes. Fitted lists for real instruments are in
`lib/guitar-body.sub`, `lib/nylon-body.sub`, `lib/violin-body.sub` and
`lib/cello-body.sub`. The lists must be equally long; `size` and `width` are
read every 32 samples.

## `piano`

`piano { seed: 1 }` — one physically modelled piano note: a felt hammer
striking one to three stiff, slightly detuned strings. Inputs `gate` (rising
edge = strike; held = damper up; falling = damper down), `voct` (A3 = 0, so
keys A0..C8 are -2.75..+3.25; the nearest key picks the string design and the
exact pitch sets the tuning), `vel` 0 (`0..1` -> hammer speed 0.25..6 m/s;
**base 0, so cable velocity in**, or write `vel: 0.6` for a fixed dynamic),
`hardness` 0.5 (felt stiffness, ×0.25..×4: voicing, mellow to bright),
`detune` 1 (unison spread multiplier, `0..8`; 0 = perfectly in tune, dead-sounding),
`decay` 1 (string sustain multiplier, `0.05..8`), `stretch` 1 (Railsback
octave stretch, `0..2`, 0 = equal temperament; 1 is about -20 cents at A0
and +30 at C8), `pedal` 0 (`0..1`: lifts this note's damper, continuously,
so half-pedal works), `noise` 1 (action noises, `0..4`; 0 = strings only). Output `out` (the strings' force on the bridge: patch
it into a `soundboard`). `voct`, `vel`, `hardness`, `detune`, `decay` and
`stretch` are read at the strike only; there is no pitch bend. A `voct` that
jumps to another key while `gate` is held (a tracker slur, `~E4`) strikes that
key at the current `vel`; bends and glides do nothing. Config `seed`
(default 1) sets the small unison detunings; every voice of a group shares it.

What it models, per key (designs are computed once at init):

- **Hammer:** a mass on a power-law felt spring, F = K·c^p (p 2.3 bass to
  3.0 treble), solved implicitly against the strings each sample. Harder hits
  compress the felt further, so the spectrum brightens with velocity on its
  own; contact lasts ~4 ms in the bass to ~0.3 ms at the top.
- **Strings:** a digital waveguide per string, split at the strike point
  (1/8 of the length, nearer the end in the treble), with frequency-dependent
  loss and an allpass dispersion cascade fitted to the stiff-string partial
  law f_k = k·f0·√(1 + B·k²) (B ~5e-5 in the low tenor to ~2e-2 at C8; fitted
  to ~4.5 kHz, within a few cents in the middle and ~10 in the deep bass).
- **Unisons:** one string A0..F#1, two to C3, three above, detuned by under
  two cents (seeded). A shared bridge term makes the in-phase motion decay
  2–4× faster than the out-of-phase motion: the prompt sound then the long
  aftersound, with beating between them.
- **Dampers:** felt drops in ~8 ms on note-off unless `pedal` holds it;
  F6 and above have no dampers and always ring out.
- **Action noises** (`noise`): the key bottoming on the keybed 3 ms after
  the strike (a ~95 Hz thud, growing with vel²), the hammer's wooden knock
  (~1.1 kHz, strongest in the treble), and on release the damper felt
  landing on the ringing string (a short hiss scaled by the string's level)
  plus the key's return thud. Together they sit ~20-28 dB under the tone's
  peak at forte; nothing sounds on release when the pedal or the undamped
  top octaves leave the string free.

Levels: mezzo-forte (`vel` 0.5) C4 peaks near -26 dBFS, fortissimo near -11,
pianissimo (0.1) near -41; early loudness is voiced even across the keys.
Silent voices idle (no CPU) after ~100 ms below -100 dBFS. A voice stolen
for a different key is cut with a 4 ms fade. One voice per note, so use a
`voice` group: `alloc`/`chord` (with `vel: 0`, so the cable owns it) or
`midi` (up to 16 voices). Patches: `patches/piano/` (`grand.patch` for a MIDI keyboard).

```text
mid = midi { voices: 16, cc: [64] }
keys = voice { notes: mid }
keys.p = piano {}
mid.gate -> keys.p.gate
mid.voct -> keys.p.voct
mid.vel -> keys.p.vel
board = soundboard {}
keys.p -> board.in
mid.cc1 -> board.pedal
board.l -> out.left
board.r -> out.right
```

## `guitar`

`guitar { strings: nylon, seed: 1 }` — one string of a guitar, learned
from recordings. `strings` is `nylon` (a classical guitar), `steel` (a
steel-string acoustic) or `electric` (the clean signal of a magnetic pickup:
add the amp and the cabinet yourself). Inputs `gate` (rising edge = pluck; falling = the
finger damps the string), `voct` (A3 = 0; open strings run from E2 at -1.417 to
E4 at 0.583), `vel` 0 (`0..1`; **base 0, so cable velocity in**, or write
`vel: 0.6`), `string` 0 (`1` = high E to `6` = low E, `0` = whichever plays the
note lowest on the neck), `decay` 1 (ring time multiplier, `0.05..8`), `body` 1
(the thump of the box, `0..4`), `noise` 1 (finger or pick noise, `0..4`),
`release` 0.12 s (how long a damped note takes to fall 60 dB), `mute` 0
(`0..1`: a palm resting on the strings at the bridge), and the fretting hand:
`bend` 0 (semitones, `-12..24`), `vibrato` 0 (cents, `0..400`) and `glide`
0.45 s (how long a bend takes). Output `out`.

Two small neural networks run once, at the pluck. One writes the level, the
decay and the beating of up to 80 partials from the string, the fret and the
velocity; the other writes the kick to six body resonances and ten bands of
pluck noise. After that the note is a bank of decaying sine waves, so nothing
neural runs per sample.

- `vel`, `string`, `decay`, `body`, `noise` and `mute` are read at the pluck.
- `voct` bends the ringing string: vibrato and slides work under a held gate,
  and each partial changes level with the body's response as it moves. A jump
  of more than half a semitone in one sample plucks instead (a tracker slur,
  `~E4`). Pitches outside the neck sound, with the timbre of the nearest fret.
- The same pitch differs from string to string, as on the instrument. Give each
  string its own `guitar` and its own track to play real fingerings
  (`patches/guitar/fireside.patch`, and `fireside-steel.patch` for steel).
- `mute` at 1 is a recorded palm mute; the settings between are the network's
  own guess. A mute shortens the ring and darkens it, least on the low E, which
  keeps its pick edge. Only the electric was recorded muted, so nylon and steel borrow
  the change it makes to the electric's strings.
- `bend` and `vibrato` can change while a note rings. A bend that is already set
  when the note is plucked is there from the start; one that changes later eases
  in and out over `glide`. Vibrato runs near 4 Hz, a little uneven, and pulls
  the string up from its fret, or lets it down if it is bent. 25 is what the
  recorded player does on a plain note; a wide rock vibrato is 60 to 100. In a tracker, give the
  track a `cva` for the bend and a `cvb` for the vibrato
  (`patches/guitar/lead.patch`).
- For distortion, sum the strings of one guitar before the amp, so that chords
  grind (`patches/guitar/chug.patch`, a double-tracked palm-muted riff).
- No two plucks are identical. `seed` picks the instrument's own unevenness
  from fret to fret and the order of the variation; a render repeats exactly.

A hard low E peaks near -10 dBFS. A note costs less as its high partials die,
and nothing once it is silent. `release` is written by hand.
The bend and vibrato follow the pace, direction and shape measured on 53
recorded bends and 85 vibrato notes; no network is involved, because in those
recordings a string with vibrato rings about as long as one without.
[Attribution](../attribution.md) lists the recordings; `tools/train_guitar.py`
repeats the training.

```text
trk = tracker { file: "tune.trk" }
g1 = guitar { strings: steel, string: 1 }
trk.s1.gate -> g1.gate
trk.s1.voct -> g1.voct
trk.s1.vel -> g1.vel
g1 -> out.in
```

## `bass`

`bass { seed: 1 }` — one string of an electric bass, learned from recordings
that mix its direct signal with a miked amp, so it needs no amp after it. It
runs on the engine of [`guitar`](#guitar). Inputs `gate` (rising edge = pluck;
falling = the finger damps the string), `voct` (A3 = 0; open strings run from
E1 at -2.417 to G2 at -1.167), `vel` 0 (`0..1`; **base 0, so cable velocity
in**, or write `vel: 0.6`), `string` 0 (`1` = G to `4` = low E, `0` = whichever
plays the note lowest on the neck), `decay` 1 (ring time multiplier,
`0.05..8`), `body` 1 (the low thump of the pluck, `0..4`), `noise` 1 (the short
knock above it, `0..4`), `release` 0.12 s (how long a damped note takes to fall 60 dB), `mute`
0 (`0..1`: a palm resting on the strings at the bridge), the fretting hand
`bend` 0 (semitones, `-12..24`), `vibrato` 0 (cents, `0..400`) and `glide`
0.45 s (how long a bend takes), and two of its own: `pick` 0 (`0` = fingers,
`1` = a pick) and `tone` 1 (the knob on the bass: `1` = open, `0` = rolled
off). Output `out`.

- `vel`, `string`, `decay`, `body`, `noise`, `mute`, `pick` and `tone` are read
  at the pluck, so each note can have its own.
- `pick` and `tone` were recorded at their two ends. The settings between are
  the network's own guess. `tone` takes away what is above 1 kHz.
- The bass itself was recorded at one level per note. How `vel` changes a note
  is measured on two other basses: a harder pluck gains 2 dB a doubling at the
  bottom and far more above 500 Hz. So a soft note is dark rather than quiet;
  cable a `vca` after the bass for a fade.
- `mute` makes each partial die faster, in proportion to its frequency. 0.4 is
  lightly damped strings, 1 a full palm mute.
- The recordings cover the open strings to the 12th fret. Pitches outside that
  sound, with the timbre of the nearest fret.
- Slurs, bends and vibrato work as they do on `guitar`. Their pace and shape
  were measured on a guitar.
- For chords, or to choose the fingering, give each string its own `bass` and
  its own track (`patches/bass/last-ferry.patch`, a solo). One `bass` is enough
  for a line.
- To slide between notes, put a `func { slew: time }` in the `voct` cable and
  open it with the tracker's `slide`, so that only slurs take time to arrive
  (`patches/bass/loading-dock.patch`, fingers and then a pick).
- No two plucks are identical. `seed` picks the instrument's own unevenness
  from fret to fret and the order of the variation; a render repeats exactly.

It costs what a `guitar` costs: a note gets cheaper as its high partials die,
and is free once it is silent.
[Attribution](../attribution.md) lists the recordings.

```text
trk = tracker { file: "tune.trk" }
b = bass { tone: 0.6 }
trk.bass.gate -> b.gate
trk.bass.voct -> b.voct
trk.bass.vel -> b.vel
b -> out.in
```

## `cello`

`cello { seed: 1 }` — a bowed cello, one voice, learned from recordings. It
holds for as long as the gate does, and `vel` and `voct` keep shaping it while
it sounds. Inputs `gate` (rising edge = the bow bites; falling = it lifts),
`voct` (A3 = 0; open strings C2 G2 D3 A3 are -1.75, -1.167, -0.583 and 0),
`vel` 0 (`0..1`, how hard the bow plays **right now**; **base 0, so cable
velocity in**, or write `vel: 0.6`), `string` 0 (`1` = A to `4` = C, `0` =
whichever plays the note nearest the nut), `vibrato` 0 (cents
either way, `0..400`, at about 5.4 Hz, easing in after the bow bites; 15 is
gentle, 30 is wide), `pressure` 0
(`-2..1`: a light, veiled bow to a hard, bright one), `noise` 1 (bow noise,
`0..8`), `attack` 0.12 s (about how long a medium stroke takes to speak; harder
strokes are quicker) and `release` 1 (a multiplier on the ring after the bow
lifts, `0.02..50`). Output `out`.

Every 192 samples (4 ms at 48 kHz) a small neural network turns string, pitch and `vel` into the
level of up to 160 harmonics and 20 bands of noise. Between those moments the
levels glide. Nothing neural runs per sample.

- **Swells:** ramp `vel` under a held gate (`.4>` in a tracker). The tone
  brightens as it grows, as recorded. 0.25, 0.6 and 1 are the recordings' pp,
  mf and ff, 16 dB from softest to loudest; below 0.12 the note fades to silence.
- **Slurs:** a jump of more than half a semitone under a held gate (`~E4`)
  moves the finger while the bow keeps going. A new gate is a new bow stroke.
- **Vibrato and slides** work through `voct` too. Each harmonic changes level
  as it crosses the body's narrow peaks, which is most of what makes a vibrato
  sound like wood and not like a pitch wheel.
- `pressure` follows a law measured on a string bowed by a robot arm; the
  recordings themselves only vary in loudness.
- It is dry, with no room at all. Put a `reverb` after it
  (`patches/cello/tideline.patch`).
- `seed` picks the variation from stroke to stroke; a render repeats exactly.

A hard note peaks near -3 dBFS. A sounding voice costs 0.3% (high) to 1% (low
C) of a core, a silent one nothing. Vibrato, slurs and short attacks are
written by hand: the recordings are single, slow, steady notes.
[Attribution](../attribution.md) lists the sources; `tools/train_cello.py`
rebuilds the weights.

```text
vc = cello { vibrato: 18 }
trk.line.gate -> vc.gate
trk.line.voct -> vc.voct
trk.line.vel -> vc.vel
vc -> out.in
```

## `drum`

`drum { kind: kick, seed: 1 }` — one drum or cymbal of a hard-hit rock kit,
learned from recordings. `kind` is `kick`, `snare`, `tom` (high), `floor` (the
low tom), `hat`, `ride` or `crash`. Output `out`. Inputs, the first four read
at the stroke:

| Input | Default | |
|---|---|---|
| `gate` | 0 | a rising edge is a stroke; its length does nothing |
| `vel` | 0 | `0..1`; **base 0, so cable velocity in**, or write `vel: 0.8` |
| `open` | 0 | the hat's opening, 0 shut tight .. 1 wide open |
| `stroke` | 0 | `ride`: 1 is the bell. `hat`: 1 is the foot closing it, no stick |
| `attack` | 1 | the snap of the stick, `0..4` |
| `voct` | 0 | tunes the drum and its click, against the recorded pitch |
| `decay` | 1 | ring time multiplier, `0.05..8` |
| `damp` | 0 | `0..1`: a hand on the drum. 1 chokes a crash |

Use one `drum` for each drum of the kit, however fast it plays. A stroke adds
to whatever still rings, so rolls and double kicks build up as they do on a
real drum, and nothing is cut off.

- `vel` runs from ghost notes to full strokes, about 9 dB for each halving, and
  changes the tone as well as the level. Below the softest stroke recorded (12
  to 25 dB down) the sound only gets quieter.
- `open` also works after the stroke: one `hat` plays every opening, and a
  closed stroke after an open one shuts it.
- `voct`, `decay`, `damp` and `open` move the ringing drum. The noise in a
  drum (the wires, the wash of a cymbal) stays where it is when `voct` moves.
- No two strokes are identical. `seed` changes the variation; a render repeats
  exactly.
- Every hit sounds 32 samples after its gate (0.7 ms), always.

How it works: a small neural network runs once per stroke and writes how much
energy goes into each tone and each of 32 bands of noise. A drum has 8 to 20
tones and a cymbal 128 or 192; they ring and die by themselves, so nothing
neural runs per sample. The first 11 to 32 ms are a recorded stroke, the
nearest in loudness of 10 to 14 stored per drum.

A full stroke peaks between -3 and +3 dBFS on every drum, so a kit needs a
`mix`: the hat 10 dB down, for a start (`patches/drums/rock.patch`). The drums
were recorded close and dry; give them a room. Eight strokes a second cost
about 0.5% of a core on a drum and 1% on a cymbal.
[Attribution](../attribution.md) lists the recordings; `tools/train_drum.py`
repeats the training.

```text
trk = tracker { file: "beat.trk" }
hat = drum { kind: hat }
trk.hat.gate -> hat.gate
trk.hat.vel -> hat.vel
trk.hat.cva -> hat.open
hat -> out.in : 0.3
```

## `soundboard`

`soundboard` — the shared body for `piano` voices; patch their summed `out`
into it, once per instrument. Inputs `in` 0, `pedal` 0 (`0..1`), `body` 0.4 (`0..1`),
`resonance` 0.5 (`0..2`); outputs `l`, `r`. Three parallel parts:

- the bridge signal itself through a 70 Hz radiation high-pass (a
  soundboard barely radiates the lowest fundamentals);
- `body`: an eight-line feedback delay network (2.9–18.3 ms paths, ~0.3 s
  low-frequency decay, darker as it decays), spread to stereo;
- `resonance`: 88 sympathetic strings tuned to the keys, panned bass-left,
  excited by everything that sounds. `pedal` lifts their dampers (a ~17 ms
  glide; half-pedal is continuous); F6 and above are always free, so even
  dry playing has a faint halo.

Controls are read every 32 samples.

## `overdrive`

`overdrive { model: midhump }` — voiced guitar overdrive/distortion.
A pre-emphasis filter → anti-aliased waveshaper → tone stack, with a clean⇄
shaped blend. Inputs `in` 0 (mono), `drive` 0.5 (pre-gain into the curve, up to
~2^14× on `hardclip`; ranges run hot so the sustain keeps grinding, not just the
attack), `tone` 0.5 (sweeps the tone lowpass), `level` 0.5 (output gain, -12 to
+12 dB; 0.5 is unity), `mix` 1 (dry/wet; lower it for the transparent "clean blend" of the
`midhump`/`transparent` voicings — ~0.5). Output `out`. All four controls clamp
to `0..1` (a `drive: 2` reads as 1). They are read every 32 samples: `drive`
then ramps per sample and `mix`/`level` are smoothed over 5 ms, but `tone`
steps, so a fast audio-rate tone sweep is coarser than the other inputs. Config `model`:
`midhump` (default, soft clip after a low cut), `transparent` (mild, more
headroom), `hardclip` (hard clip, huge gain, dark), `scooped` (mids cut), `bright`
(open-topped soft clip), `fuzz` (two cascaded stages), `clean` (flat-voiced
soft clipper). Anti-aliased by antiderivative anti-aliasing + 4× oversampling
(reuses the clipper's oversampler), so even the `hardclip` stays clean.
The clean share of `mix` takes the same 4x round trip, so a blend does not
comb.
Recommended `mix`: 0.5 for `midhump`/`transparent`, 1.0 for the rest. Cascade two
for extra saturation, or use `model: fuzz`. Patches written with the older model
names still load and sound the same.

## `tube`

`tube { stage: warm }` — one 12AX7 gain stage and the capacitor that feeds
it, the building block of a guitar preamp. Chain several for high gain
(`lib/metal-amp.sub` uses four). Inputs `in` 0, `drive` 0 dB (`-40..60`),
`tight` 20 Hz (`5..2000`), `top` 12000 Hz (`200..20000`), `bias` 0 V
(`-5..5`). Output `out`.

- **Levels.** `in` times `drive` is volts at the grid, and 1.0 at the output
  is 100 V at the plate. So a guitar goes into the first stage at `drive: 0`,
  and a real amp's coupling between stages, which divides the plate's signal
  by about two, is `drive: 34`. The signal comes out upside down, as it does in a tube:
  the next stage then clips the other side.
- `stage` picks the circuit: `warm` (220k plate, about 37 dB of gain),
  `bright` (100k plate, 36 dB) or `cold` (39k cathode, 7 dB), which sits near
  cutoff and flattens one side of the wave early. A `cold` third stage is the
  grind of a modern high-gain amp.
- `tight` is a 6 dB/octave low cut before the tube. Raise it on one early
  stage to keep low chugs from turning to mush.
- `top` is a 6 dB/octave high cut after it.
- `bias` moves the resting point: negative is colder, starved and lopsided.

The grid conducts when it is driven past the cathode. That limits the
wave and charges the capacitor, so a hard hit pushes the tube colder for a
moment and the sound ducks and blooms back. The curve is solved from the
circuit with Koren's tube equations and runs at 4x oversampling. The output
has a 5 Hz DC blocker.

## `tonestack`

`tonestack { model: modern }` — the passive treble/middle/bass network of a
guitar amp. Inputs `in` 0, `bass`, `mid`, `treble` 0.5 (all `0..1`); output
`out`. A third-order filter solved from the network's resistors and
capacitors, so the knobs interact as they do on an amp. It only ever cuts:
expect 3 to 10 dB less out with everything at noon, and a scoop near 500 Hz.
`model` is `modern` (47k slope resistor), `crunch` (33k, more mids),
`vintage` (56k), `clean` (100k, a deep scoop) or `chime` (100k, small treble
capacitor, bright). Put it after the preamp's distortion for a modern amp, or
between two `tube`s for an older one. `bass` is a log pot.

## `poweramp`

`poweramp` — a push-pull tube power amp. Inputs `in` 0, `drive` 0 dB
(`-40..60`), `presence` 0.5, `depth` 0.5, `sag` 0.3 (all `0..1`). Outputs
`out` (limits near ±1) and `supply` (1 at rest, down to 0.5 at full load with
`sag: 1`). `presence` lifts the highs above 2.5 kHz and `depth` the lows
around 110 Hz, each by up to 9 dB. As in an amp, where both come from easing
off the negative feedback, they fade as the stage clips. `sag` lets loud
playing pull the supply down in about 12 ms; it recovers in about 120 ms, so a chord squashes and
swells back. Small signals pass at unity plus `drive`. 4x oversampled.

There is no speaker in it. Follow it with `lib/cab-4x12.sub`, or a high-gain
amp sounds thin and fizzy.

## `fm`

`fm { algo: dual, ratios: [...], levels: [...] }` — a 6-operator
phase-modulation voice (classic operator-FM family, locally designed; see
`docs/attribution.md`). Six sine operators with per-operator 4-segment
time/level envelopes; routing from a named algorithm set or a custom edge
list. Mono; polyphony via `voice` groups.

Inputs: `gate` 0 (rising fires all envelopes and, with `sync: on`, resets
phases if the voice is silent; unpatched gate = silence), `freq` 220 Hz, `v_oct` 0,
`vel` 1 (does nothing until `vel_sens`, or `vel_curve` with `vel_depth`, is
set), per-op `lvl1..lvl6` 0 (added to `levels`, sum clamped 0..1),
`ratio1..ratio6` 0 (added to `ratios`), `fbmod` 0 (adds to every op's `fb`, sum clamped 0..1;
named apart from the `fb` config array so the DSL can tell them apart).
Outputs: `out` (straight sum of the carriers — gain-stage at the cable) and
post-envelope per-op taps `op1..op6` (pan/process carriers separately, or
tap a modulator to drive another module's FM input).

Routing: an edge a→b adds a's output to b's phase; ops with no outgoing
edge are carriers. Named algorithms: `free` (the default: no edges — additive sine
stack), `triad` (2→1, 4→3, 6→5), `dual` (3→2→1, 6→5→4), `cascade`
(6→5→4→3→2→1), `crown` (2..6→1), `weave` (6,5→4→2, 3→2, 2→1). `algo:
custom` reads `route` as flat pairs — `route: [2,1, 3,2]` = 2→1, 3→2.
Pairs must be integral 1..6, no self-edges, no duplicates, acyclic; a
malformed route fails `check`; hot reload keeps the last good graph.

Configs (all arrays are per-op, padded with the slot default; more than six
entries is an error): `ratios` (all 1), `levels` (`[1,0,0,0,0,0]` — ops 2..6 stay off
until asked), `fixed` (per-op Hz; >0 pins the op off `v_oct`/`ratio` for
clicks and body resonances), `fb` (0..1; `fb[k] > 0` is itself the
self-edge — never put self-edges in `route`. The op's phase is pushed by
2.5·fb rad times the average of its last two enveloped outputs, taken
before its level, so `fb` means the same timbre on any op whatever its
`levels`/`lvl`/`vel`. Measured on a held carrier: 0 is a sine, ~0.6 a saw-like
1/n spectrum, 0.8 the brightest clean saw (inharmonic floor below −40 dB), and
only past ~0.9 does it turn to noise), `vel_sens` (0..1; op level ×=
(1−sens)+sens·vel; default 0), `t1..t4` segment seconds (defaults 0.002, 0.1,
0.4, 0.2; 0 = one-sample jump), `l1..l3` segment levels (`0..1`, defaults 1,
0.75, 0.5), `curve` (`lin`/`exp`/`log`/`quad`, default `lin`,
as in `adsr`; rising segments take the attack shape — `exp` or `log` is the
natural percussive fall), `sync` (`on`/`off`, default `on`: a gate
rise resets every operator phase only when each carrier's envelope × level
is below −60 dB, so notes from silence start identically while a retrigger
of a still-ringing voice carries its phases on rather than stepping — a
click; `off` never resets).
Envelope: gate rise runs 0→l1 over t1 → l2 over t2 → l3 over t3 and holds
l3; gate fall runs to 0 over t4, always from the current level. A level-1
modulator at envelope peak drives ±4π radians (index ≈ 12.6). `fm {}` bare
is a plain gated sine (op 1 only).

Operator waveform per op, `waves` (bareword array, default `sine`): `half`
(half-wave rectified), `abs` (full-wave rectified, octave-up), `quarter`
(bright windowed pulse), `fold` (triangle-wavefolded). All are DC-centered;
rich waves and high-index/high-frequency FM can alias. Ratio-mode operators
can also exceed Nyquist; use `additive` for a sine bank that removes out-of-band partials. An unknown name is a validation error — e.g. `waves: [sine, abs, fold, sine, abs, fold]`.

Keyboard scaling, latched from `v_oct` at the gate's rising edge (so a
mid-note pitch glide never warps level or envelope): `key_break` (scalar
`v_oct` where scaling is neutral, default 0), `key_level` (per-op level
octave-exponent, `level ×= 2^(key_level·(v_oct−break))` — negative thins
modulators up high), `key_rate` (per-op envelope-time octave-exponent,
`times ×= 2^(−key_rate·(v_oct−break))` — positive shortens decays up high).
All default 0 (no scaling).

Classic 6-op compatibility (what `tools/syx2patch.py` writes; see
[DX7 SysEx](dx7-syx.md)). All opt-in; a patch without them is unchanged, sample for
sample:

- `l4` (per op, default 0): the resting level. The release (`t4`) returns to
  it and the op stays there between notes — non-zero means the op sounds
  with no key down.
- `curve: db`: rate envelopes in the log domain. Levels are still
  amplitudes, but falls move at a constant dB/s, `t1..t4` become *the time a
  96 dB move would take* (a shorter move takes proportionally less), and
  rises jump to −50 dB, then climb toward +12 dB by steps scaled by the whole
  octaves left — fast off the floor, easing at the top. `keys`/`vel_curve`/
  `key_level` offsets shift the whole envelope in dB, so the attack shape
  sees the op's full level. `key_rate` still scales the times.
- `fb_from` (per op, operator numbers, 0 = itself): read another op's
  output into this op's feedback — a loop through several operators.
  `fb` may exceed 1 (up to 2.6, ±6.5 rad) from config; `fbmod` sums stay
  capped at `max(1, fb)`.
- `keys1`..`keys6`: per-op keyboard level curves as flat `(v_oct, dB)` pairs,
  piecewise linear, held flat past the ends, x non-decreasing — any number
  of pairs. `keys1: [-1, 0, 1, -12]` fades op 1 by 12 dB over two octaves.
- `vel` rests at 1, its maximum, so a cable needs `vel: 0` to be heard
  (`ratsnest check` warns); so do `alloc`'s and `chord`'s.
- `vel_curve` (shared `(vel, dB)` pairs) × `vel_depth` (per op, 0..1, default 0): a dB
  offset latched at the gate — velocity response as a curve, not a blend.
  `vel_sens` still applies live on top.
- `pitch_l` (four octave offsets, `-8..8`: L1, L2, L3, rest L4) and `pitch_t` (four
  segment speeds in seconds per octave of travel, default 0 = jump): a pitch envelope for
  every operator, fixed-frequency ones included. Each note starts it at
  L4; off unless `pitch_l` is given.

```text
mid = midi { voices: 4 }
keys = voice { notes: mid }
keys.ep = fm { algo: dual, ratios: [1, 1, 7, 1, 14, 1], levels: [.5, .3, .1, .45, .1, .15],
               t2: [.5, .07, .06, .45, .06, .09], l2: [.55, .25, .2, .5, .2, .25],
               l3: [.18, 0, 0, .15, 0, 0], fb: [0, 0, 0, 0, .23, 0], curve: log,
               vel: 0, vel_sens: [.6, .8, 1, .6, .8, 1] }
mid.gate -> keys.ep.gate
mid.voct -> keys.ep.v_oct
mid.vel -> keys.ep.vel
keys.ep -> out.left : 0.3
```

## `chorus`

`chorus { voices: 3 }` — stereo multi-voice modulated-delay chorus. Several
short delay taps with decorrelated LFO phases (L and R a half-cycle apart)
spread across the stereo field and summed with the dry signal, for widening
and thickening. Feed a mono source to both inputs to fan it into stereo.

Inputs: `in_l` 0, `in_r` 0, `rate` .5 Hz (LFO speed, `0..100`), `depth` .5
(0..1, delay swing), `mix` .5 (linear dry↔wet; the wet sum is scaled by
`1/voices`). Outputs: `out_l`, `out_r`. Configs: `voices` (1..4, default 3),
`delay` (base delay ms, `1..40`, default 12), `swing` (max swing ms at depth 1,
`0..20`, default 6), `shape` (`tri`/`sine`, default `tri`). No feedback
(that is the flanger regime — see [Recipes](../how-to/recipes.md#flanger-delay--lfo)).

## `phaser`

`phaser { stages: 6 }` — mono phaser: a cascade of first-order allpass stages
whose break frequency is swept by an internal LFO, summed with the dry signal
so moving notches sweep the spectrum. Feedback sharpens the notches.

Inputs: `in` 0, `rate` .3 Hz (`0..100`), `depth` .6 (0..1, sweep width),
`feedback` .3 (0..0.95, resonance), `mix` .5 (linear dry↔wet; 0.5 is the
deepest notches). Output: `out`. The sweep is fixed to 100 Hz..4 kHz
(geometric centre ~630 Hz; `depth` narrows it around that centre); there is no
centre-frequency or external sweep input. Configs: `stages` (2..12, default 6 — more stages = more notches),
`spread` (0..1, default 0 — stage-frequency stagger: 0 keeps all stages
coincident for tight Phase-90-style notches, higher fans them out around the
swept centre for wider, more vocal notches), `shape` (`tri`/`sine`, default `tri`).

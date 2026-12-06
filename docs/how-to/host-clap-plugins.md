# Load a CLAP plugin into a patch

The `plugin` module runs a third-party CLAP plugin (Surge XT, say) inside a
patch, headless: no plugin window and no saved plugin state. The patch sets
and drives everything. Port and config details are in
[`plugin`](../reference/modules.md#plugin); timing, search paths and limits
are in [CLAP reference](../reference/clap.md). For Surge XT in depth (which
oscillator for which job, tracker p-locks), the `ratsnest-surge` skill in
`.claude/skills/` is the long version.

## 1. Find the plugin and its params

`ratsnest plugins` lists every `.clap` on the search
path (`$CLAP_PATH`, `~/.clap`, `/usr/lib/clap`, `/usr/local/lib/clap`) with
the plugin ids inside. `ratsnest plugins "Surge XT"` adds each plugin's
params: id, quoted name, range, the value a fresh instance holds with the
plugin's own text for it, and that value as a `p` base, so you can copy a
name into `params:` and its base into `p1:`. (The value, not the declared
default: Surge XT declares every default as 0.) Extra `"Name=value"`
arguments are applied first, as `set:` would, and the listing shows what
they lead to, renamed params included:

```sh
ratsnest plugins "Surge XT" "FX A1 FX Type=Reverb 2" | grep 'FX A1'
#   "FX A1 Reverb - Decay Time"  0..1  = 0.475 [1.68 s] (p base 0.475)
```


## 2. Put it in the patch

```text
clk = clock { bpm: 480 }
seq = stepseq { steps: [0, .25, .58333], gates: [1, 0, 1] }
clk -> seq.clock

# notes from the sequencer, and from a keyboard under `play`
synth = plugin { file: "Surge XT", midi: on }
seq.gate -> synth.gate
seq.cv -> synth.voct

# an effect with one param driven; the name as `ratsnest plugins` prints it
fx = plugin { file: "Some Filter", params: ["Cutoff"], p1: 0.4 }
wob = lfo { freq: 0.1hz }
wob -> fx.p1 : 0.2
synth.out_l -> fx.in_l
synth.out_r -> fx.in_r
fx.out_l -> out.left
fx.out_r -> out.right
```


A worked patch: `patches/plugins/surge.patch`; a whole album built on Surge
XT, one oscillator per track: `patches/headless/`.

## 3. Write its preset with `set:`

There are no plugin GUIs and no
saved plugin state. Everything the plugin does comes from the patch: `set:`
(params fixed at load, written as the plugin displays them), the params in
`params:` (each driven by a `p` input, so cables modulate them like any
other base), notes from `gate`/`voct`/`vel`, and, with `midi: on`, the
keyboard. Unset params sit at the plugin's own defaults, so a synth plays
its init sound until the patch says otherwise. `set:` is the preset:

```text
bass = plugin { file: "Surge XT", voct: -2,
  set: ["A Osc 1 Type=Twist", "A Filter 1 Type=LP Vintage Ladder",
        "A Filter 1 Resonance=55 %", "A Amp EG Release=80 ms",
        "FX A1 FX Type=Distortion"],
  params: ["A Filter 1 Cutoff"], p1: 0.35 }
```

`set:` entries apply in order, one flush each, and the param list is
re-read after each: Surge renames an effect slot's params to fit its type,
so `"FX A1 Reverb - Decay Time=6 s"` must follow `"FX A1 FX Type=Reverb
2"`. Routings, wavetable choices and anything else a plugin keeps outside
its params are out of reach; a plugin state file is a possible next step.

**Check what a `set:` became.** A plugin may accept text it does not
understand: Surge maps an unknown enum name ("Burst Chirp") to the first
entry rather than refusing it. Run `ratsnest plugins <file> "Name=value"...`
and read the bracketed text before trusting a preset.


## 4. Drive params from cables or the tracker

Each name in `params:` becomes an input `p1`, `p2`, ... whose base is the
param's normalized 0..1 value. Cable anything onto it, as onto any base:
an `lfo`, an envelope, or a tracker `cva`/`cvb`/`cvd` column for a
per-row change (a p-lock: a row that sets a param and plays a note gives
that note the new value).

## Surge XT specifics

**Renders with Surge are not bit-identical.** Surge randomises oscillator
start phase and analog drift per note, so two renders of a patch differ
sample by sample (loudness agreed to 0.1 LU across three renders of
`patches/headless/window.patch`).

**Surge's velocity is flat above about 0.2.** Measured with Surge XT 1.3.4:
with `A Velocity > VCA Gain` at -48 dB a note gets about 8 dB louder from
`vel` 0.05 to 0.2 and no louder above that, and at the default 0 dB
velocity changes nothing. For accents, set `"A Velocity > VCA Gain=-48 dB"`
and scale the tracker's velocity into that range:
`song.vel2 -> synth.vel : 0.2`. Twist's engines respond to velocity on
their own as well. Surge releases a note whose velocity is 0.

**Params can be bound by id.** Surge renames an oscillator's params when its
type or Twist engine changes, but their ids stay: `params: ["627352114"]` is
Osc 1's Twist engine whatever it is set to, so a tracker column can switch
engines per row (`patches/riffs/engine-room.patch`).

# Load a CLAP plugin into a patch

The `plugin` module runs a third-party CLAP plugin (Surge XT, say) inside a
patch, headless: no plugin window and no saved plugin state. The patch sets
and drives everything. Port and config details are in
[`plugin`](../reference/modules.md#plugin); timing, search paths and limits
are in [CLAP reference](../reference/clap.md). Surge XT's measured quirks are in
[CLAP reference: Surge XT notes](../reference/clap.md#surge-xt-notes).

## 1. Find the plugin and its params

`./build/ratsnest plugins` lists every `.clap` on the search
path (`$CLAP_PATH`, `~/.clap`, `/usr/lib/clap`, `/usr/local/lib/clap`) with
the plugin ids inside. `ratsnest plugins "Surge XT"` adds each plugin's
params: id, quoted name, range, the value a fresh instance holds with the
plugin's own text for it, and that value as a `p` base, so you can copy a
name into `params:` and its base into `p1:`. (The value, not the declared
default: Surge XT declares every default as 0.) Extra `"Name=value"`
arguments are applied first, as `set:` would, and the listing shows what
they lead to, renamed params included:

```sh
./build/ratsnest plugins "Surge XT" "FX A1 FX Type=Reverb 2" | grep 'FX A1'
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

If the plugin is missing, or a name in `params:` or `set:` is not one of its
params, `check` still says `ok`: look for the `warning:` line, because the
module then runs silent.

`vel` rests at 0.8 and cables add to it, so write `vel: 0` in the `plugin`
before cabling a velocity in.

A worked patch: `patches/plugins/surge.patch`; a whole album built on Surge
XT, one oscillator per track: `patches/headless/`.

## 3. Write its preset with `set:`

Unset params sit at the plugin's own defaults, so a synth plays its init
sound until the patch says otherwise. List the params you want fixed in
`set:`, written as the plugin displays them:

```text
bass = plugin { file: "Surge XT", voct: -2,
  set: ["A Osc 1 Type=Twist", "A Filter 1 Type=LP Vintage Ladder",
        "A Filter 1 Resonance=55 %", "A Amp EG Release=80 ms",
        "FX A1 FX Type=Distortion"],
  params: ["A Filter 1 Cutoff"], p1: 0.35 }
```

Put a type before the params it renames: Surge renames an effect slot's
params to fit its type, so `"FX A1 Reverb - Decay Time=6 s"` must come after
`"FX A1 FX Type=Reverb 2"`.

Then check what each entry became. A plugin may accept text it does not
understand (Surge maps an unknown enum name to the first entry), so list the
params with your sets applied and read the bracketed values:

```sh
./build/ratsnest plugins "Surge XT" "A Osc 1 Type=Twist" "A Filter 1 Resonance=55 %"
```

## 4. Drive params from cables or the tracker

The first eight names in `params:` become the inputs `p1` to `p8` (any more are
ignored), whose base is the param's normalized 0..1 value. Cable anything onto
it, as onto any base: an `lfo`, an envelope, or a tracker value column (`cva`
to `cvh`) for a per-row change (a p-lock: a row that sets a param and plays a
note gives that note the new value).

## 5. Check the result

Render and measure it as usual ([Render and measure](render-and-measure.md)).
Two renders of a Surge patch are not bit-identical, and Surge's velocity
response is unusual; both are in
[CLAP reference: Surge XT notes](../reference/clap.md#surge-xt-notes).

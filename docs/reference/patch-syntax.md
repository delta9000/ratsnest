# Patch syntax

The grammar of `.patch` and `.sub` files, the units and note names a value
can carry, and the rules for voice groups and subpatches. Every module's
ports and configs are in [Modules](modules.md); the `.trk` song format is in
[Tracker file format](tracker-format.md).

## Signal conventions

- Every connection carries a float at audio rate. Audio/bipolar CV is normally
  `-1..1`; unipolar CV is `0..1`; pitch is volts/octave.
- Gates are high above `0.5`. “Rising edge” means crossing from `<=0.5` to
  `>0.5`; a trigger is one sample, while a gate has duration.
- Values in `{ ... }` set input bases or compile-time configs. Cables sum onto
  input bases. Configs (waveform, mode, arrays, seed) cannot be modulated. Config value
  types and enum entries are checked before a graph is installed.
- No normalling is implicit. Seeded modules are repeatable. Runtime state
  survives hot reload when module name and type remain unchanged; editing a
  `seed` starts that seed's random stream.
- Modules are voiced at 48 kHz and sound the same at other rates (`render
  --rate`, ratsnest.clap in a 44.1 or 96 kHz host): times, corners and decays
  are in seconds and Hz, white noise keeps its power per Hz (so at 96 kHz it
  reads ±1.41 full band, the same below 24 kHz), and impulses last one 48 kHz
  sample. tests/test_rate_invariance.cpp holds this to 0.5 dB. Random sources
  draw different sequences at different rates. The exception is a feedback
  loop made of cables: its delay is one sample, so it is shorter at a higher
  rate, and a loop whose sound depends on it changes.

## Statements

A patch is a list of statements, one per line. There are two kinds.

```text
osc = vco { freq: 110hz, wave: saw }   # a module declaration
osc -> filter.in                       # a cable
filter.lp -> amp.in : 0.5              # a cable with a gain (depth)
0.58333 -> osc.v_oct                   # a constant sums onto an input too
seq = stepseq { steps: [0, 0.25, 0.58333], gates: [1, 0, 1] }
```

- **Declaration:** `name = type { key: value, ... }`. Names and types are
  lowercase identifiers (`a-z`, digits, `_`; first character a letter or
  `_`). A name may contain dots (`lead.osc`); see [Voice groups](#voice-groups).
  The braces are optional when nothing is set. Keys are separated by commas,
  and newlines inside `{}` or `[]` do not end the statement.
- **Values:** a number (`0.5`, `-2`, `.25`), a number with a unit
  (`110hz`), a note name (`A4`, `C4v`), a bare word for an enum or a
  `param` (`saw`, `on`, `tune`), a quoted string (`"lib/kick.sub"`), or an
  array of those (`[0, 0.25, C4v]`). Numbers take no exponent or leading `+`,
  and `-` goes before a number only (`-A4v` is an error). A key names either an input, whose value
  becomes that input's *base*, or a config, which is fixed at compile time.
- **Parameters:** each may appear once in a block. A name the type does not
  take is an error, for `voice`, `param`, `input`, `output` and `subdef` too.
- **Cable:** `source -> dest.port [: depth]`. The source is `module`,
  `module.port`, or a numeric literal; the destination is `module.port`, or
  `module` alone for its `in` input. The depth is a number or a `param`
  name and multiplies the signal (default 1).
- **Port lists:** `verb.out_[l, r] -> out.[left, right] : 0.5` is one cable
  per port, paired in order. A side without a list is used for each:
  `osc -> bus.in_[l, r]`. Entries are names or whole numbers, joined to what
  stands before the bracket: `song.voct[1, 2] -> m.in[4, 5]`,
  `song.[voct1, gate1]`. A name may go on after the list
  (`wall.[l, r].in`), one list to a side; two lists must be the same length.
- **Tracker names:** a source may be `<tracker>.<track>.<column>`:
  `song.kick.gate` is the `gateN` of `track kick` in `song`'s `.trk`. Port
  lists work on it: `song.lead.[voct, gate] -> v.[voct, gate]`. See
  [`tracker`](modules.md#tracker).
- **Comments:** `#` to the end of the line.
- **Loops:** cables may form a loop, a module cabled to itself included. The
  loop is one sample late where it returns to whichever of its modules is
  declared first.
- `->` is the only arrow; `=>` is reported as a typo. `#` cannot be a sharp
  sign: write `Cs4`.

Every cable *sums* onto the destination input's base (rule 4: nothing is
normalled). An input with no cable and no value in `{}` reads its default,
which [Modules](modules.md) and `ratsnest describe <type>` list. An omitted
output means the module's first output: a bare `stepseq` reads its `cv`, a
bare `svf` its `lp`.

`out` is the built-in sink and is never declared: cabling into
`out.left`/`out.right` (or `out.in` for both sides) is how sound leaves the
patch. `check` and `render` warn when nothing reaches `out` (`check` not for
a file that declares an [`output`](#output)).

## Units

Unit suffixes are `hz`, `khz`, `ms`, `s` and `bpm`, lowercase, written
directly after the number (`2khz`, `250ms`). They are plain scale factors —
`khz` ×1000, `ms` ×0.001, the rest ×1. Inputs that measure something declare
it, and a suffix (or a note name) of the wrong kind is an error at its
line:col: `vco { freq: 90bpm }`, `delay { time: 2hz }`, `clock { bpm: 2hz }`
and `vco { freq: A4v }` (a v/oct note) all fail `check`. Frequency inputs
(`freq`, `cutoff`, the eq `*_freq`, the `tight` and `top` of `tube`, and the
`rate` of `chorus`, `crush`, `phaser`, `random` and `dust`) take `hz`/`khz`/`A4`, or a time, which is the period:
`lfo { freq: 53s }` takes 53 seconds a cycle (a value or a constant, not a
cable depth); times (`attack`, `decay`,
`release`, `hold`, `rise`, `fall`, delay and echo `time`/`slew`) take
`s`/`ms`; `bpm` takes `bpm`; `v_oct`/`voct` and the `in` and `root` of `retune` take `A4v`. A bare number fits
any input, and inputs that declare nothing accept any suffix. A subpatch
`param` or `input` default keeps its unit wherever it lands (`pitch = param
{ default: 220hz }` cabled to a `rise` fails), and a mismatch from an unfed
input's default reports at that default. A unit on a cable depth is checked
against the input the cable drives the same way: `lfo -> osc.freq : 20hz` is
fine, `lfo -> d.time : 2khz` is an error.

## Note names

Note names are numeric literals, usable anywhere a number is (`freq: A4`,
array elements, cable literals). Scientific pitch notation: an uppercase letter
`A`–`G`, an optional accidental — `s` = sharp, `b` = flat (`#` can't be used, it
starts a comment) — and one octave digit `0`–`9`, with `C4` = middle C and
`A4` = 440 Hz. A bare note is a **frequency in Hz**: `A4` (440), `Cs4` = `Db4`
(277.18), `A1` (55). So `vco { freq: A1 }` is `vco { freq: 55hz }`.

A trailing **`v` makes it v/oct** instead — octaves from `A3` = 0.0
(`voct = (midi − 57) / 12`), the domain where summed modulation transposes
musically. So `A4v` = `1.0`, `A3v` = `0.0`, `C4v` = `0.25`, `Bb2v` = `−0.9167`.
Feed a pitch straight into an oscillator (`A4v -> osc.v_oct`) or write melodies
as `stepseq { steps: [C4v, E4v, G4v] }` — the sequence carries pitch, not Hz,
so it tracks transposition and lands in tune through a `quant`.

A `…v` note is an **absolute** 12-TET pitch, not an interval. An offset summed
onto a `v_oct` input stays a bare fraction: `0.08333 -> osc.v_oct` is up a
semitone, `1 -> osc.v_oct` up an octave — no note-name form (the reference for
those is the base pitch, not `A3`). Use `…v` for the pitch itself, fractions for
the distance you move it.

## Voice groups

Declared names may contain a dot (`lead.osc = vco { ... }`); no new statement
type, just a name. A dotted declaration whose prefix isn't a `voice` group is
an ordinary module with a dotted name.

```text
poly = alloc { n: 3 }
clk -> poly.gate
key -> poly.voct

harp = voice { notes: poly }
harp.osc = vco { freq: 220hz, wave: tri }
harp.pluck = lpg { damp: 0.5, decay: 0.9 }
poly.voct -> harp.osc.v_oct     # bound bank, bare name: per-instance
harp.osc -> harp.pluck.in       # inside -> inside: instance-local
poly.gate -> harp.pluck.strike
harp.pluck -> out.in : 0.45     # inside -> outside: straight sum of voices
```

`name = voice { notes: <module> }` stamps every `name.<member>` declaration
once per voice, as `name.<member>#i`, counting from 0 (`#` starts a comment in source, so
instance names never collide with user names; `watch` shows `harp.osc#2`
like any node). A mistake in a member is reported once, under the name you
wrote. Voice count `n` is inherited from the module bound by
`notes:` — usually `alloc`, `chord` or `midi` — which must expose the indexed banks
(`gate1..N`; `voct`/`vel` follow the same convention — validation keys on
`gate1`); an
explicit `n:` on the `voice` block must match or it is a compile error.
A `tracker` has the banks but no count, so a group bound to one gets a single
voice.
Without `notes:`, `bed = voice { n: 8 }` is eight copies of its members and
nothing else: no bank, no gate to hold open. `n` is a whole number, `1..16`.

The copies are identical and run in step until a cable tells them apart.
`<group>.spread`, read inside the group, is a constant per voice, evenly spaced
from -1 (the first) to 1 (the last), and 0 for a single copy: the values of
`alloc`'s `spread`. It works with and without `notes:`; outside the group it is
an error.

```text
bed = voice { n: 8 }
bed.osc = vco { freq: 110hz, wave: saw }
bed.slow = lfo { freq: 0.1hz }
bed.amp = vca { gain: 0.5 }
bed.spread -> bed.osc.v_oct : 0.01        # detune: +/-12 cents
bed.spread -> bed.slow.phase : 0.4375     # stagger the lfos evenly
bed.osc -> bed.amp.in
bed.slow -> bed.amp.gain : 0.5
bed.amp -> out.in : 0.1
```

Without the `phase` cable the eight lfos peak together, at eight times one.
The depth that spaces `n` copies evenly around the cycle is `(n - 1) / (2 * n)`:
0.25 for 2, 0.375 for 4, 0.4375 for 8. At 0.5 the first and the last copy would
land on the same phase.

Each voice draws its own randomness: a member with a `seed` keeps it in voice
`#0` and gets a different one, fixed by that seed, in each other voice. `piano`
and `guitar` are the exceptions: every voice keeps the seed as written.

Cable resolution depends on where each endpoint lives:

1. **inside -> inside** (same group): instance-local, one cable per voice.
2. **bound module's bare bank name, read inside** (`poly.voct`,
   `poly.spread`): resolves to `<bank><i>` per instance, for every output
   family the bound module exposes. This shadows nothing — `alloc` has no
   mono output named `voct`, so that spelling is an error everywhere else.
   Bank families are 16-wide (`<stem>1..<stem>16`); a narrower run such as
   midi's `cc1..cc4` does not qualify, so bare `mid.cc` is an ordinary
   unknown-output error rather than a bank read.
3. **outside -> inside**: broadcast; the same source feeds every instance.
4. **inside -> outside**: the outside port receives the straight sum of all
   instances. No hidden `1/n` normalization — gain staging is the author's
   job via cable depth, same as every other sum in the DSL.
5. **one group -> another group**: every voice of the first feeds every voice
   of the second, so each receives the sum. To keep voices separate, put both
   members in one group.

A mono gate/voct stream (a sequencer, `stepseq`, `turing.bit1..8`, …) can only
express one held note at a time, so this is strum polyphony: each trigger
claims a fresh voice and older voices ring out through their own releases.
See `patches/strum.patch` for a complete three-voice recipe (clocked
random melody -> quantizer -> `alloc` -> a `vco` + `lpg` voice group), and
`docs/superpowers/specs/2026-07-11-voice-alloc-design.md` for the full design.

A held chord (several pitches, one gate) is `chord` instead of `alloc`: voice
i plays `p<i>`. A member may be a `sub`, so the tone is written once and
stamped per chord tone:

```text
ch = chord { n: 3 }
song.harm.gate -> ch.gate       # `track harm note cva cvb` in the .trk
song.harm.voct -> ch.p1
song.harm.cva  -> ch.p2
song.harm.cvb  -> ch.p3
pad = voice { notes: ch }
pad.v = sub { file: "lib/synth-voice.sub", attack: 0.6, slope: 0 }
ch.voct -> pad.v.voct
ch.gate -> pad.v.gate
pad.v -> strip.in               # the sum of the three voices
```

`patches/lib/poly-pad.sub` wraps exactly this (a voice group works inside a
`.sub`): `pad = sub { file: "lib/poly-pad.sub", n: 3 }` with `p1..pN` (one per voice, up to 8), `gate`.

## Subpatches

A subpatch is a reusable voice in its own file (convention:
`patches/lib/*.sub`) or an inline `subdef` template; instantiating one
stamps a namespaced copy at compile time, like voice groups. Five
declarations make it work; they look like modules but exist only at compile
time. Task-level walk-through: [Write a subpatch](../how-to/write-a-subpatch.md);
the shipped library: [Subpatch library](subpatch-library.md). Full design:
`docs/superpowers/specs/2026-07-18-subpatch-design.md`.

### `sub`

`k = sub { file: "lib/kick.sub", tune: G1 }` — instantiate a subpatch.
Exactly one of `file:` (quoted path, relative to the file containing the
`sub`) or `def:` (an in-file `subdef` name); every other key overrides a
`param` of that template (unknown keys are errors). An `input` is not a
param: `bus = sub { ..., makeup: 5 }` is refused with the cable to write,
`5 -> bus.makeup`. Either `file:` or `def:` may be a param of the enclosing
sub, so one wrapper takes any voice: `v = sub { file: voice }` inside
`chan.sub`, then `lead = sub { file: "chan.sub", voice: "saw.sub" }`. Instance ports patch
like module ports (`clk -> k.trig`, `k.main -> mix.in1`; bare `k` reads the
first declared output). Stamped internals stay addressable
(`0.1 -> k.kosc.v_oct`) — the declared interface is the stable surface, not
a wall. Same file, different params: separate instances, one parse.
Nesting is fine (16 deep, cycles rejected, at most 65536 modules or cables
once expanded); `sub` composes with `voice`
groups in both directions. Saving an included `.sub` hot-reloads every
patch using it.

### `subdef`

`td = subdef {}` — mark the `td.*` declarations that follow as an inline
template: they never run themselves, and `t = sub { def: td, tune: A2 }`
stamps them. Inside the body, params and ports are referenced with the
prefix (`freq: td.tune`); cables may not cross the template boundary. The
`demo.*` convention does not apply to inline templates. A `subdef` body may
not reference another `subdef` by `def:` (templates resolve only at the level
they are declared) — nest with file-based `sub { file: ... }` instead.

### `param`

`tune = param { default: F1 }` — a subpatch parameter (config `default:`
required, and it cannot name another param). Referenced by bare name as any
value in `{}` or inside an array, as a constant cable
source (`tune -> osc.v_oct`), or as a cable depth (`a -> b.in : tune`).
Where a config takes a word (`mode: soft`), its own words win over a param of
the same name.
Instantiation overrides replace the default before the body compiles; a
`param` is a compile-time value, not a signal. `file` and `def` cannot be
param names: in a `sub`'s braces they name the subpatch itself. Where the
default carries a unit, an override is a number, and any unit on it must fit.

A param may hold a path, for the `file:` of a `sub`, `tracker`, `sampler`,
`grains`, `place`, `stage` or `plugin` in the body. **A path starts at the file it was typed
in**, however many subs pass it on: one given by a patch is relative to the
patch, a `default:` is relative to the `.sub` declaring it. When there is
no such file but there is one beside the `.sub` whose module reads it (where
these paths used to start), that one is used. Absolute paths work anywhere.
A `rec`'s `file:` is an output, and starts in the working directory.

### `input`

`trig = input {}` — a subpatch input port (optional numeric `default:`,
read when no outside cable feeds the port — rule 4, nothing implicit
beyond the declaration). Inside the body it is a source
(`trig -> env.trig`); outside, a destination (`clk -> k.trig`). Multiple
outside cables sum; depths multiply through the splice. An input cannot be
cabled straight to an `output`: put a module (a `vca`) between them.

### `output`

`main = output {}` — a subpatch output port. Inside, a destination
(`amp -> main.in`); outside, a source (`k.main -> mix.in1`). The first
declared output is the instance's default (`k -> mix.in1`). Declaring
`param`/`input`/`output` makes the file a subpatch, a `.patch` included: it
cannot reference `out` outside a `demo.*` section, and compiled directly it plays as an
implicit instantiation with defaults — `demo.*` declarations (with
`demo.out` as the device sink) run only then, so every `.sub` can audition
itself: `mise run play -- patches/lib/kick.sub`. A constant cabled into one of
the file's own inputs (`F3v -> pitch`) is also only for the audition: an
instance's input reads what the instance is given.

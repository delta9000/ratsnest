# Subpatch library

The reusable voices, buses and helpers shipped in `patches/lib/`. Each is an
ordinary `.sub` file: instantiate it with `name = sub { file: "lib/x.sub",
param: value }` (the path is relative to the file that declares it), cable
into its inputs and out of its outputs, and override any param by name.
Params are compile-time values; inputs are signals that sum like any other
input (a value in parentheses is the input's default when nothing is
cabled, and an input without one rests at 0). The first output listed is
what a bare instance name reads. Pitch inputs are v/oct with 0 = A3; on a sub
with a `tune` param they transpose from it.

Every file also auditions itself: `mise run play -- patches/lib/kick.sub`
runs its `demo.*` section. The header comment of each file has more detail
and its own usage notes. How loud each one is at unity:
[measured output levels](../../.claude/skills/ratsnest-synthesis/references/lib-voices.md#measured-output-levels).
Syntax: [Subpatches](patch-syntax.md#subpatches).
Worked uses: [Recipes](../how-to/recipes.md) and
[Arrange and mix a song](../how-to/arrange-and-mix-a-song.md).
`tests/test_docs.cpp` fails if a `.sub` in `patches/lib/` is missing here or
declares a param, input or output this page does not name.

The kit voices in `lib/kit/` share one contract: `trig` fires a hit,
`accent` (0..1, latched per hit) sets its strength, and cymbals and hats take
`choke`, which silences the ring until the next hit (on the hats and the
crash, a hit on the same sample as a choke keeps its tail). `dyn` sets how far
a soft accent drops: the output gain is 1 − dyn × (1 − accent), so the default
0.5 spans 6 dB and `dyn: 1` lets ghost notes go to silence.

On most of them the accent also sets how bright the strike is, which moves the
level too. From accent 0 to 1 at the default `dyn`, the peak rises 6 dB on
`clap`, `hat_model`, `brush` and `rim`, 10 to 14 dB on `kick`, `hat`, `crash`
and `ride`, and 4 to 5 dB on `snare` and `tom`. Set `dyn: 1` on `rim`, `snare`
and `tom` when a pattern relies on ghost notes.

## `lib/bass.sub`

FM bass voice with low-pass filter and mid-hump overdrive. 2-op FM (dual) into a ladder filter for warmth, then overdrive for grit. It has no pitch input: each instance plays one note, so use `synth-voice.sub` or `reese.sub` for a line. It peaks at +3.5 dBFS at unity; cable it at 0.4 to 0.5.

**Inputs:** `trig`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `pitch` | `G1` | the note it plays |
| `decay` | `0.22s` | envelope decay |


## `lib/cab-1x12.sub`

a small open-back combo with one 12-inch speaker: no thump, a bark around 2.5 kHz, little above 5 kHz. For clean and edge-of-breakup parts. Fitted to a real one with a close dynamic mic, at the same loudness as `cab-4x12.sub`. Linear.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `thump` | `0` | dB around the real cabinet's low resonance (121 Hz) |
| `edge` | `0` | dB around its bite (2.6 kHz) |


## `lib/cab-2x12.sub`

an open-back combo with two 12-inch speakers: thin below 200 Hz, a broad lift from 2 to 5 kHz. The partner of `chime-amp.sub`. Fitted to a real one with a close dynamic mic, at the same loudness as `cab-4x12.sub`. Linear.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `thump` | `0` | dB around the real cabinet's low resonance (92 Hz) |
| `edge` | `0` | dB around its bite (3.8 kHz) |


## `lib/cab-4x10.sub`

an open-back combo with four 10-inch speakers: light lows, a dip around 1.6 kHz, sparkle up to 5 kHz. The partner of `clean-amp.sub`. Fitted to a real one with a close dynamic mic, at the same loudness as `cab-4x12.sub`. Linear.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `thump` | `0` | dB around the real cabinet's low resonance (106 Hz) |
| `edge` | `0` | dB around its bite (2.9 kHz) |


## `lib/cab-4x12.sub`

a miked guitar cabinet fitted to a real one, for metal and anything that needs weight and bite. 10 dB of thump at 100 to 200 Hz, a 9 dB peak at 3 to 5 kHz and a cliff above 6 kHz: heavier and brighter than `cabinet.sub`, which is drawn from data sheets. Goes last, after the amp. Linear: no speaker breakup, no room.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `thump` | `0` | dB around the real cabinet's 100 Hz resonance; -4 for tight, down-tuned riffs |
| `edge` | `0` | dB around its 3.3 kHz bite; -4 is duller, like a mic moved off center |


## `lib/cab-4x12-vintage.sub`

a classic-rock closed 4x12, the average of three: less thump and bite than `cab-4x12.sub`, more midrange. The partner of `crunch-amp.sub`. Fitted to a real one with a close dynamic mic, at the same loudness as `cab-4x12.sub`. Linear.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `thump` | `0` | dB around the real cabinet's low resonance (110 Hz) |
| `edge` | `0` | dB around its bite (4.1 kHz) |


## `lib/cab-8x10.sub`

a bass cabinet with eight 10-inch speakers: 10 dB up around 100 Hz, falling from 200 Hz on. Fitted to a real one with a close dynamic mic, at the same loudness as `cab-4x12.sub`. Linear.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `thump` | `0` | dB around the real cabinet's low resonance (98 Hz) |
| `edge` | `0` | dB around its bite (4.2 kHz) |


## `lib/cabinet.sub`

a closed 4x12 guitar cabinet and close mic as a filter, for after distortion (`overdrive`, `saturate`, `fold`). Low cut under 80 Hz, a resonance at 113 Hz (+2.4 dB), a dip at 420 Hz (−4.8), a presence peak at 2.9 kHz (+5.5) and a steep fall above 5 kHz (−4.8 at 5 kHz, −27.7 at 8 kHz). Linear: no speaker breakup, no room. On a distorted power-chord riff it changes loudness by −0.8 to +0.5 LU, but peaks rise 1.5 to 9 dB because it rounds off clipped tops. Matched to published ranges, not to one measured cabinet (the header lists what is sourced and what is chosen by hand).

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `size` | `110hz` | low resonance, Hz; the low cut follows at 0.72 × |
| `low` | `4` | low resonance gain, dB |
| `scoop` | `-5` | low-mid dip at 420 Hz, dB (0 = none) |
| `presence` | `6` | peak near 3 kHz, dB |
| `top` | `5khz` | where the steep top roll-off starts |


## `lib/chime-amp.sub`

a chiming British combo at the edge of breakup, tuned against a real one: soft picking is nearly clean, hard picking barks and compresses. No cabinet, so follow it with `cab-2x12.sub`. Expects a clean guitar whose hard low E peaks near −10 dBFS.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `input` | `0` | dB, to match your guitar's level |
| `gain` | `0` | dB around the captured amp |
| `bass` | `0` | tone stack, 0..1 |
| `mid` | `0.88` | tone stack, 0..1 |
| `treble` | `0.5` | tone stack, 0..1 |
| `presence` | `0.49` | power amp highs, 0..1 |
| `depth` | `0.28` | power amp lows, 0..1 |
| `sag` | `0.41` | supply sag, 0..1 |


## `lib/clean-amp.sub`

a clean American combo with a wide, glassy top, tuned against a real one. It stays clean however hard you play. No cabinet, so follow it with `cab-4x10.sub`. Expects a clean guitar whose hard low E peaks near −10 dBFS.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `input` | `0` | dB, to match your guitar's level |
| `gain` | `0` | dB around the captured amp |
| `bass` | `0.22` | tone stack, 0..1 |
| `mid` | `0.07` | tone stack, 0..1 |
| `treble` | `0.37` | tone stack, 0..1 |
| `presence` | `1` | power amp highs, 0..1 |
| `depth` | `0.03` | power amp lows, 0..1 |
| `sag` | `0` | supply sag, 0..1 |


## `lib/club-master.sub`

master-chain.sub preset for club loudness (about -8 to -7 LUFS on a full techno mix), true-peak safe. Cable the kick into `side_l`/`side_r` at about 0.7: without it the glue barely works and `hold_back` keeps the bus down. `makeup` is in dB.

**Inputs:** `in_l`, `in_r`, `side_l`, `side_r`, `width` (1.0), `makeup` (10.5)

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `ceiling` | `-1.0` | dBTP |
| `drive` | `12.5` | clipper drive, dB: the loudness knob |
| `key_bus` | `0.35` | share of the bus in the comp key |
| `hold_back` | `6` | dB withheld while the glue idles; 0 = never. Keeps a kick-less section under the full band |


## `lib/crunch-amp.sub`

a classic-rock crunch head, tuned against a real one: hard picking grinds, soft picking cleans it up. No cabinet, so follow it with `cab-4x12-vintage.sub`. Expects a clean guitar whose hard low E peaks near −10 dBFS.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `input` | `0` | dB, to match your guitar's level |
| `gain` | `0` | dB around the captured amp |
| `bass` | `0.49` | tone stack, 0..1 |
| `mid` | `0.52` | tone stack, 0..1 |
| `treble` | `0.74` | tone stack, 0..1 |
| `presence` | `0.53` | power amp highs, 0..1 |
| `depth` | `0.19` | power amp lows, 0..1 |
| `sag` | `0.54` | supply sag, 0..1 |


## `lib/duck.sub`

sidechain pump as a RELATIVE gain: a kick trigger dips the gain to `depth_db` and it recovers over `release`. Feed `gain` to a strip's `duck` (or any vca `cv` with `gain: 0`), so the depth stays `depth_db` whatever level the part's lane sets -- unlike cabling a negative envelope onto `mix.lvlN`, which subtracts an absolute amount and ducks a quiet section deeper than a loud one (or mutes it outright).

**Inputs:** `trig`, `amount` (1)

**Outputs:** `gain`


| Param | Default | Notes |
|---|---|---|
| `depth_db` | `-6` | dip at full amount, dB (negative) |
| `attack` | `0.004` | seconds into the dip |
| `release` | `0.25` | seconds back to unity |
| `curve` | `lin` | func curve: lin, exp, log, quad |


## `lib/frozen-cloud.sub`

A frozen grain cloud locked to one chord. Records a mono drone bed into a grains buffer; freeze=high locks a kosmische pad. The source must hold one pitch or chord while it records, for longer than the buffer: grains read from the middle of it (0.5 to 0.67 of the way back), so a chord change less than a buffer before the freeze is heard as a smear.

Cable the source into `in` and hold `freeze` high to lock the buffer. `lvl` is the fader; it also opens the low-pass. `main` and `dry` are the same mono pad (`main` at 0.72), and `hall` is a reverb send that follows `lvl`.

**Inputs:** `in`, `freeze`, `lvl` (1)

**Outputs:** `main`, `dry`, `hall`


| Param | Default | Notes |
|---|---|---|
| `secs` | `2.5` | buffer length, seconds, rounded up to a power of two samples (2.73 s at 48 kHz) |
| `seed` | `7` | grain randomness |


## `lib/hat.sub`

filtered-noise hi-hat with configurable pitch and decay. Short tuned noise burst through a bandpass filter.

**Inputs:** `trig`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `pitch` | `8khz` | filter centre |
| `decay` | `0.05s` | envelope length |
| `color` | `0.15` | resonance / sharpness |


## `lib/kick.sub`

the kick from kick-solo.patch as a reusable voice. Sine thud with a fast pitch collapse, plus a filtered-noise beater click.

**Inputs:** `trig`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `50hz` | body pitch |
| `decay` | `0.095s` | body length |
| `click` | `0.32` | beater click level |


## `lib/mallet.sub`

a struck triangle with a decay envelope. `cv` transposes `tune`, v/oct; `aux` is the envelope, for ducking and sends.

**Inputs:** `trig`, `cv` (0)

**Outputs:** `main`, `aux`


| Param | Default | Notes |
|---|---|---|
| `tune` | `A2` | compile-time value, not a signal |
| `decay` | `0.4s` | seconds to silence |


## `lib/master-chain.sub`

the mastering bus, as one instance: DC block -> parametric EQ -> kick-sidechain glue compressor -> stereo width -> soft clip -> brickwall limit. The compressor listens only to `side_l`/`side_r`: with no kick cabled there (and `key_bus` 0) it never compresses, but `makeup` (dB) still applies. `width` runs from 0 (mono) to 2.

**Inputs:** `in_l`, `in_r`, `side_l`, `side_r`, `width` (1.15), `makeup` (3.0)

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `hp_freq` | `28` | EQ high-pass, Hz |
| `low_freq` | `100` | low shelf, Hz |
| `low_gain` | `-0.5` | dB |
| `mid1_freq` | `380` | first bell, Hz |
| `mid1_gain` | `-1.2` | dB |
| `mid1_q` | `0.9` | |
| `mid2_freq` | `3400` | second bell, Hz |
| `mid2_gain` | `0.7` | dB |
| `mid2_q` | `0.8` | |
| `high_freq` | `10000` | high shelf, Hz |
| `high_gain` | `0.8` | dB |
| `comp_thr` | `-16` | glue threshold, dB |
| `comp_ratio` | `2.4` | glue ratio |
| `comp_blend` | `0.85` | glue mix: 1 = fully compressed |
| `key_bus` | `0` | share of the bus in the comp key |
| `clip_drive` | `6.5` | dB into the soft clipper |
| `clip_blend` | `0.32` | clipper mix: 1 = all of it clipped |
| `hold_back` | `0` | dB of gain withheld while the glue idles |
| `ceiling` | `-0.4` | limiter ceiling, dBTP (dBFS with `true_peak: off`) |
| `true_peak` | `on` | limiter detector: off = sample peaks only |


## `lib/metal-amp.sub`

a high-gain tube head, tuned against a real one on its lead channel: four `tube`s, a `tonestack` and a `poweramp`. No cabinet, so follow it with `cab-4x12.sub`. Expects a clean guitar whose hard low E peaks near −10 dBFS; sum the strings before it, so chords intermodulate. For tight riffing put `overdrive { model: midhump, drive: 0.15, tone: 0.3, level: 0.6 }` and a `gate` in front, with `depth: 0.8, presence: 0.2`.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `input` | `0` | dB, to match your guitar's level |
| `gain` | `0` | dB around the captured amp; -20 is crunch |
| `bass` | `1` | tone stack, 0..1 |
| `mid` | `0.16` | tone stack, 0..1 |
| `treble` | `0.45` | tone stack, 0..1 |
| `presence` | `0.7` | power amp highs, 0..1 |
| `depth` | `0.43` | power amp lows, 0..1 |
| `master` | `0` | dB into the power amp: more is squashier |
| `sag` | `0.23` | supply sag, 0..1 |


## `lib/mic-condenser.sub`

swaps the cabinet's mic for a large-diaphragm condenser: 4 dB leaner around 100 Hz, 2 dB fuller from 400 Hz to 2.5 kHz. Goes after any `cab-*.sub`; for two mics, mix the cabinet and this at half level each. It is the average difference over 21 cabinets, so a given cabinet strays 1 to 2 dB from it.

**Inputs:** `in`

**Outputs:** `main`


## `lib/mic-position.sub`

moves the mic on a cabinet, in inches. Goes after any `cab-*.sub`. Sliding it toward the edge of the speaker is the main tone control on a miked amp: at 4 inches the lows are up 4 dB, 4 kHz is down 7 and 6.3 kHz down 15. Pulling it back does much less. Fitted to a closed 4x12 measured on a grid: within 0.7 dB up to 2.5 inches and 1.4 dB at 4.

**Inputs:** `in`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `slide` | `0` | inches toward the speaker's edge, from the cabinet's own mic spot; measured over 4 inches, negative goes inward |
| `back` | `0` | inches away from the grille, measured up to 6 |


## `lib/mic-ribbon.sub`

swaps the cabinet's mic for a ribbon: fuller below 100 Hz, 4 dB down at 5 kHz and 14 at 10. Takes the fizz off high gain. Goes after any `cab-*.sub`; for two mics, mix the cabinet and this at half level each. It is the average difference over 21 cabinets, so a given cabinet strays 1 to 2 dB from it.

**Inputs:** `in`

**Outputs:** `main`


## `lib/mic-warm.sub`

swaps the cabinet's mic for a big dynamic: 4 dB fuller below 80 Hz, 4 dB up at 2.5 kHz, softer above 4 kHz. Goes after any `cab-*.sub`; for two mics, mix the cabinet and this at half level each. It is the average difference over 21 cabinets, so a given cabinet strays 1 to 2 dB from it.

**Inputs:** `in`

**Outputs:** `main`


## `lib/poly-pad.sub`

a chord pad: one `synth-voice.sub` per chord tone, stamped by a voice group from a `chord` bank. Define the tone once; the chord plays it per note (the ZEN-Core "tone" idea). Replaces a hand-instantiated voice template per chord tone (about eleven lines each).

**Inputs:** `p1`, `p2`, `p3`, `p4`, `p5`, `p6`, `p7`, `p8`, `gate`, `vel` (1), `level` (1), `cut`, `res_mod`, `decay_mod`

`p1`..`p8` are the chord's pitches, v/oct, one per voice. A voice whose input is not cabled sounds A3 under every chord, so set `n` to the number you cable. `main` is the straight sum of the voices, so level rises with `n`.

`vel` is followed while `gate` is high, so a tracker `vel` ramp swells a held chord, and held through the release. `cut`, `res_mod` and `decay_mod` sum onto `cutoff`, `res` and `decay`, as in `lib/synth-voice.sub`.

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `n` | `4` | voices, 1..8; cable `p1` to `pn` |
| `strum` | `0` | seconds between successive voices' gates; negative = top voice first |
| `wave1` | `saw` |  |
| `wave2` | `saw` |  |
| `blend` | `0.5` | 0 = osc1 only, 1 = osc2 only |
| `osc_lvl` | `0.25` | per voice: four sum near one synth-voice |
| `detune` | `0.004` | osc2 offset, v/oct |
| `cutoff` | `900hz` | low-pass floor, Hz |
| `res` | `0.25` |  |
| `slope` | `0` | 0 = 12 dB svf, 1 = 24 dB ladder |
| `track` | `0.5` | cutoff key tracking, oct/oct |
| `env_amt` | `0hz` | cutoff added at full env x vel, Hz |
| `hp` | `5hz` | high-pass, Hz (5 = off) |
| `attack` | `0.3` |  |
| `decay` | `1` |  |
| `sustain` | `0.8` |  |
| `release` | `1.5` |  |
| `curve` | `lin` | adsr curve |

The params not explained here are [`synth-voice.sub`](#libsynth-voicesub)'s.


## `lib/reese.sub`

split bass: a pure sine sub that never moves, and a detuned saw pair above it that does all the modulating.

`level` is the envelope and has no default: the voice is silent until you cable one (an `adsr`, or a tracker gate). It also opens the saw filter, by 220 Hz at 1. `cut_mod` adds Hz to the saw cutoff. The sub's low-pass does not follow the pitch, so the sub fades on high notes: at `voct` 0 (A3) it is 6 dB down from A2. Raise `sub_cut` to 400 for a line that goes above A2.

**Inputs:** `voct`, `level`, `cut_mod`

**Outputs:** `main`, `sub_out`, `saw_out`


| Param | Default | Notes |
|---|---|---|
| `sub_freq` | `110hz` | sine pitch at `voct` 0 |
| `saw_freq` | `220hz` | saw pitch at `voct` 0 |
| `detune` | `0.006` | how far the second saw drifts, v/oct (0.006 = 7 cents each way, over 20 s) |
| `saw_cut` | `240` | ladder cutoff for the saws, Hz |
| `saw_res` | `0.16` | its resonance |
| `saw_drive` | `0.7` | its drive, 0..4 |
| `sub_cut` | `120` | fixed low-pass on the sine, Hz |
| `motion_hz` | `0.07hz` | rate of the slow filter sweep (±80 Hz) |


## `lib/strip.sub`

a mixer channel strip: fader x duck, equal-power pan, and a post-fader, post-duck effects send. Strips sum straight into a bus (a sub input or `out` takes any number of cables), so a song needs no `mix` and its eight-slot limit: a stereo source is one strip, not two slots. A mono part goes to `in`, a stereo one to `in_l`/`in_r`. `pan` sums onto `pos`, and `send` scales `send_gain`, which is 0 until you set it.

**Inputs:** `in`, `in_l`, `in_r`, `level` (1), `duck` (1), `pan`, `send` (1)

**Outputs:** `l`, `r`, `fx`


| Param | Default | Notes |
|---|---|---|
| `gain` | `1` | fader trim, multiplies `level` |
| `pos` | `0` | static pan/balance, -1 left .. 1 right |
| `width` | `1` | stereo width of a stereo input: 0 mono .. 2 |
| `send_gain` | `0` | fx send amount at `send` = 1 |


## `lib/sym-drone.sub`

dual sympathetic Karplus strings + slow phaser. Root + fifth, coupled at 0.08, long tails: the kosmische floor. `root` (v/oct from `tune`) transposes both strings and `fifth` is the second string's interval above it (0.58333 = tempered, 0.58496 = pure), so one pitch cable moves the pair and grains frozen from it stay in tune. A strike dies away (60 dB down in about 11 s); `hold: 1` bows both strings with quiet noise, so the drone never stops, struck or not. `aux` is the fifth's string alone, before the phaser; `phmix` is added to a phaser mix of 0.5, so -0.5 is dry and 0.5 fully wet.

**Inputs:** `trig`, `root` (0), `fifth` (0.58333), `phmix` (0.35)

**Outputs:** `main`, `aux`


| Param | Default | Notes |
|---|---|---|
| `tune` | `E2` | root pitch at `root` 0 |
| `damp` | `0.84` | ring of the root string, 0..1: higher lasts longer |
| `damp2` | `0.88` | ring of the fifth |
| `pos` | `0.28` | pluck point of the root string, 0..0.5 |
| `pos2` | `0.35` | pluck point of the fifth |
| `prate` | `0.18` | phaser rate, Hz, added to 0.3 (it drifts by ±0.12) |
| `pdepth` | `0.45` | phaser depth, added to 0.6 and capped at 1: the default is full depth |
| `pfb` | `0.15` | phaser feedback, added to 0.3 |
| `hold` | `0` | 1 bows both strings with quiet noise: a drone that never dies |
| `detune` | `0` | root string offset, v/oct (0.008 = ~10 cents sharp) |


## `lib/synth-voice.sub`

a complete subtractive voice: two oscillators and a sine sub, a 12/24 dB low-pass with envelope and key tracking, an ADSR, and the velocity and level multiplies already done. One instance plus three or four cables replaces the hand-built osc -> filter -> env -> `math` velocity -> vca -> level vca chain (about nine nodes and twenty lines per voice).

**Inputs:** `voct`, `gate`, `vel` (1), `level` (1), `cut`, `res_mod`, `drive_mod`, `decay_mod`

`voct` is v/oct, 0 = A3. `vel` scales the level and the filter envelope; `level` is a fader after both.

`cut` (Hz), `res_mod`, `drive_mod` and `decay_mod` (seconds) sum onto `cutoff`, `res`, `drive` and `decay`, so a lane can sweep them: `song.cva7 -> v.res_mod : 0.6`. The sums clamp where the modules do: `res` 0..1, `drive` 0..4 (ladder only).

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `wave1` | `saw` | vco wave: sine, tri, saw, pulse |
| `wave2` | `pulse` | the same, for osc2 |
| `blend` | `0.35` | 0 = osc1 only, 1 = osc2 only |
| `osc_lvl` | `1` | oscillators into the filter (drives the ladder) |
| `detune` | `0.004` | osc2 offset, v/oct (0.004 = ~5 cents) |
| `oct2` | `0` | osc2 offset, octaves |
| `pw` | `0.5` | pulse width, both oscillators |
| `sublvl` | `0` | sine sub level (bypasses the low-pass) |
| `sub_oct` | `-1` | sine sub offset, octaves |
| `cutoff` | `1200hz` | low-pass floor, Hz |
| `res` | `0.25` | resonance, 0..1 |
| `drive` | `0` | ladder input drive 0..4 (0 = clean) |
| `slope` | `1` | 0 = 12 dB svf, 1 = 24 dB ladder |
| `track` | `0.5` | cutoff key tracking, oct/oct |
| `env_amt` | `2500hz` | cutoff added at full env x vel, Hz |
| `attack` | `0.01` | seconds |
| `decay` | `0.4` | seconds; with `curve: exp` you hear about a third of it |
| `sustain` | `0.7` | 0..1 |
| `release` | `0.2` | seconds, as `decay` |
| `curve` | `exp` | adsr curve: lin, exp, log, quad |
| `hp` | `5hz` | high-pass after the filter, Hz (5 = off) |
| `glide` | `0` | portamento, seconds per octave |
| `vib` | `0` | vibrato depth, v/oct (0.004 = subtle) |
| `vib_rate` | `5.3hz` | vibrato rate, Hz |


## `lib/talbot-net.sub`

turns a chord progression into a rhythm: it walks from triad to triad, each a neighbour of the last, and plays every triad as five hits in a bar of twelve ticks, the chord tones on the accents. Needs a transport with twelve ticks a bar (`transport { beats: 3, division: 4 }`). Worked use: [Fifth Mirror](../../patches/fifth-mirror.patch); how it works: [Talbot](../research/talbot.md).

**Inputs:** `clock`, `bar`, `phase`, `edge`, `reset`, `record` (1), `focus`, `play` (1), `count` (5)

- `clock`, `bar` and `phase` take the transport's `clock`, `bar` and `bar_phase`.
- `edge` is the move made at each bar: 0 to the relative chord (C to Am), 1 to the leading-tone chord (C to Em), -3 to the parallel one (C to Cm). Start with 0 to open on C major. Hold it, like every control, for a whole bar.
- `record` at 0 stops the walk and reads the last chord at `focus`.
- `play` at 0 silences the hits; `count` is the number of hits a bar, 0 to erase the pattern.
- `reset` makes the next bar's chord major. It does not go back to C: the walk carries on from the root it had reached.

**Outputs:** `tone`, `low`, `high`, `slot`, `strength`, `motion`, `shared`

- `tone` is audio, the difference between the two banks. Gate it with `low`.
- `low` fires on every hit, `high` on the accents (the chord tones). `slot` is the pitch class, in octaves above C.
- `strength` is the interference at the current tick, `motion` the signed change since the last bar's, and `shared` fires on a chord tone both bars have.


| Param | Default | Notes |
|---|---|---|
| `ink` | `.25` | phase written on each hit, in cycles; -.25 reverses the answer read at `focus` |
| `base` | `C3v` | pitch of slot zero, v/oct |


## `lib/tape-echo.sub`

the dub room: two tempo-synced tape echoes (dotted eighth and dotted quarter), a phase sweep on the long return, and a Dattorro plate fed from both. Mono in, stereo out, and wet only: send the dry signal to the bus yourself.

`bpm` sets the echo times, so cable the lane or transport that sets the song's tempo. `fb_mod` adds to both feedbacks (to `fb_b` at 0.8) and `decay_mod` to `verb_decay`, for growing the room across a section.

**Inputs:** `in`, `bpm` (126), `fb_mod`, `decay_mod`

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `beats_a` | `0.75` | short echo, in beats: a dotted eighth |
| `beats_b` | `1.5` | long echo, in beats: a dotted quarter |
| `fb_a` | `0.62` | feedback of the short echo |
| `fb_b` | `0.55` | feedback of the long echo |
| `tone_a` | `1600` | low-pass in the short echo's loop, Hz |
| `tone_b` | `1100` | low-pass in the long echo's loop, Hz |
| `verb_decay` | `0.86` | plate decay, 0..1 |
| `verb_damp` | `0.44` | plate damping, 0..1 |
| `verb_send` | `0.6` | echoes into the plate |


## `lib/upright-bass.sub`

a plucked double bass, one note at a time: a `string` set going by a finger-shaped pulse, three body resonances (60, 110, 155 Hz), and a hand that damps the note when the gate falls. Takes the same cables as `synth-voice.sub`. A rising gate plucks; a new pitch under a held gate slides the ringing string without a pluck. Even from E1 to G3 (1-second RMS −15.0 to −16.4 dBFS), and a held note falls 20 dB in about 1.1 s. It is in tune to 0.1 cent.

**Inputs:** `voct`, `gate`, `vel` (1), `level` (1)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `ring` | `0.45` | how long a held note lasts: 0.35 is a T60 of 1.6 s, 0.45 3 s, 0.55 5.2 s |
| `bright` | `0.55` | string brightness at `vel` 0; velocity adds to it |
| `pos` | `0.37` | pluck point, 0..0.5 of the string (lower = weaker fundamental) |
| `finger` | `0.4` | fingertip noise |
| `body` | `0.5` | body resonance level |
| `bloom` | `0.5` | how far the level dips at the pluck before it swells, 0..1 (0 peaks at +1.5 dBFS) |
| `tone` | `1800hz` | low-pass on the whole instrument |
| `release` | `0.09` | seconds for the hand to stop the note |


## `lib/kit/brush.sub`

snare played with wire brushes. `trig` and `accent` play a soft tap: it is loudest 6 ms in and has no stick click. `stir` is a held level 0..1, how fast the brush moves on the head; it is silent at 0 and below, and a steady hiss when held, so move it with a tracker lane or an `lfo`. Both strokes drive the same head and snare wires. The accent acts on the tap only.

**Inputs:** `trig`, `accent` (0.7), `stir` (0)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `200hz` | head fundamental |
| `decay` | `0.12s` | -20 dB time of the tap, seconds |
| `tone` | `3.5khz` | centre of the brush noise |
| `wires` | `0.5` | snare rattle under both strokes |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/clap.sub`

multi-burst noise clap. Not physical modeling; the kit roster needs it. NOTE: decay is SECONDS here (tail envelope), unlike the modal voices' 0..1 ring amount.

**Inputs:** `trig`, `accent` (0.7)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `1.1khz` | bandpass centre |
| `decay` | `0.15s` | tail length, seconds |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/crash.sub`

crash cymbal: the kit/hat.sub construction at cymbal scale. A 40-mode metal bank (an analog drum machine's ratio set, docs/attribution.md) tuned low and a band-passed noise wash, both CONTINUOUSLY DRIVEN by two-stage enveloped noise (a driven resonator gives coloured noise, not a clean ring): an 80 ms stick splash on top of a long exponential wash. Kit voice contract: `trig` fires, `accent` (0..1, latched per hit) sets level and brightness, `choke` grabs it (a hand on the cymbal).

**Inputs:** `trig`, `accent` (0.7), `choke`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `250hz` | metal base: lower = bigger, darker |
| `decay` | `1.0s` | -20 dB time of the tail, seconds |
| `tone` | `7khz` | wash band-pass centre |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/hat.sub`

struck-metal hat, calibrated against acoustic and analog drum-machine samples: a 40-mode metal bank driven by a burst of noise, under a band-passed wash of the same noise. Dark and acoustic-leaning; `hat_model.sub` is the brighter one. One file, both hats: a short `decay` for closed, a long one for open, and the closed hat's trigger into the open one's `choke`.

**Inputs:** `trig`, `accent` (0.7), `choke`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `450hz` | hash base |
| `decay` | `0.25` | tail length in seconds, and also the metal's ring, 0..1 |
| `tone` | `6.5khz` | wash bandpass centre |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/hat_model.sub`

ring-modulated hi-hat (brighter, electronic flavour; complements the darker, acoustic-leaning hat.sub). Open and closed hats work as in `hat.sub`.

**Inputs:** `trig`, `accent` (0.7), `choke`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `0.0` | pitch, v/oct shift on all carriers |
| `decay` | `0.3s` | tail length, seconds |
| `tone` | `7khz` | brightness: non-resonant lowpass ceiling |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/kick.sub`

physically-modeled kick: membrane modal bank + pitch collapse. Mode ratios are the ideal circular-membrane Bessel zeros (Fletcher & Rossing; docs/attribution.md). Kit voice contract: trig + accent in, accent latched at the hit drives level and brightness.

**Inputs:** `trig`, `accent` (0.7)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `48hz` | fundamental |
| `decay` | `0.45` | 0..1 ring amount onto modal.damping |
| `bend` | `2.5` | pitch-collapse depth, octaves |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/rock-kick.sub`

a big close-miked rock bass drum: nearly all its energy under 150 Hz, plus a broad beater slap. `kit/kick.sub` is the tighter, more pitched one.

**Inputs:** `trig`, `accent` (0.7)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `54hz` | where the head settles |
| `decay` | `0.26` | seconds to fall 40 dB |
| `beater` | `1.4` | slap level; 2 suits fast playing |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |

## `lib/kit/ride.sub`

ride cymbal: a stick ping of a few steady high modes over a quiet wash. Each hit pushes the wash up, so a pattern builds it and it then settles (+3.6 dB over four bars at 140 BPM). `bell` moves the stroke from the bow (0) to the bell (1), latched per hit. `accent` scales the strike and not the output, so a soft hit does not duck the ring of the last one; the ping also darkens, so accent 0 to 1 spans 12 dB at the default `dyn`. `choke` damps the cymbal and the tail does not come back.

**Inputs:** `trig`, `accent` (0.7), `bell` (0), `choke`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `300hz` | metal base: lower = bigger, darker |
| `decay` | `2.0s` | -20 dB time of the wash, seconds; the ping is fixed |
| `tone` | `6khz` | wash band-pass centre |
| `wash` | `0.5` | wash level under the ping; 0 = ping only |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/rim.sub`

woody rimshot clonk: a sparse three-mode bank, bright hard strike through a fast VCA crack. Sparse-cluster placement per the metal ratio approach (docs/attribution.md); kit voice contract.

**Inputs:** `trig`, `accent` (0.7)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `480hz` | lowest of the three modes |
| `decay` | `0.3` | 0..1 ring amount onto modal.damping |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/snare.sub`

membrane body + wire buzz coupled through a follower: the noise VCA is driven by how hard the head is still vibrating, which is what makes a snare read as a snare. Bessel membrane ratios (Fletcher & Rossing; docs/attribution.md); kit voice contract (trig/accent/tune/decay).

**Inputs:** `trig`, `accent` (0.7)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `190hz` | batter head fundamental |
| `decay` | `0.35` | 0..1 ring amount onto modal.damping |
| `snap` | `0.5` | wires + attack snap vs body |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/rock-snare.sub`

a deep snare hit hard in the middle, with wires spread evenly from 500 Hz to 6 kHz and a room behind it.

**Inputs:** `trig`, `accent` (0.7)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `188hz` | head fundamental |
| `decay` | `0.3` | seconds for the wires to fall 40 dB |
| `wires` | `1.6` | wire level against the head |
| `room` | `0.25` | 0 is the close mic alone |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |

## `lib/kit/tom.sub`

physically-modeled tom: the kick.sub membrane tuned up, gentler pitch bend (skin tension), struck off-center. Same Bessel ratios (Fletcher & Rossing; docs/attribution.md) and kit voice contract.

**Inputs:** `trig`, `accent` (0.7)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `140hz` | fundamental; instance per tom |
| `decay` | `0.6` | 0..1 ring amount onto modal.damping |
| `bend` | `0.3` | skin-tension bloop, octaves |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |

## `lib/guitar-body.sub`

the box of a steel-string guitar, for a `pluck`: 49 resonances fitted to chords built from 59 recorded notes. Give the `pluck` `hardness` 0.85, `highs` 8 and `stiffness` 0.8.

**Inputs:** `in`

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `size` | `0` | octaves; higher is a bigger box |
| `width` | `0.6` | 0 is mono |

## `lib/lead-guitar.sub`

an overdriven lead guitar: a picked string over a pickup, late finger vibrato, a pedal into an amp, and the cabinet. A note that arrives with the gate still high is a hammer-on or slide, not a new pick.

**Inputs:** `voct`, `gate`, `vel` (0.8)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `drive` | `0.6` | 0.3 is a crunchy fill, 0.8 a singing solo |
| `sustain` | `18` | seconds the string rings before the amp |
| `glide` | `0.16` | tied notes slide; half this is seconds an octave |
| `vibrato` | `0.014` | octaves, arriving after half a second |

## `lib/violin-body.sub`

the box of a violin, for a `bow`: 38 resonances fitted to 14 recorded notes. `size: 0.2` is a viola; for a cello use `cello-body.sub`.

**Inputs:** `in`

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `size` | `0` | octaves; higher is a bigger box |
| `width` | `0.6` | 0 is mono |


## `lib/cello-body.sub`

the box of a cello, for a `bow`, fitted to 34 recorded notes.

**Inputs:** `in`

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `size` | `0` | octaves; higher is a bigger box |
| `width` | `0.6` | 0 is mono |

## `lib/nylon-body.sub`

the box of a classical guitar, for a `pluck`: 46 resonances fitted to 28 recorded notes. Softer at the top than `guitar-body.sub`.

**Inputs:** `in`

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `size` | `0` | octaves; higher is a bigger box |
| `width` | `0.6` | 0 is mono |

## `lib/pick-bass.sub`

an electric bass played with a pick: string, pickup, a driven top over a clean low end, compressor. A note that arrives with the gate still high is slid to.

**Inputs:** `voct`, `gate`, `vel` (0.8)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `drive` | `0.35` | drive of the pedal on the part above 250 Hz |
| `grit` | `0.35` | how much of that is mixed in; 0 is a clean direct signal |
| `mute` | `0` | 0.3 is a palm on the strings |

## Chord sounds: `lib/chords/`

Each file below turns four pitches into a finished chord sound, and all of
them share one interface, so changing instrument is changing a file name:

**Inputs:** `p1`, `p2`, `p3`, `p4` (v/oct), `gate`, `vel` (0.7)

**Outputs:** `l`, `r`

`strum`, where a sound has it, is the time between notes in seconds, bottom
note first; negative starts from the top. The sounds directly in `lib/chords/`
are matched to -24 LUFS on the same four chords. Those in a genre folder
carry their own effects and are used in that genre's kit, `patches/kits/`.

## `lib/chords/grand.sub`

Four modelled piano notes into one soundboard, rolled very slightly.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.012).

## `lib/chords/upright.sub`

The piano with hard felt and drifting unisons, boxed in by an EQ and a little drive.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.016).

## `lib/chords/tines.sub`

An FM electric piano, one voice a note, with a slow stereo tremolo.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.006).

## `lib/chords/reeds-ep.sub`

A clamped-reed electric piano: lopsided sine into a driven amp, so hard chords bark.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.004).

## `lib/chords/vibes.sub`

Metal bars at 1, 4 and 10 times the note with motor tremolo.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.015).

## `lib/chords/marimba.sub`

Wooden bars, short and round, rolled as repeated strikes.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.01).

## `lib/chords/kalimba.sub`

Plucked metal tongues on a wooden box.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.03).

## `lib/chords/gamelan.sub`

Bronze kettle ratios in detuned pairs that beat against each other.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.02).

## `lib/chords/nylon.sub`

A classical guitar learned from recordings, fingered from the bottom string.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.03).

## `lib/chords/steel.sub`

An acoustic guitar learned from recordings, strummed down and up with a pick.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.013).

## `lib/chords/harp.sub`

Long gut strings plucked near the middle, swept from the bottom up.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.07).

## `lib/chords/sitar.sub`

A curved-bridge string whose overtones bloom after the pluck, over a gourd.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.035).

## `lib/chords/mandolin.sub`

Paired steel strings on a small box, picked fast for as long as the chord is held.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/clean-guitar.sub`

An electric guitar into a clean amp and a wide chorus.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.018).

## `lib/chords/drive-guitar.sub`

Two electric guitars, one a side, each taking two notes of the chord through its own amp.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/strings.sub`

Three bowed strings a note, each player with their own pitch and vibrato, through violin bodies.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.02).

## `lib/chords/quartet.sub`

One bowed string a note, up close: the bow bites, then vibrato arrives.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.012).

## `lib/chords/brass.sub`

Saws whose filter opens with each attack, so louder chords blare.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.004).

## `lib/chords/flutes.sub`

Near-sine tubes with breath noise tuned to each note and a slow chest vibrato.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.015).

## `lib/chords/clarinets.sub`

Hollow square-wave reeds, dark and close.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.01).

## `lib/chords/harmonium.sub`

Two ranks of beating free reeds under a slow bellows.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.01).

## `lib/chords/pipes.sub`

Three ranks of flue pipes with a breath of chiff at each start.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/organ.sub`

A drawbar organ, pushed a little, through a rotating-speaker wobble.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/house-organ.sub`

A short, hollow FM organ with a knock at the front, for offbeat chords.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/supersaw.sub`

Five saws a note, spread wide, with a fast bright attack.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/dub-stab.sub`

A short saw chord through a resonant band that closes fast, into a dotted echo.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/chip.sub`

One pulse wave racing through the chord so fast the notes fuse.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/cloud.sub`

Grains of a piano chord, blurred into a slow glitter an octave deep.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/swoop.sub`

Stacked pulse-width saws an octave apart that swoop into the chord.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/dub-techno/basement.sub`

A short saw chord through a resonant band that closes fast, into a dotted dark echo.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/dub-techno/undertow.sub`

A dark triangle and saw chord that blooms late behind a slow phaser.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/dub-techno/fogbank.sub`

The chord dissolved into a long dark hall, almost no dry sound left.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/deep-house/corner-organ.sub`

A short hollow FM organ with a knock at the front.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/deep-house/velvet-keys.sub`

An FM electric piano rounded off by drive and a slow wide chorus.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.006).

## `lib/chords/deep-house/filter-stab.sub`

Minor-seventh saws under a filter that snaps shut.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/deep-house/late-strings.sub`

A string machine kept low and warm, with the top rolled off.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.01).

## `lib/chords/trance/anthem.sub`

Seven detuned saws a note, wide and bright, for the main hook.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/trance/glass-pluck.sub`

The same wide saws with a filter that closes at once, for rolling patterns.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/trance/gated.sub`

A long bright pad chopped into sixteenths; the gate pattern does the rhythm.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/trance/dawn-choir.sub`

Voices and wide saws together in a long hall, for the breakdown.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.02).

## `lib/chords/drum-and-bass/liquid-keys.sub`

A bright FM electric piano under a phaser, in a clean plate.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.005).

## `lib/chords/drum-and-bass/jungle-pad.sub`

A bowed string section as an old 12-bit sampler would hold it: gritty, narrow, dark at the edges.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/drum-and-bass/reese-chord.sub`

Wide saws that beat against each other behind a slow notch.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/drum-and-bass/tech-stab.sub`

A folded FM chord cut hard by its envelope and a short metallic room.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/synthwave/neon-brass.sub`

Two fat saws a note whose filter swells open like an eighties poly.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.004).

## `lib/chords/synthwave/string-machine.sub`

Pulse-width strings through a thick ensemble chorus.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/synthwave/digital-bell.sub`

An electric piano with a glass bell riding on it, in a gated-sized plate.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.006).

## `lib/chords/synthwave/pulse-runner.sub`

A clipped pulse-wave chord for driving eighths, with a dotted echo.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/lo-fi/dusty-upright.sub`

A hard-felt piano with drifting unisons, squeezed through a worn sampler.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.02).

## `lib/chords/lo-fi/tape-keys.sub`

An electric piano on a tape that will not hold its speed.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.012).

## `lib/chords/lo-fi/sampled-nylon.sub`

A nylon guitar lifted off an old record.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.025).

## `lib/chords/lo-fi/sleepy-vibes.sub`

A soft vibraphone, slightly bent, in a small dark room.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.02).

## `lib/chords/ambient/frozen-piano.sub`

Grains of a piano chord blurred into a slow glitter.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/ambient/halo.sub`

Bowed glass with an octave shimmer above it.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.08).

## `lib/chords/ambient/breath.sub`

A choir that barely sings: more air than tone, very slow to arrive.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.1).

## `lib/chords/ambient/endless-guitar.sub`

Strings kept ringing by a soft continuous drive, through chorus and a huge hall.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.12).

## `lib/chords/rave/warehouse-piano.sub`

A hard bright piano squashed flat, for hands-in-the-air stabs.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/rave/swoop.sub`

Stacked pulse-width saws an octave apart that swoop into the chord.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/rave/orchestra-hit.sub`

Strings, brass and a thump on one short downbeat, sampled at low resolution.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/rave/alarm-organ.sub`

A clipped square organ in parallel chords, bright and a little sour.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/funk-and-disco/wah-clav.sub`

A bright struck string cut short, through an envelope wah.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/funk-and-disco/chicken-scratch.sub`

A clean electric guitar with the strings half muted, strummed in sixteenths.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.006).

## `lib/chords/funk-and-disco/disco-strings.sub`

Bowed violins with a second desk an octave up, quick to speak.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/funk-and-disco/horn-stabs.sub`

A tight horn section that bites, then falls off the note.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.003).

## `lib/chords/rock-and-metal/wall.sub`

Two high-gain guitars, one a side, playing a power chord (an octave under `p1`, its fifth, and `p1`; the other notes are not used) through one amp each; soft hits are palm mutes.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

## `lib/chords/rock-and-metal/crunch.sub`

Two open-chord guitars through amps that are only just breaking up.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.012).

## `lib/chords/rock-and-metal/clean-verse.sub`

A clean guitar picked string by string through chorus and a long echo.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`; param `strum` (0.107).

## `lib/chords/rock-and-metal/stage-organ.sub`

A drawbar organ overdriven through a fast rotating speaker.

In `p1`, `p2`, `p3`, `p4`, `gate`, `vel`; out `l`, `r`.

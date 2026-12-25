# Subpatch library

The reusable voices, buses and helpers shipped in `patches/lib/`. Each is an
ordinary `.sub` file: instantiate it with `name = sub { file: "lib/x.sub",
param: value }` (the path is relative to the file that declares it), cable
into its inputs and out of its outputs, and override any param by name.
Params are compile-time values; inputs are signals that sum like any other
input (a value in parentheses is the input's default when nothing is
cabled). The first output listed is what a bare instance name reads.

Every file also auditions itself: `mise run play -- patches/lib/kick.sub`
runs its `demo.*` section. The header comment of each file has more detail
and its own usage notes. Syntax: [Subpatches](patch-syntax.md#subpatches).
Worked uses: [Recipes](../how-to/recipes.md) and
[Arrange and mix a song](../how-to/arrange-and-mix-a-song.md).
`tests/test_docs.cpp` fails if a `.sub` in `patches/lib/` is missing here or
declares a param, input or output this page does not name.

The kit voices in `lib/kit/` share one contract: `trig` fires a hit,
`accent` (0..1, latched per hit) sets its strength, and cymbals and hats take
`choke`, which silences the ring until the next hit (on the hats and the
crash, a hit on the same sample as a choke keeps its tail). `dyn` sets how far a soft accent drops: level is 1 − dyn × (1 − accent),
so the default 0.5 spans 6 dB and `dyn: 1` lets ghost notes go to silence.

## `lib/bass.sub`

FM bass voice with low-pass filter and tubescreamer-style overdrive. 2-op FM (dual) into a ladder filter for warmth, then overdrive for grit.

**Inputs:** `trig`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `pitch` | `G1` | fundamental |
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

master-chain.sub preset for club loudness (about -8 to -7 LUFS on a full techno mix), true-peak safe.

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

Clouds freeze locked to one chord. Records a mono drone bed into a 2.5 s grains buffer; freeze=high locks a kosmische pad. Source must be single-pitch (no moving melody), buffer < arrangement block so no chord smear, position at newest edge, pitch=0.

**Inputs:** `in`, `freeze`, `lvl` (1)

**Outputs:** `main`, `dry`, `hall`


| Param | Default | Notes |
|---|---|---|
| `secs` | `2.5` |  |
| `seed` | `7` |  |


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

a struck triangle with a decay envelope.

**Inputs:** `trig`, `cv` (0)

**Outputs:** `main`, `aux`


| Param | Default | Notes |
|---|---|---|
| `tune` | `A2` | compile-time value, not a signal |
| `decay` | `0.4s` |  |


## `lib/master-chain.sub`

the mastering bus, as one instance: DC block -> parametric EQ -> kick-sidechain glue compressor -> stereo width -> soft clip -> brickwall limit.

**Inputs:** `in_l`, `in_r`, `side_l`, `side_r`, `width` (1.15), `makeup` (3.0)

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `hp_freq` | `28` |  |
| `low_freq` | `100` |  |
| `low_gain` | `-0.5` |  |
| `mid1_freq` | `380` |  |
| `mid1_gain` | `-1.2` |  |
| `mid1_q` | `0.9` |  |
| `mid2_freq` | `3400` |  |
| `mid2_gain` | `0.7` |  |
| `mid2_q` | `0.8` |  |
| `high_freq` | `10000` |  |
| `high_gain` | `0.8` |  |
| `comp_thr` | `-16` |  |
| `comp_ratio` | `2.4` |  |
| `comp_blend` | `0.85` |  |
| `key_bus` | `0` | share of the bus in the comp key |
| `clip_drive` | `6.5` |  |
| `clip_blend` | `0.32` |  |
| `hold_back` | `0` | dB of gain withheld while the glue idles |
| `ceiling` | `-0.4` |  |
| `true_peak` | `on` | limiter detector: off = sample peaks only |


## `lib/metal-amp.sub`

a high-gain tube head, tuned against a real one on its lead channel: four `tube`s, a `tonestack` and a `poweramp`. No cabinet, so follow it with `cab-4x12.sub`. Expects a clean guitar whose hard low E peaks near −10 dBFS; sum the strings before it, so chords intermodulate. For tight riffing put `overdrive { model: tubescreamer, drive: 0.15, tone: 0.3, level: 0.6 }` and a `gate` in front, with `depth: 0.8, presence: 0.2`.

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

`vel` is followed while `gate` is high, so a tracker `vel` ramp swells a held chord, and held through the release. `cut`, `res_mod` and `decay_mod` sum onto `cutoff`, `res` and `decay`, as in `lib/synth-voice.sub`.

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `n` | `4` |  |
| `strum` | `0` |  |
| `wave1` | `saw` |  |
| `wave2` | `saw` |  |
| `blend` | `0.5` |  |
| `osc_lvl` | `0.25` | per voice: four sum near one synth-voice |
| `detune` | `0.004` |  |
| `cutoff` | `900hz` |  |
| `res` | `0.25` |  |
| `slope` | `0` |  |
| `track` | `0.5` |  |
| `env_amt` | `0hz` |  |
| `hp` | `5hz` |  |
| `attack` | `0.3` |  |
| `decay` | `1` |  |
| `sustain` | `0.8` |  |
| `release` | `1.5` |  |
| `curve` | `lin` |  |


## `lib/reese.sub`

split bass: a pure sine sub that never moves, and a detuned saw pair above it that does all the modulating.

**Inputs:** `voct`, `level`, `cut_mod`

**Outputs:** `main`, `sub_out`, `saw_out`


| Param | Default | Notes |
|---|---|---|
| `sub_freq` | `110hz` |  |
| `saw_freq` | `220hz` |  |
| `detune` | `0.006` |  |
| `saw_cut` | `240` |  |
| `saw_res` | `0.16` |  |
| `saw_drive` | `0.7` |  |
| `sub_cut` | `120` |  |
| `motion_hz` | `0.07hz` |  |


## `lib/strip.sub`

a mixer channel strip: fader x duck, equal-power pan, and a post-fader, post-duck effects send. Strips sum straight into a bus (a sub input or `out` takes any number of cables), so a song needs no `mix` and its eight-slot limit: a stereo source is one strip, not two slots.

**Inputs:** `in`, `in_l`, `in_r`, `level` (1), `duck` (1), `pan`, `send` (1)

**Outputs:** `l`, `r`, `fx`


| Param | Default | Notes |
|---|---|---|
| `gain` | `1` | fader trim, multiplies `level` |
| `pos` | `0` | static pan/balance, -1 left .. 1 right |
| `width` | `1` | stereo width of a stereo input |
| `send_gain` | `0` | fx send amount at `send` = 1 |


## `lib/sym-drone.sub`

dual sympathetic Karplus strings + slow phaser. Root + fifth, coupled at 0.08, long tails: the kosmische floor. `root` (v/oct from `tune`) transposes both strings and `fifth` is the second string's interval above it (0.58333 = tempered, 0.58496 = pure), so one pitch cable moves the pair and grains frozen from it stay in tune. A strike dies away (gone in ~15 s at `damp: 0.93`); `hold: 1` bows both strings with quiet noise, so the drone never stops, struck or not.

**Inputs:** `trig`, `root` (0), `fifth` (0.58333), `phmix` (0.35)

**Outputs:** `main`, `aux`


| Param | Default | Notes |
|---|---|---|
| `tune` | `E2` |  |
| `damp` | `0.84` |  |
| `damp2` | `0.88` |  |
| `pos` | `0.28` |  |
| `pos2` | `0.35` |  |
| `prate` | `0.18` |  |
| `pdepth` | `0.45` |  |
| `pfb` | `0.15` |  |
| `hold` | `0` | 1 bows both strings with quiet noise: a drone that never dies |
| `detune` | `0` | root string offset, v/oct (0.008 = ~10 cents sharp) |


## `lib/synth-voice.sub`

a complete subtractive voice: two oscillators and a sine sub, a 12/24 dB low-pass with envelope and key tracking, an ADSR, and the velocity and level multiplies already done. One instance plus three or four cables replaces the hand-built osc -> filter -> env -> `math` velocity -> vca -> level vca chain (about nine nodes and twenty lines per voice).

**Inputs:** `voct`, `gate`, `vel` (1), `level` (1), `cut`, `res_mod`, `drive_mod`, `decay_mod`

`cut` (Hz), `res_mod`, `drive_mod` and `decay_mod` (seconds) sum onto `cutoff`, `res`, `drive` and `decay`, so a lane can sweep them: `song.cva7 -> v.res_mod : 0.6`. The sums clamp where the modules do: `res` 0..1, `drive` 0..4 (ladder only).

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `wave1` | `saw` | vco wave: sine, tri, saw, pulse |
| `wave2` | `pulse` |  |
| `blend` | `0.35` | 0 = osc1 only, 1 = osc2 only |
| `osc_lvl` | `1` | oscillators into the filter (drives the ladder) |
| `detune` | `0.004` | osc2 offset, v/oct (0.004 = ~5 cents) |
| `oct2` | `0` | osc2 offset, octaves |
| `pw` | `0.5` | pulse width, both oscillators |
| `sublvl` | `0` | sine sub level (bypasses the low-pass) |
| `sub_oct` | `-1` | sine sub offset, octaves |
| `cutoff` | `1200hz` | low-pass floor, Hz |
| `res` | `0.25` |  |
| `drive` | `0` | ladder input drive 0..4 (0 = clean) |
| `slope` | `1` | 0 = 12 dB svf, 1 = 24 dB ladder |
| `track` | `0.5` | cutoff key tracking, oct/oct |
| `env_amt` | `2500hz` | cutoff added at full env x vel, Hz |
| `attack` | `0.01` |  |
| `decay` | `0.4` |  |
| `sustain` | `0.7` |  |
| `release` | `0.2` |  |
| `curve` | `exp` | adsr curve: lin, exp, log, quad |
| `hp` | `5hz` | high-pass after the filter, Hz (5 = off) |
| `glide` | `0` | portamento, seconds per octave |
| `vib` | `0` | vibrato depth, v/oct (0.004 = subtle) |
| `vib_rate` | `5.3hz` |  |


## `lib/tape-echo.sub`

the dub room: two tempo-synced tape echoes (dotted eighth and dotted quarter), a phase sweep on the long return, and a Dattorro plate fed from both. Mono in, stereo out.

**Inputs:** `in`, `bpm` (126), `fb_mod`, `decay_mod`

**Outputs:** `l`, `r`


| Param | Default | Notes |
|---|---|---|
| `beats_a` | `0.75` | dotted eighth |
| `beats_b` | `1.5` | dotted quarter |
| `fb_a` | `0.62` |  |
| `fb_b` | `0.55` |  |
| `tone_a` | `1600` |  |
| `tone_b` | `1100` |  |
| `verb_decay` | `0.86` |  |
| `verb_damp` | `0.44` |  |
| `verb_send` | `0.6` |  |


## `lib/upright-bass.sub`

a plucked double bass, one note at a time: a `string` set going by a finger-shaped pulse, three body resonances (60, 110, 155 Hz), and a hand that damps the note when the gate falls. Takes the same cables as `synth-voice.sub`. A rising gate plucks; a new pitch under a held gate slides the ringing string without a pluck. Even from E1 to G3 (1-second RMS −15.0 to −16.4 dBFS), and a held note falls 20 dB in about 1.1 s. It is in tune to 0.1 cent.

**Inputs:** `voct`, `gate`, `vel` (1), `level` (1)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `ring` | `0.45` | how long a held note lasts: 0.35 is a T60 of 1.6 s, 0.45 3 s, 0.55 5 s |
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

crash cymbal: the kit/hat.sub construction at cymbal scale. A 40-mode metal bank (the 808-hash ratio set, docs/attribution.md) tuned low and a band-passed noise wash, both CONTINUOUSLY DRIVEN by two-stage enveloped noise (a driven resonator gives coloured noise, not a clean ring): an 80 ms stick splash on top of a long exponential wash. Kit voice contract: `trig` fires, `accent` (0..1, latched per hit) sets level and brightness, `choke` grabs it (a hand on the cymbal).

**Inputs:** `trig`, `accent` (0.7), `choke`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `250hz` | metal base: lower = bigger, darker |
| `decay` | `1.0s` | -20 dB time of the tail, seconds |
| `tone` | `7khz` | wash band-pass centre |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/hat.sub`

struck-metal hat, calibrated against real hat samples (acoustic + TR-808, see 2026-07-18-drumkit-design.md §4): a real closed hat is a 150-800 ms broadband noise wash (spectral flatness 0.2-0.55 over 2-16 kHz) with mild metallic peaks and uniform per-band decay — not a ringing mode cluster. So the 40-mode 808-hash bank is CONTINUOUSLY DRIVEN by two-stage-enveloped noise (a driven resonator outputs colored noise, never a clean ring) and mixed under a bandpassed wash of the same driver. Measured here: flatness 0.24, tail 240 ms, centroid 4.6 kHz, peak/median 11 — all inside the sampled-hat envelope. One file, both hats: short decay for closed, long for open, closed trig into the open's choke. Ratios: docs/attribution.md (808 bases x odd multiples 1..13).

**Inputs:** `trig`, `accent` (0.7), `choke`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `450hz` | hash base |
| `decay` | `0.25` | tail seconds AND 0..1 modal ring |
| `tone` | `6.5khz` | wash bandpass centre |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/hat_model.sub`

ring-modulated hi-hat (brighter, TR-808/electronic flavour; complements the darker, acoustic-leaning hat.sub).

**Inputs:** `trig`, `accent` (0.7), `choke`

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `0.0` | pitch, v/oct shift on all carriers |
| `decay` | `0.3s` | tail length, seconds |
| `tone` | `7khz` | brightness: non-resonant lowpass ceiling |
| `dyn` | `0.5` | how far a soft accent drops: 0.5 = 6 dB, 1 = to silence |


## `lib/kit/kick.sub`

physically-modeled kick: membrane modal bank + pitch collapse. Mode ratios are the ideal circular-membrane Bessel zeros (Fletcher & Rossing; docs/attribution.md). Kit voice contract: trig + accent in, accent latched at the hit drives level (0.5 + 0.5*acc) and brightness.

**Inputs:** `trig`, `accent` (0.7)

**Outputs:** `main`


| Param | Default | Notes |
|---|---|---|
| `tune` | `48hz` | fundamental |
| `decay` | `0.45` | 0..1 ring amount onto modal.damping |
| `bend` | `2.5` | pitch-collapse depth, octaves |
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
| `tune` | `480hz` |  |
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



## `lib/talbot-net.sub`

Turn a chord progression into a rhythm. [Fifth Mirror](../../patches/fifth-mirror.patch)
uses twelve ticks per bar. Set `base` for the pitch of slot zero and `ink`
for the phase change written on each accent.

- Connect `clock`, `bar` and `phase` to the transport. Use `edge` for the next
  harmonic move and `reset` to restart the walk.
- Set `record` to zero to read the stored chord at `focus`. Use `play` to gate
  playback and `count` to control the number of pulses.
- `tone` gives the audio difference between the two banks. Use `low` for
  notes, `high` for accents and `slot` for pitch. `strength` measures
  interference, `motion` marks changes and `shared` picks out common tones.

# The subpatch library — interfaces and measured levels

`patches/lib/*.sub` are finished voices. Instantiate before you rebuild. This
is the table that tells you what they take, what they give, and **how loud they
actually are** — the thing no relative "kick channel ~0.85" advice can supply.

```text
k = sub { file: "lib/kick.sub", tune: G1, click: 0.5 }
clk -> k.trig
k.main -> mixer.in1 : 0.85
```

`file:` is quoted and resolves **relative to the file containing the `sub`**.
From `patches/foo.patch` that is `"lib/kick.sub"`; from `patches/etudes/x.patch`
it is `"../lib/kit/kick.sub"`. Absolute paths also work. Every other key
overrides a `param`; unknown keys are compile errors, so a typo is caught by
`check` rather than by silence.

## Interfaces

| Sub | Params (default) | Inputs | Outputs |
|---|---|---|---|
| `lib/kick.sub` | `tune` 50hz, `decay` 0.095s, `click` 0.32 | `trig` | `main` |
| `lib/bass.sub` | `pitch` G1, `decay` 0.22s | `trig` | `main` |
| `lib/hat.sub` | `pitch` 8khz, `decay` 0.05s, `color` 0.15 | `trig` | `main` |
| `lib/mallet.sub` | `tune` A2, `decay` 0.4s | `trig`, `cv` (0) | `main`, `aux` |
| `lib/sym-drone.sub` | `tune` E2, `damp` .84, `damp2` .88, `pos` .28, `pos2` .35, `prate` .18, `pdepth` .45, `pfb` .15, `hold` 0 (1 = never dies), `detune` 0 (root string, v/oct) | `trig`, `root` (0, moves both strings), `fifth` (0.58333, above `root`), `phmix` (0.35) | `main`, `aux` |
| `lib/frozen-cloud.sub` | `secs` 2.5, `seed` 7 | `in`, `freeze`, `lvl` (1) | `main`, `dry`, `hall` |
| `lib/synth-voice.sub` | `wave1` saw, `wave2` pulse, `blend` .35, `osc_lvl` 1, `detune` .004, `oct2` 0, `pw` .5, `sublvl` 0, `sub_oct` −1, `cutoff` 1200hz, `res` .25, `drive` 0, `slope` 1 (ladder; 0 = svf), `track` .5, `env_amt` 2500hz, `attack`/`decay`/`sustain`/`release` .01/.4/.7/.2, `curve` exp, `hp` 5hz, `glide` 0, `vib` 0, `vib_rate` 5.3hz | `voct`, `gate`, `vel` (1), `level` (1), `cut` (0, Hz), `res_mod`, `drive_mod`, `decay_mod` (0, sum onto the params) | `main` |
| `lib/reese.sub` | `sub_freq` 110hz, `saw_freq` 220hz, `detune` .006, `saw_cut` 240, `saw_res` .16, `saw_drive` .7, `sub_cut` 120, `motion_hz` .07hz | `voct`, `level` (0: silent until cabled), `cut_mod` (Hz) | `main`, `sub_out`, `saw_out` |
| `lib/upright-bass.sub` | `ring` .45, `bright` .55, `pos` .37, `finger` .4, `body` .5, `bloom` .5, `tone` 1800hz, `release` .09 | `voct`, `gate`, `vel` (1), `level` (1) | `main` |
| `lib/metal-amp.sub` | `input` 0, `gain` 0, `master` 0 (dB), `bass` 1, `mid` 0.16, `treble` 0.45, `presence` 0.7, `depth` 0.43, `sag` 0.23 | `in` | `main` |
| `lib/clean-amp.sub`, `lib/chime-amp.sub`, `lib/crunch-amp.sub` | as metal-amp without `master`; clean, edge of breakup, classic rock | `in` | `main` |
| `lib/cab-4x12.sub` (metal), `cab-4x12-vintage` (crunch-amp), `cab-4x10` (clean-amp), `cab-2x12` (chime-amp), `cab-1x12` (small combo), `cab-8x10` (bass) | `thump` 0, `edge` 0 (dB) | `in` | `main` |
| `lib/mic-ribbon.sub`, `mic-condenser.sub`, `mic-warm.sub` | none; after a cab, ribbon tames fizz | `in` | `main` |
| `lib/mic-position.sub` | `slide` 0 (inches toward the cone edge: darker, thicker), `back` 0 (inches off the grille) | `in` | `main` |
| `lib/cabinet.sub` | `size` 110hz, `low` 4, `scoop` −5, `presence` 6 (dB), `top` 5khz | `in` | `main` |
| `lib/poly-pad.sub` | `n` 4 (1..8; cable `p1`..`pN`), `strum` 0 (s), synth-voice's `wave1`/`wave2`/`blend`/`detune`/`cutoff`/`res`/`slope`/`track`/`env_amt`/`hp`/ADSR/`curve` at its pad preset, `osc_lvl` .25 per voice | `p1`..`p8` (v/oct; uncabled = 0, A3), `gate`, `vel` (1, live while held), `level` (1), `cut` (0, Hz), `res_mod`, `decay_mod` (0) | `main` (sum of voices) |
| `lib/chords/*.sub`, `lib/chords/<genre>/*.sub` | 68 finished four-note chord sounds with the same ports (`p1`..`p4`, `gate`, `vel` → `l`, `r`), so vary what plays the chords instead of reaching for poly-pad each time; `strum` on some; `patches/kits/<genre>.patch` shows each in a mix |
| `lib/lead-guitar.sub` | `drive` 0.6, `sustain` 18 s, `glide` 0.16, `vibrato` 0.014 (oct) |
| `lib/strip.sub` | `gain` 1, `pos` 0, `width` 1, `send_gain` 0 | `in` or `in_l`/`in_r`, `level` (1), `duck` (1), `pan` (0), `send` (1) | `l`, `r`, `fx` |
| `lib/duck.sub` | `depth_db` −6, `attack` .004, `release` .25, `curve` lin | `trig`, `amount` (1) | `gain` |
| `lib/tape-echo.sub` | `beats_a` .75, `beats_b` 1.5, `fb_a` .62, `fb_b` .55, `tone_a` 1600, `tone_b` 1100, `verb_decay` .86, `verb_damp` .44, `verb_send` .6 | `in`, `bpm` (126), `fb_mod`, `decay_mod` | `l`, `r` (wet only) |
| `lib/master-chain.sub` | EQ, `comp_thr` −16, `comp_ratio` 2.4, `comp_blend` .85, `key_bus` 0, `hold_back` 0 (dB withheld while the glue idles), `clip_drive` 6.5, `clip_blend` .32, `ceiling` −0.4, `true_peak` on | `in_l`/`in_r`, `side_l`/`side_r`, `width` (1.15), `makeup` (3.0 dB) | `l`, `r` |
| `lib/club-master.sub` | `ceiling` −1.0 (dBTP), `drive` 12.5, `key_bus` .35, `hold_back` 6 | as master-chain; `width` (1.0), `makeup` (10.5) | `l`, `r` |

`lib/talbot-net.sub` (a chord progression into a rhythm) is in
`docs/reference/subpatch-library.md`.

## A song's voices and mix: synth-voice, strip, duck

The default way to build a song's pitched parts and its mix. A part is a
voice, a strip, and the strip's two cables into the master:

```text
lead = sub { file: "../lib/synth-voice.sub", cutoff: 1400, env_amt: 3500, slope: 0 }
song.voct7 -> lead.voct
song.gate7 -> lead.gate
song.vel7  -> lead.vel
lead_s = sub { file: "../lib/strip.sub", gain: 0.6, pos: 0.1, send_gain: 0.8 }
lead -> lead_s.in
lead_lvl -> lead_s.level          # the form lane
pump -> lead_s.duck               # duck.sub gain, relative
lead_s.l -> mast.in_l
lead_s.r -> mast.in_r
lead_s.fx -> room.in_l            # post-fader, post-duck
```

- **synth-voice** presets by params (lead is the default): pluck =
  `sustain: 0, decay: 0.7, release: 0.7, cutoff: 600, env_amt: 4000`;
  pad = `wave2: saw, blend: 0.5, slope: 0, curve: lin, attack: 0.3, decay: 1,
  sustain: 0.8, release: 1.5, env_amt: 0`; bass = `blend: 0, sublvl: 0.6,
  sub_oct: 0, cutoff: 200, drive: 0.5, sustain: 0, decay: 0.5, release: 0.5`.
  Set `track: 0` to reproduce a hand-built voice with an untracked filter.
  Velocity into `vel` brightens as well as louder; into `level` it only
  louder. To sweep resonance, drive or decay from a lane, cable `res_mod`,
  `drive_mod` or `decay_mod`: `song.cva7 -> lead.res_mod : 0.6`.
- **upright-bass** is the jazz bass: synth-voice's `voct`/`gate`/`vel`/`level`
  cables, one note at a time. Leave a short gate gap or none between walking
  notes; both re-pluck cleanly. Shorten `ring` for a fast tempo.
- **cabinet** goes between a guitar's distortion and its strip:
  `dirt -> cab.in : 0.5`, `cab -> gtr_s.in`. Without it `overdrive` keeps its
  fizz above 5 kHz. Darker is `top: 3500hz`; a scooped metal tone is
  `scoop: -10` (1.6 LU quieter).
- **metal-amp** then **cab-4x12** is the metal guitar: sum the strings into one
  signal peaking near −10 dBFS, `gate`, `overdrive { model: midhump,
  drive: 0.15, tone: 0.3,
  level: 0.6 }`, amp (`depth: 0.8, presence: 0.2`), cab, strip at `: 0.5`. For other amps wire
  `tube`, `tonestack` and `poweramp` yourself (recipes.md, "Build a guitar amp").
- **Chord pads** are one tone stamped per note, never an instance per chord
  tone by hand. `lib/poly-pad.sub` is one line plus a cable per pitch:

  ```text
  pad = sub { file: "../lib/poly-pad.sub", n: 3, cutoff: 600, attack: 0.6 }
  song.gate6 -> pad.gate
  song.voct6 -> pad.p1             # track harm note cva cvb
  song.cva6  -> pad.p2
  song.cvb6  -> pad.p3
  pad -> pad_s.in
  ```

  For a tone poly-pad does not expose, bind any voice to a `chord` bank by
  hand (`pad = voice { notes: ch }`, `pad.v = sub {...}`): docs/explanation/patch-craft.md
  "Chord pads".
- **strip** replaces `mix` for anything but a static mono kit: no slot limit
  (cables into the master's inputs sum), a stereo source is one strip, the
  `fx` send is tapped after the fader and the duck (a part muted by its lane
  sends nothing, so no reverb ghost), pan is equal-power. Mono `in` at
  centre is −3 dB per side, a stereo pair at centre is unity.
- **duck** turns a kick gate into a gain that dips `depth_db` and returns.
  It multiplies, so the dip is the same in dB whatever the lane level; a
  negative envelope summed onto `mix.lvlN` subtracts a fixed amount and
  mutes quiet sections. One instance per depth (bass deep, returns light).

Worked: `patches/tracker/glasshouse.patch` and `undertow.patch` (each
rebuilt from a hand-patched original; section RMS within 0.4 dB).

### The physical kit — one shared contract

Every `lib/kit/*.sub` has a param `dyn` (default 0.5: how far a soft accent drops, by voice;
1 lets ghost notes go to silence) and takes `trig` and `accent` (0..1, latched per hit, drives
level *and* strike brightness) and gives `main`.

| Sub | Params (default) | Extra inputs |
|---|---|---|
| `kit/kick.sub` | `tune` 48hz, `decay` 0.45, `bend` 2.5 | — |
| `kit/snare.sub` | `tune` 190hz, `decay` 0.35, `snap` 0.5 | — |
| `kit/rock-kick.sub` | `tune` 54hz, `decay` 0.26 s, `beater` 1.4 | — |
| `kit/rock-snare.sub` | `tune` 188hz, `decay` 0.3 s, `wires` 1.6, `room` 0.25 | — |
| `kit/tom.sub` | `tune` 140hz, `decay` 0.6, `bend` 0.3 | — |
| `kit/rim.sub` | `tune` 480hz, `decay` 0.3 | — |
| `kit/clap.sub` | `tune` 1.1khz, `decay` 0.15s | — |
| `kit/hat.sub` | `tune` 450hz, `decay` 0.25, `tone` 6.5khz | `choke` |
| `kit/hat_model.sub` | `tune` 0.0 (v/oct), `decay` 0.3s, `tone` 7khz | `choke` |
| `kit/crash.sub` | `tune` 250hz, `decay` 1.0s (−20 dB time), `tone` 7khz | `choke` |
| `kit/ride.sub` | `tune` 300hz, `decay` 2.0s (−20 dB time of the wash), `tone` 6khz, `wash` 0.5 | `bell` (0 bow, 1 bell), `choke` |
| `kit/brush.sub` | `tune` 200hz, `decay` 0.12s (−20 dB time of the tap), `tone` 3.5khz, `wires` 0.5 | `stir` (held 0..1) |

**`decay` units are inconsistent and this will bite you.** On the modal voices
(`kick`, `snare`, `tom`, `rim`, `hat`) it is a 0..1 ring amount. On `clap`,
`hat_model`, `crash`, `ride` and `brush` it is **seconds**. Check the table before copying a value across.

**Cabling `accent` replaces the 0.7 default** rather than adding to it. If you
want per-hit dynamics around a floor, cable a constant base too:

```text
0.5 -> chat.accent            # floor
coin.a -> chat.accent : 0.4   # accents ride on top
```

Closed and open hats are two instances of one file, choke-coupled:

```text
chat = sub { file: "lib/kit/hat.sub", decay: 0.22 }
ohat = sub { file: "lib/kit/hat.sub", decay: 0.45 }
pat.trig -> chat.trig
open_pat.trig -> ohat.trig
pat.trig -> ohat.choke        # every closed hit chokes the open ring
```

A ride pattern and a brushed snare (`demo.*` in each file plays these):

```text
ride  = sub { file: "lib/kit/ride.sub" }
brush = sub { file: "lib/kit/brush.sub" }
t = transport { bpm: 140, division: 2, swing: 0.333 }   # 2:1 eighths
rp = stepseq { gates: [1, 0, 1, 1], vels: [0.7, 0, 0.8, 0.45] }
t.clock -> rp.clock
rp.trig -> ride.trig
rp.vel  -> ride.accent
arm = lfo { freq: 0hz }                 # half a sine per beat: one swish
t.beat_phase -> arm.phase : 0.5
arm -> brush.stir : 0.8
bp = stepseq { gates: [0, 1] }          # taps on 2 and 4
t.beat -> bp.clock
bp.trig -> brush.trig
```

## Measured output levels

Each sub instantiated alone, `main -> out.in` at unity, 120 BPM triggers,
`--stats` over 4 s. These are the numbers to stage against.

| Sub | peak | RMS | Note |
|---|---|---|---|
| `bass.sub` | **+3.5** | −8.5 | **clips at unity.** Stage at 0.4–0.5. Also carries −0.008 DC — block it |
| `kick.sub` | −0.6 | −17.9 | the peak anchor; ~0.85 on its channel is the house setting |
| `mallet.sub` | −0.3 | −13.4 | the worked example in `writing-subs.md`; `aux` gives you its envelope |
| `kit/kick.sub` | −3.7 | −21.5 | quieter than `kick.sub`; needs ~+3 dB to swap in |
| `kit/tom.sub` | −3.7 | −19.8 | |
| `kit/hat.sub` | −3.8 | −27.1 | |
| `hat.sub` | −3.5 | −27.7 | |
| `kit/clap.sub` | −2.4 | −28.9 | |
| `kit/snare.sub` | −4.1 | −29.8 | |
| `kit/rim.sub` | −3.6 | −26.5 | |
| `kit/hat_model.sub` | −6.3 | −31.5 | lift it ~3 dB against `kit/hat` |
| `kit/crash.sub` | −5.1 | −21.6 | one hit, RMS over its first second; −20 dB at 0.98 s, centroid 5.7 kHz |
| `kit/ride.sub` | −7.6 | −26.8 | one hit, RMS over its first second; `bell` 1 −5.6/−25.0; swung pattern at 140 −4.7/−20.5, −0.1 peak with bell and accent both at 1 |
| `kit/brush.sub` | −8.0 | −31.0 | one tap, RMS over its first second; `stir` held at 1 −7.5/−24.1, at 0.5 −15.2/−31.4 |
| `synth-voice.sub` | −3.2 | −18.0 | lead defaults, accented eighths A2–A3; pluck −3.3/−20.2, pad −2.1/−12.6, bass −4.4/−20.3 |
| `reese.sub` | −5.2 | −10.8 | `level` 1, E1–D2; `sub_out` −5.6/−8.7, `saw_out` −6.4/−16.1 |
| `upright-bass.sub` | −1.4 | −15.2 | one held E2, RMS over its first second; E1 −2.9/−16.4; walking demo −2.0/−13.9. `bloom: 0` or `body: 1` can pass 0 dBFS |
| `cabinet.sub` | — | — | loudness −0.8 to +0.5 LU on a distorted riff; peaks rise 1.5–5 dB after `overdrive`/`saturate`, 7 after `fold`, 9 after `drive`, so feed it at ~0.5 |
| `poly-pad.sub` | −3.3 | −17.3 | defaults, four voices, the demo's Am7/Fmaj7; a straight sum, so level follows `n` |
| `strip.sub` | — | — | unity: mono at centre −3.0 dB per side, stereo pair at centre 0 dB |
| `duck.sub` | — | — | `gain` 1.0 at rest, 0.501 at the −6 dB dip, back to 0.99 at `release` |
| `sym-drone.sub` | −3.4 | −21.7 | defaults, re-struck every half second |
| `frozen-cloud.sub` | −11.2 | −26.9 | measured through its own demo; feed it **hot** (×2) — its staging assumes a string-level input |

Two consequences worth internalising:

- **The kit is not level-matched.** Peaks span 5.6 dB and RMS about 12 dB. A
  bare `mix { levels: [1,1,1,1] }` across the kit is a bad mix by default.
- **`bass.sub` is the only voice that clips at unity on its defaults.** Every "why is my mix
  distorting" investigation should check it first.

## Auditioning

Every `.sub` plays itself — its `demo.*` section runs only when the file is
compiled directly:

```bash
mise run play   -- patches/lib/kit/snare.sub
mise run render -- patches/lib/kit/snare.sub -d 4s -o /tmp/s.wav --stats
```

Note the demo sections apply their own gains (`hat.sub` at 0.6, `kit/hat.sub`
and `hat_model.sub` at 0.7, `bass.sub` at 0.5, `sym-drone` and `frozen-cloud`
through `out { level: 0.6 }`), so a demo render is **not** the level the sub
hands you. The table above is.

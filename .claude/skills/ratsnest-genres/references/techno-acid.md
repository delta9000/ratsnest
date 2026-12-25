# Techno / acid — a filter being played, over a machine that never blinks

## The feel

Two ideas repeated until they become architecture: a drum machine that does not
swing and does not fill, and one voice, the acid bass, whose *timbre* carries every
bit of the melody. Detroit adds chords and sorrow; Chicago adds squelch and
none. The patch is small; the automation is the composition.

## Clock

120–135 BPM. Clock sixteenths — the acid line needs them.

```text
# ---- clock tree: sixteenths at 130 BPM ----
master   = clock { bpm: 520 }
eighth   = div { by: 2 }
quarter  = div { by: 2 }
half     = div { by: 2 }
bar      = div { by: 2 }
four_bar = div { by: 4 }
master -> eighth.in
eighth -> quarter.in
quarter -> half.in
half -> bar.in
bar -> four_bar.in
```

## Palette

| Element | Modules | Starting values |
|---|---|---|
| acid line | `tracker`: slurs for slides, a second track for accents | one 16-row pattern |
| acid voice | `vco { wave: saw }` → `ladder` | cutoff base 180, res 0.85, drive 0.8 |
| acid accent | `func` + `math { op: mult }` | fall 0.42 (`exp`), depth ×1.9 |
| acid slide | the track's `slide` + `func { slew: time }` + `xfade { mix: 0 }` | rise/fall 0.06 |
| punch kick | `vco` sine + 2× `func` + noise click + `drive` | 50 Hz, bend 2.0, fall 0.18 |
| boom kick | `func` ping → `svf { res: 0.97 }.bp` | 55 Hz, res 0.97, slow cutoff drop |
| clap | `noise` → `svf.bp` 1800 + `func { fall: .13 }` | on 2 and 4 |
| metal hat | `patches/lib/kit/hat_model.sub` | ring-modded squares under a wash |
| reese | 2× detuned `vco` saw + `math { op: sub }` notch, or `lib/reese.sub` | detune 0.006 v/oct |
| hoover | 2× `vco` pulse + PWM + pitch sweep + `chorus` | sweep 0.5 oct over 0.5 s |

## Signature moves

Write the line as a `.trk`. A slide is a slur (`~A2`: new pitch, no
re-attack), and the accents are a drum lane on a second track.

```text
# acid.trk -- one row per sixteenth
track acid note
track acc  note len 1

pattern riff 16
lane acc  x... ..x. .x.. x...
00 | A1
01 | A1
02 | ~A2             # slide up an octave
03 | A1
04 | C2
05 | A1
06 | G2
07 | ~A1             # slide back down
08 | A1
09 | E2
10 | A1
11 | A1
12 | C2
13 | ~D2
14 | A1
15 | G1

order |: riff
```

### 1. Accent widens the envelope, it does not add a bump

An accented step is louder *and* the
filter envelope reaches further — the whole "wow". Do not sum a DC offset onto
cutoff; multiply the envelope. Give `math` a `b: 1` base so an unaccented note
passes its envelope through untouched and an accented one scales it.

```text
# ---- acid: the line, its envelope, its accent ----
song = tracker { file: "acid.trk" }
master -> song.clock

acid_env = func { rise: 0.001, fall: 0.33, curve: exp }
song.acid.gate -> acid_env.trig
acc_env = func { rise: 0.001, fall: 0.42, curve: exp }
song.acc.gate -> acc_env.trig

acid_depth = math { op: mult, b: 1 }  # unaccented = env x 1
acid_env -> acid_depth.a
acc_env -> acid_depth.b : 0.9         # accented    = env x 1.9
```

### 2. Slide is a portamento that only slurs switch on

`func` with nothing on `trig` slews toward `in` — that is the portamento. An
acid line only glides on slide steps, so crossfade between the raw stepped pitch
and the slewed one with the track's `slide` output, which is 1 while the
sounding note was slurred into and 0 otherwise. `slew: time` gives every
interval the constant slide time of the original machines; the default slews a semitone twelve
times faster than an octave. `xfade`'s `mix` base is 0.5; set it to
0 in the config or `slide` cannot own it.

The retrigger suppression falls out for free: a slur holds the gate high, so
the filter envelope keeps falling through the pitch change. Bark into moan.

```text
acid_gl = func { rise: 0.06, fall: 0.06, slew: time }
song.acid.voct -> acid_gl.in
acid_pitch = xfade { mix: 0 }         # zero the base; `slide` owns it
song.acid.voct -> acid_pitch.a
acid_gl -> acid_pitch.b
song.acid.slide -> acid_pitch.mix

acid_osc = vco { freq: 220hz, wave: saw }
acid_pitch -> acid_osc.v_oct
acid_filt = ladder { cutoff: 180, res: 0.85, drive: 0.8 }
acid_osc -> acid_filt.in
acid_depth -> acid_filt.cutoff : 1500
acid_amp = vca { gain: 0 }
acid_filt -> acid_amp.in
acid_env -> acid_amp.cv : 0.72
acc_env -> acid_amp.cv : 0.18         # accent hits level AND depth
```

Slides are part of the notes, so they survive every copy: `pattern back = riff
rev` still slides in the right places, and `order |: riff*3 back` is a second
phrase for one line of typing (`docs/reference/tracker-format.md`).

Now automate `acid_filt.cutoff` and `acid_filt.res` from slow LFOs or an
arrangement lane. That knob-twiddle *is* the arrangement — DJ Pierre's whole
technique.

### 3. Punch kick: pitch sweep plus a click

It reads punchier than the boom kick below because a separate filtered noise click is
summed under the attack. Three envelopes — pitch (fast), body (medium, `log`),
click (near-instant) — then saturation, so the peak anchors the mix.

```text
# ---- punch kick ----
k9_penv = func { rise: 0.0004, fall: 0.11, curve: exp }
quarter -> k9_penv.trig
k9_aenv = func { rise: 0.0006, fall: 0.18, curve: log }
quarter -> k9_aenv.trig
k9_osc = vco { freq: 50hz, wave: sine }
quarter -> k9_osc.sync
k9_penv -> k9_osc.v_oct : 2.0
k9_amp = vca { gain: 0 }
k9_osc -> k9_amp.in
k9_aenv -> k9_amp.cv : 0.95

k9_cenv = func { rise: 0.0002, fall: 0.012, curve: exp }
quarter -> k9_cenv.trig
k9_noise = noise { color: white, seed: 3 }
k9_click = svf { cutoff: 3000, res: 0.2 }
k9_noise -> k9_click.in
k9_camp = vca { gain: 0 }
k9_click.hp -> k9_camp.in
k9_cenv -> k9_camp.cv : 0.5

k9_drive = drive { amount: 0.3, mode: soft }
k9_amp -> k9_drive.in : 0.9
k9_camp -> k9_drive.in : 0.35
```

### 4. Boom kick: ping a resonant filter and let it ring

Different topology entirely: no oscillator. A two-millisecond impulse excites a
filter at `res: 0.97` and the filter's own ringdown *is* the boom; a slow
envelope pulls the cutoff down for the long fall. Read `bp`, not `lp` — you
want the resonance, not the impulse.

```text
# ---- boom kick: pinged twin-T substitute ----
k8_ping = func { rise: 0.0002, fall: 0.002 }
quarter -> k8_ping.trig
k8_body = svf { cutoff: 52, res: 0.97 }
k8_ping -> k8_body.in : 2
k8_drop = func { rise: 0.0005, fall: 0.36, curve: exp }
quarter -> k8_drop.trig
k8_drop -> k8_body.cutoff : 40
k8_amp = vca { gain: 0 }
k8_body.bp -> k8_amp.in
k8_drop -> k8_amp.cv : 0.85
```

The same trick with a noise burst instead of an impulse is the matching analog snare; with
six inharmonic squares and a high-pass it is the metal hat — already packaged as
`patches/lib/kit/hat_model.sub`, so instantiate that rather than rebuilding it.

### 5. Reese and hoover are two different ancestors

**Reese** (Saunderson, 1988): two saws detuned enough to beat audibly, then a
*notch*. `svf` has no notch output — subtract the bandpass from the input.
Sweep the notch centre slowly and you have the DnB "phaser" movement; leave it
static and you have the hollow, vowel-like liquid bass.

**Hoover** (the late-80s rave stab, by way of Mentasm): pulse
oscillators an octave apart under heavy PWM, a downward pitch sweep on every
note, thick chorus. It is a stab, not a bass.

```text
# ---- reese: detuned saws through a swept notch ----
re_a = vco { freq: 220hz, wave: saw }   # 220 base, so A1v really is 55 Hz;
re_b = vco { freq: 220hz, wave: saw }   # on a 110 base it lands at 27.5 and
A1v -> re_a.v_oct                       # the notch has nothing to bite on
A1v -> re_b.v_oct
0.006 -> re_b.v_oct
re_sum = mix { levels: [0.5, 0.5] }
re_a -> re_sum.in1
re_b -> re_sum.in2
re_bp = svf { cutoff: 420, res: 0.75 }
re_sum.out_l -> re_bp.in
re_notch = math { op: sub, b: 0 }     # in - bp = notch (b already defaults
                                      # to 0; explicit for the reader)
re_sum.out_l -> re_notch.a
re_bp.bp -> re_notch.b
re_sweep = lfo { wave: tri, freq: 0.09hz }
re_sweep -> re_bp.cutoff : 260

# ---- hoover: PWM pulses + pitch dive + chorus ----
hv_pwm = lfo { freq: 0.9hz, wave: tri }
hv_a = vco { freq: 110hz, wave: pulse, pw: 0.5 }
hv_b = vco { freq: 220hz, wave: pulse, pw: 0.5 }
hv_c = vco { freq: 220hz, wave: saw }
hv_pwm -> hv_a.pwm : 0.35
hv_pwm -> hv_b.pwm : -0.3
hv_dive = func { rise: 0.002, fall: 1.5, curve: exp }
bar -> hv_dive.trig
hv_dive -> hv_a.v_oct : 0.5
hv_dive -> hv_b.v_oct : 0.5
hv_dive -> hv_c.v_oct : 0.5
0.003 -> hv_b.v_oct
hv_f = svf { cutoff: 1800, res: 0.2 }
hv_a -> hv_f.in : 0.3
hv_b -> hv_f.in : 0.3
hv_c -> hv_f.in : 0.25
hv_ch = chorus { voices: 3, rate: 0.6hz, depth: 0.8, mix: 0.6 }
hv_f.lp -> hv_ch.in_l
hv_f.lp -> hv_ch.in_r
hv_dc = dcblock { cutoff: 20 }        # PWM pulses carry DC
hv_ch.out_l -> hv_dc.in_l
hv_ch.out_r -> hv_dc.in_r
```

```text
# ---- mix ---- (both kicks are wired so the block stands alone; in a track
# you pick one, or layer the boom at 0.25 under the punch for the low tail)
band = mix { levels: [0.85, 0.25, 0.6, 0.5, 0.35],
             pans: [0, 0, 0.1, 0, 0.2] }
k9_drive -> band.in1
k8_amp -> band.in2
acid_amp -> band.in3
re_notch -> band.in4
hv_dc.out_l -> band.in5
k9_aenv -> band.lvl4 : -0.28
k9_aenv -> band.lvl3 : -0.1
band.out_l -> out.left
band.out_r -> out.right
```

## Arrangement

```text
# Arrangement (32 four-bar blocks, 7.38 s each at 130 BPM):
#   0-1   tools    kick + hat only, no melody
#   2-4   acid-in  acid fades up dark; cutoff lane still low
#   5-6   build    hats thicken (euclid hits lane), riser at 6
#   7-12  DROP 1   full groove; res and cutoff ride slow LFOs
#   13-15 strip    kick out, acid alone through the delay; riser 15
#   16-23 DROP 2   drop 1 + reese, accent lane doubled
#   24-26 groove   acid carries; peel the reese
#   27-29 fade
#   30-31 tail     silent guard
```

## Mix targets

- Drop RMS ≈ **−12 dBFS**, crest ~11 dB. Dense and hot.
- Kick channel 0.85, saturated to ~±1 — the peak anchor. The punch kick owns 50–90 Hz;
  the boom kick layered under it owns 35–55. Never both at full at once.
- The acid lives 200 Hz–3 kHz and gets *no* sub. High-pass it at 150 if it fights
  the kick, and duck it only lightly (−0.1) — the squelch should survive.
- Reese: mono below 150, width only in its 250–700 Hz character band.
- Hats above 6 k, ducked −0.13 off the quarter clock so they breathe.
- Three ducking layers per `ratsnest-composition/references/mixing.md`.

## In this repo

- `patches/riffs/locks-native.patch` — an acid bass with cutoff and resonance
  written per step as tracker columns.
- `patches/ion.patch` — a full peak-time acid track: accent lane onto both
  cutoff and level, 16-step interval riff added to the chord root, `sh` holding
  pitch through the decay. Steal its arrangement grid verbatim.
- `patches/lib/kit/` — kick, snare, clap, rim, tom, two hats behind one
  `trig`/`accent`/`tune`/`decay` contract. Cheaper than rebuilding drums.
- `patches/halcyon.patch` — the reese-plus-clean-sub split and the
  chord-tracking `switch` arp.
- `patches/kit.patch` — the accent contract, swelled over four bars by an LFO.

## How to break it

1. **Clock the acid line at 3/16.** Feed `song.clock` from a `div { by: 3 }`
   off the sixteenth clock (drums on their own `tracker` or the `div` tree). A
   16-step pattern against a 4/4 bar realigns every three bars — one lane,
   endless variation, still locked.
2. **Put the slides on a `turing`.** `turing.bit1 -> acid_pitch.mix` in place of
   `song.acid.slide` makes the glides mutate slowly while the notes stay fixed.
3. **Two 303s at different resonances**, one panned ±0.4, both from the
   same `.trk` but one `tracker` clocked through a `div { by: 2 }`. Instant
   Hardfloor.
4. **Overdrive the acid, not the kick.** `overdrive { model: hardclip, drive: 0.7 }`
   after the ladder. The genre's "acid tracks are just distortion" school.
5. **Take the kick out and leave the duck in.** Keep `k9_aenv` driving the mix
   ducks with the kick channel at 0. Sixteen bars of pumping nothing.

## Listening

- **Phuture — "Acid Tracks"** — the acid bass as lead instrument for twelve minutes.
  Listen for how rarely the *notes* change and how constantly the filter does.
- **Model 500 — "No UFO's"** — punch-kick anatomy in the open: click, body, sweep.
- **Hardfloor — "Acperience 1"** — two 303s interleaved; different resonance
  settings are what separates them, not different notes.
- **Robert Hood — *Minimal Nation*** — subtraction as arrangement. Count the
  simultaneous voices; it is rarely more than four.
- **Second Phase — "Mentasm"** — the hoover in its original habitat; note the
  pitch dive on *every* stab, not just the first.
- **Plastikman — *Sheet One*** — boom-kick ringdown with almost nothing on top;
  the pinged-filter recipe at full length.

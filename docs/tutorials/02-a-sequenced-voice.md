# 2. A sequenced voice

In this tutorial you build a bassline: a clock, a step sequencer, an
oscillator, an envelope, a filter and an amplifier. Then you add a hi-hat
made from noise, and an echo. You will learn how pitch, gates and envelopes
travel as signals, which is most of what there is to know about patching.

You need a working build from [1. Your first sound](01-first-sound.md).

## A clock and some notes

Create `patches/mine/bassline.patch`:

```text
clk = transport { bpm: 120, division: 4 }
seq = stepseq { steps: [A2v, A2v, C3v, A2v, E3v, A2v, G2v, A2v] }
clk.gate -> seq.clock

osc = vco { freq: 220hz, wave: saw }
seq.cv -> osc.v_oct
osc -> out.in : 0.2
```

Render eight seconds and listen:

```sh
mise run render -- patches/mine/bassline.patch -d 8s -o bass.wav --stats
```

You hear a pattern of eight sixteenth notes repeating. Neighbouring notes of
the same pitch run together.

`transport` is the musical clock: 120 beats per minute, divided into four
sixteenths per beat. Its `gate` output is high for the first half of every
sixteenth. Each time it rises, `stepseq` moves to its next step.

The steps are written as note names with a `v` on the end: `A2v`, `C3v`. That
`v` means *volts per octave*, the pitch signal every module in ratsnest uses:
0 is the note A3, 1 is an octave up, −1 an octave down. The oscillator's base
is 220 Hz, which is A3, so `seq.cv` cabled into `v_oct` moves it to the
right notes. (Without the `v`, `A2` would be a frequency in Hz, 110, which is
what you want in a `freq:` value but not on a pitch cable.)

## Notes that start and stop

Right now the oscillator never stops; the notes only change pitch. To give
each note a shape, you need an envelope and an amplifier. Replace the last
line, `osc -> out.in : 0.2`, with:

```text
env = adsr { attack: 0.003, decay: 0.18, sustain: 0.2, release: 0.08 }
seq.gate -> env.gate

amp = vca { gain: 0 }
osc -> amp.in
env -> amp.cv

amp -> out.in : 0.5
```

`stepseq` has a `gate` output that is high while a note is held. The `adsr`
envelope turns that into a curve: it rises to 1 in 0.003 seconds (`attack`),
falls towards 0.2 (`decay`, `sustain`) while the gate stays high, and fades to
0 once the gate falls (`release`).

The `vca` multiplies its input by its gain. Its base `gain` is set to 0, and
the envelope is cabled into `cv`, which adds to the gain. So the amplifier is
silent until the envelope opens it. If you leave out `gain: 0`, the default
gain of 1 sums in underneath and the note never goes quiet. This "zero the
base, then cable in" move is one you will make constantly.

Render it. The bassline now plucks.

## Rests

Add a `gates` list to the sequencer, so some steps are silent:

```text
seq = stepseq { steps: [A2v, A2v, C3v, A2v, E3v, A2v, G2v, A2v],
                gates: [1, 0, 1, 1, 1, 0, 1, 1] }
```

Newlines inside braces are fine. Render again, and the line starts to groove.

## A filter that follows the envelope

A saw wave is bright. Put a low-pass filter between the oscillator and the
amplifier, and let the same envelope open it. Replace `osc -> amp.in` with:

```text
filt = ladder { cutoff: 200hz, res: 0.5 }
osc -> filt.in
env -> filt.cutoff : 1800
filt -> amp.in
```

The `ladder` filter's cutoff sits at 200 Hz, and every note's envelope adds
up to 1800 Hz on top, so each note starts bright and closes as it decays.
`filt` on its own means the filter's first output, its low-pass.

Render it. Try `res: 0.8`, or a cable depth of 3000, and render again. Then
put the values back.

## A hi-hat from noise

Drums in ratsnest are built like any other sound. Add a hi-hat: white noise,
high-passed, with a very short envelope, triggered by a Euclidean rhythm that
spreads five hits as evenly as it can over sixteen steps. Add these lines to
the end of the file:

```text
hits = euclid { steps: 16, hits: 5 }
clk.gate -> hits.clock
hiss = noise
hp = svf { cutoff: 8khz, res: 0.4 }
hiss -> hp.in
hat_env = adsr { attack: 0.001, decay: 0.04, sustain: 0, release: 0.04 }
hits.gate -> hat_env.gate
hat = vca { gain: 0 }
hp.hp -> hat.in
hat_env -> hat.cv

hat -> out.left : 0.15
hat -> out.right : 0.25
```

`noise` needs no settings, so it has no braces. `hp.hp` is the `hp` output of
the module you named `hp`. The hat is a little
louder on the right.

## An echo, and a measurement

Finally, put a delay on the bass. Replace `amp -> out.in : 0.5` with:

```text
dly = delay { time: 375ms, feedback: 0.4, mix: 0.3 }
amp -> dly.in
dly -> out.in : 0.5
```

375 ms is a dotted eighth at 120 BPM, so each echo lands three steps after its
note, in time with the pattern.

Render with taps, which measure single parts without editing the patch:

```sh
mise run render -- patches/mine/bassline.patch -d 8s -o bass.wav --stats 4s \
    --tap hat --tap bass=amp
```

Besides `bass.wav` you get `bass.hat.wav` and `bass.bass.wav`, and a level
table for each. The hat tap peaks near +2 dBFS because a tap reads the module
itself, before the 0.15 on its cable. This is how you find out how loud each
part really is before you mix.

## What you have

Your patch should match `patches/tutorial/bassline.patch`. You have:

- clocked a sequencer and written pitches as `…v` note names,
- shaped notes with an envelope, a filter and a zeroed amplifier,
- built a drum sound from noise and a rhythm from `euclid`,
- measured parts with `--tap`.

Writing longer music with `stepseq` gets awkward quickly. The next tutorial,
[3. A song with the tracker](03-a-song-with-the-tracker.md), writes the notes
in a separate text file instead.

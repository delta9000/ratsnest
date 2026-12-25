# 1. Your first sound

In this tutorial you build ratsnest, write a patch from an empty file, render
it to a WAV, and then change it while it plays. At the end you will have a
slowly breathing drone, and you will have used every part of the daily loop:
write, check, render, play, edit.

It takes about twenty minutes, most of it building.

## Build it

You need Linux with PipeWire 1.6 or newer (with its development headers), a
C++20 compiler, and [mise](https://mise.jdx.dev/), which fetches the right
`cmake` and `ninja` for you.

```sh
git clone https://github.com/delta9000/ratsnest.git
cd ratsnest
mise run build
```

When it finishes, `./build/ratsnest` with no arguments prints its usage.

Make a folder for your own patches beside the shipped ones:

```sh
mkdir -p patches/mine
```

`patches/mine/` is ignored by git and by the test suite, so nothing you put
there affects the repository.

## One oscillator

Create `patches/mine/drone.patch` with two lines:

```text
osc = vco { freq: 110hz, wave: saw }
osc -> out.in : 0.2
```

The first line declares a module: a `vco` (oscillator) named `osc`, set to
110 Hz and a sawtooth wave. The second is a cable from `osc` into the `in`
input of `out`, the speakers, at a level of 0.2. Oscillators run at full
scale, so the cable's level is how loud it is.

Check it:

```sh
mise run check -- patches/mine/drone.patch
```

It prints `ok`, after a few lines from `mise`, which brings the build up to
date first. Now render ten seconds:

```sh
mise run render -- patches/mine/drone.patch -d 10s -o drone.wav --stats
```

Open `drone.wav` in any audio player. You will hear a steady, buzzy low A.
The `--stats` output tells you how loud it is. It starts with:

```text
peak  -12.6 dBFS   true peak  -12.2 dBTP   rms  -18.8 dBFS   dc +0.00000
loudness  -16.7 LUFS integrated   range  0.0 LU   brightness  1086 Hz
```

0 dBFS is the loudest a sample can be without clipping, and LUFS measures
loudness as ears hear it.
[Render and measure](../how-to/render-and-measure.md) explains the rest.

## Two oscillators, slightly apart

Replace the file with two oscillators, one on each side:

```text
osc1 = vco { freq: 110hz, wave: saw }
osc2 = vco { freq: 110.7hz, wave: saw }
osc1 -> out.left : 0.2
osc2 -> out.right : 0.2
```

Render again. The two oscillators are 0.7 Hz apart, so they drift in and out
of phase and the sound slowly shimmers between your speakers.

## Make a mistake on purpose

On the first line, change `wave: saw` to `wave: sawtooth` and check:

```text
patches/mine/drone.patch:1:27: error: parameter 'wave' expects one of: sine, tri, saw, pulse (did you mean 'saw'?)
```

Every error names the file, line and column, and most list the valid names or
suggest the nearest one. Put `saw` back.

## Add a filter that breathes

Now send both oscillators through a low-pass filter, and let an LFO
(a low-frequency oscillator, too slow to hear as a note) move its cutoff.
Replace the file with:

```text
# drone -- two detuned saws through a slowly breathing low-pass
osc1 = vco { freq: 110hz, wave: saw }
osc2 = vco { freq: 110.7hz, wave: saw }
filt = svf { cutoff: 400hz, res: 0.3 }
breath = lfo { freq: 0.1hz }

osc1 -> filt.in : 0.5
osc2 -> filt.in : 0.5
breath -> filt.cutoff : 300
filt.lp -> out.in : 0.4
```

Two things are new here.

Both oscillators are cabled into the same `filt.in`. Cables into one input
add together, so `in` receives half of each.

`cutoff: 400hz` sets the filter's *base*. The LFO swings between −1 and 1,
and its cable has a depth of 300, so it adds anywhere from −300 to +300 Hz on
top. The cutoff moves between 100 and 700 Hz, once every ten seconds. This is
how all modulation works in ratsnest: a value in braces is the starting
point, and cables add to it.

`filt.lp` names the filter's low-pass output. (`svf` also has `bp` and `hp`,
band-pass and high-pass.) `res` is resonance: how strongly the filter rings
at its cutoff.

Render twenty seconds and listen to it open and close.

## Play it, and change it while it plays

Now play it live:

```sh
mise run play -- patches/mine/drone.patch
```

A meter appears and the drone plays through PipeWire. Leave it running and
open the patch in your editor.

Change `res: 0.3` to `res: 0.7` and save. Within a moment the filter starts to
whistle as it sweeps, with no gap in the sound. Change it back.

Now add a sine wave an octave below and a reverb. Add these lines, and change
the last cable so the filter feeds the reverb:

```text
sub  = vco { freq: 55hz, wave: sine }
space = reverb { decay: 0.8, mix: 0.35 }

filt.lp -> space.in_l : 0.4
filt.lp -> space.in_r : 0.4
sub -> out.in : 0.15
space.out_l -> out.left
space.out_r -> out.right
```

Delete the old `filt.lp -> out.in : 0.4` line and save. The sound crossfades
to the new patch. The oscillators and the LFO keep their place, because
modules keep their state across a save as long as their names and types do
not change.

Finally, misspell `filt.cutoff` as `filt.cutof` in the `breath` cable and
save. The error prints, and the drone keeps playing. A mistake never stops
the sound. Fix it, save, and press Ctrl-C when you are done.

## What you have

Your patch should now match `patches/tutorial/drone.patch`. Along the way you
have:

- declared modules and connected them with cables,
- set a base value and added modulation on top of it,
- checked, rendered and measured a patch,
- played it live and changed it without stopping it.

Next, [2. A sequenced voice](02-a-sequenced-voice.md) turns the drone into
notes. If you want to know why patches work this way, read
[Why ratsnest is shaped this way](../explanation/design.md).

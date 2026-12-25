# 4. A patch that plays itself

In this tutorial you build a generative patch: a melody that slowly mutates,
notes that sometimes do not sound, and a tone that slowly drifts. No
score, no keyboard. You will learn how ratsnest's random modules work and why
a seed makes randomness repeatable.

You need [2. A sequenced voice](02-a-sequenced-voice.md) behind you.

## A melody from a shift register

Create `patches/mine/self-playing.patch`:

```text
clk = clock { bpm: 360 }

melody = turing { len: 8, prob: 0.08, seed: 12 }
clk -> melody.clock
scale = quant { scale: [0, 3, 5, 7, 10], root: 0 }
melody.out -> scale.in : 2

osc = vco { freq: 220hz, wave: tri }
scale -> osc.v_oct
osc -> out.in : 0.2
```

Render thirty seconds:

```sh
mise run render -- patches/mine/self-playing.patch -d 30s -o self.wav
```

`turing` is a shift register of random bits, after the Turing Machine
module. Its `out` is a value from 0 to 1 that repeats every `len` clock ticks,
here eight, so you hear a loop. `prob` is the chance, on each tick, that a
bit flips: at 0.08 the loop changes a little on most passes, and slowly becomes
a different melody.

`quant` snaps a pitch to a scale. The cable depth of 2 spreads the turing's
0..1 over two octaves, and the scale `[0, 3, 5, 7, 10]` (a minor
pentatonic, in semitones above the root, A) keeps every note consonant.

## Locked or free

Change `prob: 0.08` to `prob: 0` and render again. The melody never changes:
a locked loop. Set it to `0.5` and it never settles. Somewhere around 0.05 to
0.15 is where it sounds composed rather than random. Put it back to 0.08.

Now render the same patch twice. The two files are identical. Every random
module in ratsnest takes a `seed`, and the same seed gives the same sequence.
Change `seed: 12` to `seed: 13` and you get a different melody, repeatably.
When you find a seed you like, it is part of the piece. This tutorial goes on
with 12.

To hear other takes without editing, add `--seed 2` (any number to 9999) to
`render` or `play`: it moves every seed in the patch at once. `--seed random`
picks a number and prints it.

## Notes that sometimes rest

A melody that plays every tick is relentless. Strike each note through a
low-pass gate, and let a coin toss decide whether it is struck. Replace
`osc -> out.in : 0.2` with:

```text
coin = bern { prob: 0.6, seed: 3 }
clk -> coin.gate

pluck = lpg { damp: 0.4, decay: 0.5 }
osc -> pluck.in
coin.a -> pluck.strike
pluck -> out.in : 0.3
```

`bern` sends each clock pulse to its `a` output with probability 0.6, or to
`b` otherwise. Only `a` strikes the `lpg`, a low-pass gate that opens and
closes like a plucked string. Now about six notes in ten sound, and the
rests are random too.

## Slow drift

Let the tone change slowly. Add an LFO with a period of about half a
minute on the gate's damping, and a hall reverb. Replace
`pluck -> out.in : 0.3` with:

```text
drift = lfo { freq: 0.03hz }
drift -> pluck.damp : 0.25

space = reverb { model: hall, decay: 0.8, mix: 0.4 }
pluck -> space.in_l : 0.2
pluck -> space.in_r : 0.2
space.out_l -> out.left
space.out_r -> out.right
```

Render a minute and listen to the notes brighten and darken. Three things
now move at different speeds: the clock (six notes a second), the melody's
mutation (a change on most loops), and the drift (thirty-three seconds).
Because none of them line up, the patch does not audibly repeat.

## Leave it running

```sh
mise run play -- patches/mine/self-playing.patch
```

While it plays, try changing the scale (`[0, 2, 4, 7, 9]` is major
pentatonic), the clock speed, or the `bern` probability, and save. The
melody keeps its place across every edit, because `melody` keeps its name.
Rename it to `melody2` on all three lines that use it and save, and the
register starts over.

## What you have

With your experiments undone, your patch should match
`patches/tutorial/self-playing.patch`. You have:

- generated a melody with `turing` and kept it in key with `quant`,
- balanced locked and fresh randomness with `prob`,
- made randomness repeatable with seeds,
- added chance with `bern` and slow change with an LFO.

That is the end of the tutorials. From here:

- [How-to guides](../README.md#how-to-guides) for specific jobs, such as
  playing from a keyboard or loading a CLAP plugin.
- [Modules](../reference/modules.md) for everything you can patch.
- [Patch craft](../explanation/patch-craft.md) for the lessons learned the
  hard way.
- `patches/infinidub/infinidub.patch` for the same tools at full size: dub
  techno that rewrites itself for as long as you leave it on
  (`mise run infinidub`).
- `patches/etudes/` for small generative patches that each make one idea
  clear, and `patches/` for complete pieces.

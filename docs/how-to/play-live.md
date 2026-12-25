# Play a patch live and edit it while it runs

`play` sends a patch to PipeWire and reloads it every time you save. All
options are in [CLI: play](../reference/cli.md#play).

## Start it

```sh
mise run play -- patches/first.patch
```

The status line shows a peak meter per side (a dB figure per channel when the
patch plays more than two) and the xrun count, which goes up each time the
patch misses a buffer. Ctrl-C quits. A patch with an error does not start:
the error prints and `play` exits.

For lower latency, ask PipeWire for a smaller buffer:

```sh
mise run play -- patches/first.patch --latency 128/48000
```

If xruns climb, raise the buffer or simplify the patch. If PipeWire runs the
device at another rate than `--rate` (48000 by default), a warning prints;
match it with `--rate 44100` and the patch sounds the same.

## Edit while it plays

Open the patch in an editor and save:

- **Change an input's value** (`cutoff: 800` to `cutoff: 1200`) and it glides
  there in 20 ms. It prints `reloaded (params)`.
- **Change anything else** (add or remove modules or cables, a cable's depth, a
  setting such as `wave`) and it prints `reloaded (topology)`: the engine
  crossfades to the new graph over 50 ms. Every module that keeps its name and
  type keeps its state: a sequencer stays on its step, a reverb tail keeps
  ringing.
- **Make a mistake** and the error prints as `file:line:col`; the last good
  version keeps playing. Fix it and save again.
- **Rename a module** to reset it on purpose, for example to clear a feedback
  loop that has run away, without stopping playback.

`.sub` and `.trk` files the patch uses are watched too. Saving a `.trk`
keeps the song's current step and row.

## Watch a value

```sh
mise run play -- patches/x.patch --watch lead.env
```

The status line shows the signal's current value as `watch=`. Name a module and
one of its outputs; without a port it shows the first output. An input cannot
be watched, so to follow a cutoff watch what drives it. Two names need care:

- One voice of a group, counted from 0: `--watch 'keys.osc#2'`. Plain `keys.osc`
  is an error.
- A module inside a sub: `--watch kick.kosc`. The sub's own outputs
  (`kick.main`) cannot be watched.

`watch=unavailable` means a save removed the watched module or port.

## Feed in outside audio

`play` opens a PipeWire capture stream named `ratsnest-capture`. Every
`extin` in the patch reads it:

```text
ext = extin
ext -> fx.in
```

Connect a source to `ratsnest-capture` in your patchbay (qpwgraph, Helvum, or
`pw-link`). Under `render`, `extin` is silent.

## Record a take

A `rec` module writes what reaches it to a WAV file when the graph is torn
down (when you quit, or on a `topology` reload):

```text
take = rec { file: "take.wav", secs: 300 }
mix.out_l -> take.in_l
mix.out_r -> take.in_r
```

It stops after `secs` seconds (30 unless you set it, 600 at most). A gate on
its `gate` input records only while the gate is high. A `topology` reload
mid-take ends that take and starts another. No take overwrites a file: the
next free name is used (`take.wav`, `take.2.wav`, `take.3.wav`), and
`recorded N frames -> take.2.wav` says which. The path starts from the folder
you ran `play` in, not the patch's.

For offline stems, `render --tap` is simpler
([Render and measure](render-and-measure.md)).

## Play from a keyboard

See [Play from a MIDI keyboard](play-a-midi-keyboard.md).

# Play a patch live and edit it while it runs

`play` sends a patch to PipeWire and reloads it every time you save. All
options are in [CLI: play](../reference/cli.md#play).

## Start it

```sh
mise run play -- patches/first.patch
```

The status line shows a peak meter per side and the xrun count. Ctrl-C quits.
For lower latency, ask PipeWire for a smaller buffer:

```sh
mise run play -- patches/first.patch --latency 128/48000
```

If xruns climb, raise the buffer or simplify the patch. If PipeWire runs the
device at another rate than `--rate` (48000 by default), a warning prints;
match it with `--rate 44100` and the patch sounds the same.

## Edit while it plays

Open the patch in an editor and save:

- **Change a value** (`cutoff: 800` to `cutoff: 1200`) and it glides there.
- **Add or remove modules or cables** and the engine crossfades to the new
  graph over 50 ms. Every module that keeps its name and type keeps its state:
  a sequencer stays on its step, a reverb tail keeps ringing.
- **Make a mistake** and the error prints as `file:line:col`; the last good
  version keeps playing. Fix it and save again.
- **Rename a module** to reset it on purpose, for example to clear a feedback
  loop that has run away, without stopping playback.

`.sub` and `.trk` files the patch uses are watched too. Saving a `.trk`
keeps the song's current step and row.

## Watch a value

```sh
mise run play -- patches/x.patch --watch lead.f.cutoff
```

The status line shows the signal's current value. A voice member reads as
`keys.osc#2`. To leave watch points in a patch, put a `scope { label: name }`
on the signal: it is a passive tap that changes nothing.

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
down (when you quit, or on a structural reload):

```text
take = rec { file: "take.wav", secs: 300 }
mix.out_l -> take.in_l
mix.out_r -> take.in_r
```

Its buffer is allocated up front for `secs` seconds (at most 600). A
structural edit mid-take writes the outgoing take and starts a new one that
overwrites it, so avoid structural edits while recording. For offline
stems, `render --tap` is simpler ([Render and measure](render-and-measure.md)).

## Play from a keyboard

See [Play from a MIDI keyboard](play-a-midi-keyboard.md).

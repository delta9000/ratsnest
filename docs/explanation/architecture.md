# How a patch becomes sound

What happens between saving a `.patch` file and hearing it, and why each step
sits where it does. Useful when a diagnostic, a hot-reload, or a feedback loop
behaves in a way that seems odd. Section 7 of the
[design spec](../superpowers/specs/2026-07-10-ratsnest-design.md) has the
original architecture; the code is in `src/`.

## The pipeline

```text
.patch text
  │  dsl/      lexer → parser → AST (declarations, cables), errors with line:col
  ▼
  │  graph/    expand subpatches, embed .trk files, expand voice groups
  │            → one flat list of modules and cables
  ▼
  │  graph/    validate types, ports, params, units; sort into processing
  │            order; mark feedback edges → a compiled Graph
  ▼
  │  engine/   live only: Controller (main thread) diffs it against the
  │            playing graph → param glides, or a whole new graph to swap in
  ▼
  │  engine/   Engine runs the graph one sample at a time (live, inside
  │            RtRunner on the audio thread; offline, called directly)
  ▼
PipeWire stream (play) · WAV file (render) · CLAP host buffers (ratsnest.clap)
```

Everything above the Engine runs on the main thread and may allocate,
read files and take its time. The audio thread only runs a graph that is
already built.

## Parsing and expansion

The lexer and parser (`src/dsl/`) are hand-written and small, because the
grammar is two statements. Their job is mostly diagnostics: every token keeps
its line and column, and an unknown name is reported with its closest match.

Before anything is checked, three compile-time expansions flatten the patch:

- **Subpatches** are stamped in with their instance name as a prefix
  (`k = sub { file: "lib/kick.sub" }` creates `k.osc`, `k.env`, ...). Params
  replace their defaults before the body compiles.
- **Tracker files** are read and embedded as config text, so a `.trk`
  mistake reports at `song.trk:line:col`.
- **Voice groups** stamp each `name.member` once per voice as
  `name.member#i` and resolve cables by the
  [voice group rules](../reference/patch-syntax.md#voice-groups).

After expansion there are no subpatches or voices left, only modules and
cables. Polyphony costs nothing at run time beyond the extra modules, and no
module knows it is in a voice.

## Compiling the graph

Validation checks every module type, port, config, enum value and unit
against the registry (`src/dsp/registry.cpp`), which is the same metadata
`ratsnest describe` prints. Then the modules are put into processing order:
each module runs after the modules that feed it.

A cable loop has no such order. The sort breaks it at a fixed point
(declaration order decides), so the cable that closes the loop reads its
source's value from the previous sample. That one-sample delay is what a
physical cable loop costs, and it is why feedback (`func.eoc -> func.trig`,
FM between two oscillators, a delay feeding a filter feeding the delay)
works with no special syntax. It also means a loop's sound can change by a
sample's worth of timing if you reorder declarations.

## Running the graph

The engine processes one sample at a time through the whole graph. For each
module it sums every incoming cable (source value × depth) onto each input's
base, calls `process()`, and stores the outputs. Per-sample processing is
less efficient than blocks, but it makes every feedback loop one sample long
and every signal usable as audio. The perf work is in keeping `process()`
cheap.

Guards protect the output. Denormals are flushed to zero, and any module
output that something reads (a cable source, `out`, a tap or a watch) is
replaced with 0 if it is not a finite number.

## Hot-reload

The watched files are the patch and every `.sub` and `.trk` it names, but not
samples: after replacing a `.wav`, save the patch with a structural change.
When one changes, the main thread compiles the new patch. If it
fails, the errors print and the old graph plays on; the files of both
versions stay watched, so the fix can be in either. If it succeeds, the
Controller compares it with a shadow copy of the playing graph:

- **Same structure, new values.** The changed inputs are sent through the
  lock-free command queue as glide targets. The audio thread moves each one
  smoothly to its new base over 20 ms. Inputs a module marks as discrete (`glide`
  false in `ratsnest describe`, such as `tracker.clock` or `bern.reset`)
  jump instead; most inputs, including most gates, glide.
- **Different structure.** Anything but an input's value counts: a module or
  cable added, removed or reordered, a cable's depth, a config such as `steps`
  or `wave`, any edit to a `.trk`. The new graph is handed to the audio thread with a
  list of modules whose name and type both survive. On adoption, each of those
  copies its state from the old instance, and the engine crossfades from the
  old graph to the new over 50 ms. The old graph returns to the main thread to
  be freed. A save that arrives during a crossfade is held and applied as soon
  as the fade finishes. If several arrive, only the newest is kept.

This is why renaming a module resets it, and why changing a module's type
does too: state only migrates between the same name and the same type.

## Threads

`play` runs four threads. The main thread owns the Controller, polls the file
watcher and frees retired graphs. PipeWire calls the other three in real
time: one renders audio, one receives MIDI and one captures the input for
`extin`. The last two only push into lock-free rings that the audio thread
empties at the start of a block. MIDI events carry a timestamp, so
each sounds on its own frame and not at the block's edge. The rings belong to
RtRunner, not to the graph, so no note is lost in a swap.

## Four front ends, one core

`render`, `play`, `ratsnest.clap` and the browser compiler share the parser,
the compiler and the Engine that runs a graph. The two live ones also share the Controller
(hot-reload) and RtRunner (the audio-thread wrapper with its command queue
and crossfade). They differ in who calls the audio loop:

- `render` builds an Engine directly and calls it in a plain loop as fast
  as the CPU allows, writing the result to a WAV. There is no reload, so no
  Controller or RtRunner. With `--midi`, events from the file are fed in on their
  sample. Output is deterministic for a given patch and seeds.
- `play` lets PipeWire call it from the device's real-time thread. MIDI and
  audio input arrive through their own PipeWire ports. A file watcher on the
  main thread drives hot-reload.
- `ratsnest.clap` lets the DAW call it per block. Host notes become MIDI
  events at their frame, the host's transport becomes MIDI clock for
  `transport { follow: midi }`, and a 200 ms host timer polls the watcher. In
  a host without timers hot-reload is off. The output is stereo.
- The [browser compiler](../../web/README.md) is the engine built to
  WebAssembly. Like `render` it has no reload and no live input.

A behavior verified with `render` holds live, apart from device timing and
the ±1 clamp `play` applies at the device. That
is why the test suite and the render baseline can guard what you hear.

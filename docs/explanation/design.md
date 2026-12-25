# Why ratsnest is shaped this way

ratsnest is a modular synthesizer whose patch is a plain-text file. Most of
its behavior follows from a handful of decisions made at the start and kept
since. This page explains them and what each one costs. The authoritative
statement is the design spec,
[`docs/superpowers/specs/2026-07-10-ratsnest-design.md`](../superpowers/specs/2026-07-10-ratsnest-design.md);
`CLAUDE.md` lists the same rules as non-negotiable.

## A personal instrument, not a studio

ratsnest is one person's instrument. It is not a DAW, a host for plugin GUIs
or plugin state, a livecoding language, or a marketplace. That scope keeps the
engine small enough to be reliable. When a feature would need a timeline, a
mixer window or a preset browser, the answer is usually a module, a file
format, or another program.

The focus now is the DSP core: correctness, sound quality and performance. A
graphical node editor was started and then shelved. If one returns, it will be
another view of the same text file, with its canvas layout in a sidecar
(`<name>.patch.layout`), never in the patch.

## The patch is the source of truth

A patch is readable, diffable and versionable. Everything that makes a sound
is in the `.patch` file and the files it names (`.sub`, `.trk`, `.wav`).
Nothing hides in a binary preset or in a window's state.

This rule reaches further than it first seems:

- **The tracker is a text file.** Songs are written in a `.trk` file rather
  than in a GUI or as new patch syntax. See [The tracker](tracker.md).
- **Hosted plugins are headless.** The `plugin` module sets a CLAP plugin's
  params from the patch (`set:`, `params:`) and never opens its window or
  saves its opaque state. Anything a plugin keeps outside its params is out of
  reach. That is the price.
- **`ratsnest.clap` saves no state in the DAW project.** The patch file is the
  plugin. Editing it changes every project that uses it.
- **DX7 banks become text.** `tools/syx2patch.py` converts a `.syx` bank to
  readable `.sub` files rather than loading SysEx at run time.

## Everything is one signal

Audio, control voltages, gates, triggers and clocks are all 32-bit floats at
audio rate. There is no control rate and no event type. Any output can feed
any input: an LFO can be audio, an audio oscillator can clock a sequencer,
and a gate can be multiplied like any other number.

The cost is CPU (a slow LFO runs at 48 kHz) and some care at boundaries: MIDI
and the tracker turn events into steady signals (`gate` held high, `voct`
held after release), and conventions replace types. Gates rise through 0.5;
pitch is volts per octave with A3 (220 Hz) at 0; audio and bipolar CV run
about ±1; unipolar CV runs 0..1. Every port follows them, so a cable never
needs a converter. See [Signal conventions](../reference/patch-syntax.md#signal-conventions).

## No normalling: modulation sums onto a base

On hardware, an unpatched jack is often secretly wired to something else
("normalled"). Panels are fixed, so that hidden wiring saves a cable. Text
costs nothing per cable, so ratsnest has none of it.

Every input has a base value: its default, or the value written in the
module's braces. Every cable into that input adds to the base, scaled by the
cable's depth. That is the whole model:

```text
filt = svf { cutoff: 800hz }    # base: 800 Hz
lfo -> filt.cutoff : 400        # plus 400 Hz times the LFO
env -> filt.cutoff : 1200       # plus 1200 Hz times the envelope
```

The base is the knob, and cables turn it. One consequence trips people up:
to control an input entirely from a cable, zero its base first
(`vca { gain: 0 }` and then `env -> amp.cv`). Otherwise the default sums in
underneath. [Patch craft](patch-craft.md#input-bases-sum--zero-them-first)
covers it.

## Small modules, composed with cables

Hardware multi-function modules exist because panel space is expensive. In
text, a cable is one line. So modules are small and single-purpose, and a
flanger is a `delay` with an `lfo` on its time, not a module. Utilities
(`math`, `xfade`, `sh`, `logic`, `func`) outnumber sound sources, as they do in
every mature modular system.

When the same few modules keep appearing together, the answer is a
[subpatch](../reference/patch-syntax.md#subpatches), not a bigger module:
`lib/synth-voice.sub` is fourteen modules behind one interface, and its insides
stay addressable.

## Hot-reload is the instrument

Saving a patch while it plays changes the sound without stopping it, and the
engine works hard to make that feel like turning a knob:

- A value change glides to the new value.
- A structural change builds a new graph off the audio thread, carries over
  the state of every module whose name and type survive (filter memory,
  envelope stage, sequencer position), and crossfades over 50 ms.
- A typo never stops the sound. The error is reported with `file:line:col`,
  and the last good graph keeps playing.

Renaming a module is how you deliberately reset it.

## The audio thread never waits

`Module::process()` never allocates, locks, or does I/O, and neither does
anything else on the audio thread. Patches are parsed, expanded and compiled
on the main thread. The only bridges are a lock-free single-producer
single-consumer queue, ring buffers, and swapping the graph pointer. The old
graph is freed off the audio thread. This is what lets `play` run at small
buffer sizes without dropouts. See [How a patch becomes sound](architecture.md).

## Few dependencies

The engine depends on PipeWire (live play only; a render-only build does
without it), doctest (tests only), and the header-only CLAP ABI. Everything else, from the filters to the loudness meter to the WAV
writer, is in the tree. Adding a dependency is a design decision, not a
convenience. Borrowed algorithms are recorded with their source and license in
[`docs/attribution.md`](../attribution.md).

## Plugins both ways: why CLAP

CLAP is a plain C ABI in MIT-licensed headers, so both directions are a few
source files with no SDK to vendor. VST3's SDK is a large C++ framework and
would be a fourth dependency; VST2 cannot be licensed. Loading stays headless
on purpose: plugin GUIs would bring back GUI work, and opaque plugin state
would break "the patch is the source of truth". A hosted plugin is the one
place the real-time rule can bend, because its `process()` is not ratsnest's
code. See [CLAP reference](../reference/clap.md).

## Grammar frozen, vocabulary growing

The patch language has two statements, declarations and cables, and has not
needed a third. New capability arrives as modules and configs, not syntax.
That lesson comes from the closest prior art, a hardware module programmed in
a text language that went through seven firmware generations with no syntax
changes ([notes](../research/2026-07-10-droid-prior-art.md)). There are no inline expressions. A
cable's depth is the only arithmetic, and `math` does the rest. Voice groups
and subpatches are compile-time expansions over dotted names, not new runtime
machinery.

## A complexity budget

The goal is a reliable, straightforward, flexible engine. Two ceilings in
`docs/complexity.json` keep it that way, and CI fails past either:

- `core`: decisions in the language, the graph, the engine and the tracker's
  reader (`tools/complexity.py`).
- `surface`: modules, inputs and configs, which is what a patch author has to
  learn (`tests/test_surface.cpp`).

Sounds and tools are counted but not limited: a new instrument costs its own
file and a little surface. There is no automatic way to raise a ceiling. A
feature has to earn its complexity, or replace something.

The tracker's notation is frozen for the same reason. It grew faster than
anything else, mostly from friction met while writing test songs. New notation
lands only with a shipped song that needs it.

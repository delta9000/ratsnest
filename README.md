# ratsnest

**A language that compiles to music.**

[Open the browser compiler](https://delta9000.github.io/ratsnest/) · [Build it locally](web/README.md)

Write the instrument, the score and the mix in plain text. In
[The Other Staircase](patches/other-staircase.patch), one strike stays
tuned to 55 Hz. As the pulses multiply, the lowest surviving harmonic
climbs. The same operation shapes the rhythm, the sound and the arc of
the piece.

Compile to a stereo WAV in the browser or with the C++20 engine on Linux.
With PipeWire you can also play live and edit the patch as it runs.

```text
osc1 = vco { freq: 110hz, wave: saw }
osc2 = vco { freq: 110.7hz, wave: saw }
vib  = lfo { freq: 0.3hz }
amp  = vca { gain: 0.4 }

vib  -> osc1.v_oct : 0.02
osc1 -> amp.in : 0.5
osc2 -> amp.in : 0.5
amp  -> out.in
```

Songs are written as plain-text tracker files (`.trk`) that drive the patch.
It also plays from a MIDI keyboard, loads CLAP plugins headless, runs your
patches inside a DAW as CLAP plugins, and converts DX7 SysEx banks into
readable voices.

## Quickstart

You need Linux with PipeWire 1.6 or newer (`libpipewire-0.3` dev headers, via
`pkg-config`; Ubuntu 26.04 ships it, 24.04's 1.0 is too old), a C++20
compiler, and [mise](https://mise.jdx.dev/), which manages `cmake`/`ninja`
and wraps the commands below.

```sh
git clone https://github.com/delta9000/ratsnest.git
cd ratsnest
mise run build

mise run check  -- patches/first.patch                       # validate
mise run render -- patches/first.patch -d 10s -o take.wav --stats   # offline WAV + levels
mise run play   -- patches/first.patch                       # live; edit and save to hear changes
```

No PipeWire, or no audio at all (a server, a container, CI)? Build without it:

```sh
cmake --preset render-only && cmake --build build-render
./build-render/ratsnest render patches/first.patch -d 10s -o take.wav
```

That binary has `check`, `render` and `describe` but no `play`, MIDI input
or `extin` capture, and needs neither the PipeWire headers nor `pkg-config`.

### Three patches to start with

- [First light](patches/first.patch) shows the wiring. Change the second oscillator frequency and listen to the beating between the two saws.
- [Keepsake](patches/keepsake.patch) turns generated notes into a remembered phrase. During playback, edit `form.request` to hear the arrangement change at the next bar.
- [Infinidub](patches/infinidub/infinidub.patch) is dub techno that never ends or repeats. `mise run infinidub` starts a new set each time and prints its seed, so you can play a good one again.
- [Roll Call](patches/tracker/rollcall.patch) plays a [tracker score](patches/tracker/rollcall.trk). Change a snare ratchet in the score and save it while the patch plays.

## Documentation

[Your first tracker song](docs/first-tracker-song.md) takes two notes from a score to a WAV and explains how to trace a silent voice.

Everything is in [`docs/`](docs/README.md), arranged by what you need:

- **Tutorials**, to learn by doing:
  [your first sound](docs/tutorials/01-first-sound.md),
  [a sequenced voice](docs/tutorials/02-a-sequenced-voice.md),
  [a song with the tracker](docs/tutorials/03-a-song-with-the-tracker.md),
  [a patch that plays itself](docs/tutorials/04-a-patch-that-plays-itself.md).
- **How-to guides**, for a specific job: rendering and measuring, playing
  live, MIDI keyboards, arranging and mixing a song, performing in scenes,
  subpatches, debugging, CLAP plugins both ways, DX7
  banks, recipes, adding a module.
- **Reference**: [patch syntax](docs/reference/patch-syntax.md),
  [modules](docs/reference/modules.md),
  [tracker format](docs/reference/tracker-format.md),
  [subpatch library](docs/reference/subpatch-library.md),
  [command line](docs/reference/cli.md), [CLAP](docs/reference/clap.md).
- **Explanation**: [the design rules and why](docs/explanation/design.md),
  [how a patch becomes sound](docs/explanation/architecture.md),
  [sound quality](docs/explanation/audio-quality.md),
  [the tracker](docs/explanation/tracker.md),
  [patch craft](docs/explanation/patch-craft.md).

`patches/` has dozens of complete patches, from a single detuned-saw drone to
full albums; `patches/etudes/` has small ones that each make one idea clear.

## Development

```sh
mise tasks           # every task
mise run test        # build + the full ctest suite
mise run test-san    # the same under ASan+UBSan
mise run ci          # warnings-as-errors build + tests + sanitized tests
```

The design rules, the real-time rules `Module::process()` must follow, and
commit conventions are in `CLAUDE.md`. The contributor checklist is
[Add a module or change the engine](docs/how-to/add-a-module.md).

## Attribution

This project synthesizes ideas and, in places, adapted code from other
open-source and academic DSP work. Every borrowed algorithm is recorded in
`docs/attribution.md` with its source and license, and required notices are
preserved in `THIRD_PARTY_NOTICES.md`.

## License

MIT — see `LICENSE`.

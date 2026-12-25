# ratsnest

**A language that compiles to music.**

[Hear it in your browser](https://delta9000.github.io/ratsnest/) · [Install it](#quickstart) · [Read the docs](docs/README.md)

ratsnest is a software modular synthesizer. You write the instrument, the
score and the mix in plain text, and it renders them. In
[The Other Staircase](patches/other-staircase.patch), one strike stays
tuned to 55 Hz. As the pulses multiply, the lowest surviving harmonic
climbs. The same operation shapes the rhythm, the sound and the arc of
the piece.

The browser version compiles five example pieces, which you can edit, to
WAV with nothing to install. On Linux the C++20 engine renders any patch,
and with PipeWire it plays live while you edit.

This is [First light](patches/first.patch), two detuned saws with a slow
vibrato:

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

Songs are written as plain-text [tracker files](docs/reference/tracker-format.md)
(`.trk`) that drive the patch. The [modules](docs/reference/modules.md) run from
oscillators, filters and envelopes to a piano, a guitar, an
[amp kit](docs/how-to/recipes.md#build-a-guitar-amp) and
[3D placement](docs/how-to/place-sounds-around-you.md) for headphones or
speakers. ratsnest also plays from a MIDI keyboard, loads CLAP plugins
headless, runs your patches inside a DAW as CLAP plugins, and converts DX7
SysEx banks into readable voices.

## Quickstart

You need Linux with PipeWire 1.6 or newer (`libpipewire-0.3` dev headers, via
`pkg-config`; Ubuntu 26.04 ships it, 24.04's 1.0 is too old), a C++20
compiler, and [mise](https://mise.jdx.dev/), which manages `cmake`/`ninja`
and wraps the commands below. On Ubuntu 26.04, everything but mise is
`sudo apt install git g++ pkg-config libpipewire-0.3-dev`. The first build
downloads two small dependencies, so it needs a network connection.

```sh
git clone https://github.com/delta9000/ratsnest.git
cd ratsnest
mise run build

mise run check  -- patches/first.patch                       # validate
mise run render -- patches/first.patch -d 10s -o take.wav --stats   # offline WAV + levels
mise run play   -- patches/first.patch                       # live; edit and save to hear changes; Ctrl-C stops
```

No PipeWire, or no audio at all (a server, a container, CI)? Build without it.
This needs only a C++20 compiler, CMake 3.25 or newer and Ninja:

```sh
cmake --preset render-only && cmake --build build-render
./build-render/ratsnest render patches/first.patch -d 10s -o take.wav
```

That binary has every command except `play`, and no live MIDI or `extin`
capture. `render --midi` still plays a MIDI file.

### Three patches to start with

- [First light](patches/first.patch) shows the wiring. Change the second oscillator frequency and listen to the beating between the two saws.
- [Keepsake](patches/keepsake.patch) turns generated notes into a remembered phrase. During playback, edit `form.request` to hear the arrangement change at the next bar.
- [Infinidub](patches/infinidub/infinidub.patch) is dub techno that never ends or repeats. `mise run infinidub` starts a new set each time and prints its seed, so you can play a good one again.
- [Roll Call](patches/tracker/rollcall.patch) plays a [tracker score](patches/tracker/rollcall.trk). Change a snare ratchet in the score and save it while the patch plays.

## Documentation

Everything is in [`docs/`](docs/README.md), arranged by what you need:

- **Tutorials**, to learn by doing:
  [your first sound](docs/tutorials/01-first-sound.md),
  [a sequenced voice](docs/tutorials/02-a-sequenced-voice.md),
  [a song with the tracker](docs/tutorials/03-a-song-with-the-tracker.md),
  [a patch that plays itself](docs/tutorials/04-a-patch-that-plays-itself.md).
  For the smallest possible score, two notes in one bar, see
  [your first tracker song](docs/first-tracker-song.md).
- **How-to guides**, for a specific job: rendering and measuring, playing
  live, MIDI keyboards, arranging and mixing a song, placing sounds in 3D,
  performing in scenes, subpatches, debugging, CLAP plugins both ways, DX7
  banks, recipes, adding a module. The [docs map](docs/README.md#how-to-guides)
  links each one.
- **Reference**: [patch syntax](docs/reference/patch-syntax.md),
  [modules](docs/reference/modules.md),
  [tracker format](docs/reference/tracker-format.md),
  [subpatch library](docs/reference/subpatch-library.md),
  [command line](docs/reference/cli.md), [CLAP](docs/reference/clap.md).
- **Explanation**: [the design rules and why](docs/explanation/design.md),
  [how a patch becomes sound](docs/explanation/architecture.md),
  [sound quality](docs/explanation/audio-quality.md),
  [spatial sound](docs/explanation/spatial.md),
  [the tracker](docs/explanation/tracker.md),
  [patch craft](docs/explanation/patch-craft.md).

`patches/` has over a hundred patches, from a single detuned-saw drone to
full albums such as [The Echo Arrives First](patches/echo-first/README.md) and
[skylight](patches/skylight/README.md). `patches/etudes/` has small ones that
each make one idea clear.

## Development

```sh
mise tasks           # every task
mise run test        # build + the full ctest suite
mise run test-san    # the same under ASan+UBSan
mise run ci          # warnings-as-errors, sanitized and render-only builds, each with tests
```

The design rules, the real-time rules `Module::process()` must follow, and
commit conventions are in [`CLAUDE.md`](CLAUDE.md). The contributor checklist is
[Add a module or change the engine](docs/how-to/add-a-module.md).

## Attribution

This project synthesizes ideas and, in places, adapted code from other
open-source and academic DSP work. Every borrowed algorithm is recorded in
[`docs/attribution.md`](docs/attribution.md) with its source and license, and
required notices are preserved in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

## License

MIT; see [`LICENSE`](LICENSE).

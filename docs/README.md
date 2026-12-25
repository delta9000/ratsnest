# ratsnest documentation

The docs are arranged by what you need right now, following
[Diátaxis](https://diataxis.fr/): **tutorials** to learn by doing,
**how-to guides** for a specific job, **reference** to look something up,
and **explanation** to understand why.

## Tutorials

Start here if you are new. Each one builds on the last, and each ends with a
working patch that matches a file in `patches/tutorial/`.

1. [Your first sound](tutorials/01-first-sound.md): build, write a drone,
   render it, change it while it plays.
2. [A sequenced voice](tutorials/02-a-sequenced-voice.md): clock, sequencer,
   envelope, filter, a hi-hat from noise.
3. [A song with the tracker](tutorials/03-a-song-with-the-tracker.md):
   chords, a bassline that follows them, drums, sections, mastering.
4. [A patch that plays itself](tutorials/04-a-patch-that-plays-itself.md):
   mutating melodies, chance, seeds, slow drift.

Only want to see how a score drives a patch?
[Your first tracker song](first-tracker-song.md) is two notes in one bar,
rendered and measured, without the other tutorials.

## How-to guides

- [Render and measure a patch](how-to/render-and-measure.md): takes, whole
  songs, seamless loops, stats, taps, MIDI files, other sample rates.
- [Play a patch live and edit it while it runs](how-to/play-live.md):
  hot-reload, watching values, outside audio, recording a take.
- [Play from a MIDI keyboard](how-to/play-a-midi-keyboard.md): mono and
  polyphonic synths, controllers, rendering a performance.
- [Arrange and mix a song](how-to/arrange-and-mix-a-song.md): a form
  tracker for section levels, channel strips, kick ducking, sends, a keyed
  master.
- [Place sounds around you](how-to/place-sounds-around-you.md): 3D sound on
  headphones, close to the ear, a whole mix on a stage, your own ears, any
  set of speakers.
- [Perform a piece in scenes](how-to/perform-with-scenes.md): sections you
  jump between live, on the bar.
- [Write a subpatch](how-to/write-a-subpatch.md): turn a voice into a
  reusable `.sub` file.
- [Debug a patch that is silent, clipping or wrong](how-to/debug-a-patch.md).
- [Load a CLAP plugin into a patch](how-to/host-clap-plugins.md): Surge XT and
  others, headless.
- [Play a patch inside a DAW](how-to/use-ratsnest-in-a-daw.md): `ratsnest.clap`.
- [Play your own DX7 voices](how-to/import-dx7-voices.md): convert `.syx`
  banks.
- [Recipes](how-to/recipes.md): flanger, sidechain ducking, multiband
  compression, sympathetic strings, guitar pedals, song buses and more.
- [Build or serve the browser compiler](../web/README.md): the WebAssembly
  version at [delta9000.github.io/ratsnest](https://delta9000.github.io/ratsnest/).
- [Add a module or change the engine](how-to/add-a-module.md): the
  contributor checklist.

## Reference

- [Patch syntax](reference/patch-syntax.md): signal conventions, statements,
  units, note names, voice groups, subpatches.
- [Modules](reference/modules.md): every module's ports, configs and
  behavior.
- [Tracker file format](reference/tracker-format.md): the `.trk` song format,
  with a [cheat sheet](reference/tracker-format.md#cheat-sheet).
- [Subpatch library](reference/subpatch-library.md): the voices and buses in
  `patches/lib/`.
- [Command line](reference/cli.md): `check`, `render`, `play`, `describe`,
  `plugins`, environment variables, `mise` tasks.
- [CLAP reference](reference/clap.md): the `plugin` module and
  `ratsnest.clap`.
- [DX7 SysEx mapping](reference/dx7-syx.md): how `tools/syx2patch.py` maps
  voice data, and how faithful it is.
- [Attribution](attribution.md): where every borrowed algorithm comes from.

## Explanation

- [Why ratsnest is shaped this way](explanation/design.md): the design rules
  and what they cost.
- [How a patch becomes sound](explanation/architecture.md): parsing,
  expansion, the graph, hot-reload, the audio thread.
- [Sound quality](explanation/audio-quality.md): headroom, true peak,
  aliasing, sample-rate independence, the render baseline.
- [Spatial sound](explanation/spatial.md): how a direction and a distance
  become two ear signals, and what the model leaves out.
- [The tracker](explanation/tracker.md): why songs live in a `.trk` file.
- [Patch craft](explanation/patch-craft.md): hard-won lessons about patches
  that measure well and sound wrong.

## Design records

History, kept as written. They explain past decisions but may describe
paths and behavior that have since changed; the pages above are current.

- `superpowers/specs/`: design specs. The main one is
  [`2026-07-10-ratsnest-design.md`](superpowers/specs/2026-07-10-ratsnest-design.md).
- `superpowers/plans/` and `plans/`: implementation plans, with their
  checkbox status.
- `research/`: background research ([index](research/README.md)).
- `complexity.json`: the ceilings on engine core and authoring surface.

## For agents

`.claude/skills/` holds a skill library for writing patches
(`ratsnest-patching` is the entry point). The skills cite the reference and
explanation pages above rather than repeating them.

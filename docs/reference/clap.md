# CLAP reference

ratsnest speaks CLAP in both directions: the `plugin` module hosts
third-party plugins inside a patch, and `ratsnest.clap` hosts patches inside a
DAW. Task guides: [Load a CLAP plugin into a patch](../how-to/host-clap-plugins.md)
and [Play a patch inside a DAW](../how-to/use-ratsnest-in-a-daw.md). Why CLAP
and why headless: [Design](../explanation/design.md#plugins-both-ways-why-clap).

## `plugin` module (hosting)

Ports and configs: [`plugin`](modules.md#plugin).

**Search path.** `ratsnest plugins` scans `$CLAP_PATH`, `~/.clap`,
`/usr/lib/clap` and `/usr/local/lib/clap`. A `file:` is a bare name looked
up as `<name>.clap` on that path, or a path: anything with a `/`, starting
beside the patch (then in the working directory), or under `~/`.

**Param listing.** `ratsnest plugins <file> ["Name=value"...]` prints id,
quoted name, range, the value a fresh instance holds (with the plugin's own
text for it), and that value as a `p` base. Extra arguments are applied
first, as `set:` would.

**`set:`** entries apply in order, one flush each, and the param list is
re-read after each, so a param renamed by an earlier entry can be set by its
new name. Text the plugin does not understand may be accepted silently.

**Notes.** One note at a time from `gate`/`voct`/`vel`. A pitch change of a
semitone or more while the gate is high sends the new note before releasing
the old, which a mono or legato patch hears as a slur (a tracker `~`).

**Microtones and glides.** The note is `voct`'s nearest semitone. What is left
over (up to ±0.5 semitone) goes to that note as a CLAP tuning expression, on the
note-on's sample, and again while the gate is high whenever it has moved by
half a cent, at most once every 16 samples. A glide past the halfway point
starts the next semitone's note, tuned to where the glide is. A note in tune
sends no expression, except to undo one the note before it had. Only a plugin whose first
note input port lists the CLAP dialect is sent any; others play the nearest
semitone, and so does one that ignores the expression.

**Timing.** Plugins process blocks; the graph runs per sample. The module
collects 64 samples, runs the plugin once, and plays the result during the
next 64: audio, notes and params all come out 64 samples late (1.3 ms at
48 kHz), consistently, so a plugin in a feedback loop adds that delay to the
loop. Notes land on their sample inside the block. A param's first change in a
block lands on its sample too, ahead of a note on the same sample, so a
tracker row that sets a param and plays a note (a p-lock) gives that note the
new value. Further changes in the same block are sent once, at its end, so a
smooth modulation costs at most two events per param per block.

**Reloads.** Param edits glide as usual. A topology edit builds a new graph,
so the plugin starts fresh (and reloads, which for a big synth can take a
moment on the control thread; the old graph keeps playing meanwhile).

**What `set:` and `params:` cannot reach.** Routings, wavetable choices and
anything else a plugin keeps outside its params. There is no plugin state
file. `params:` drives the first eight names; any after that are ignored
without a warning.

**What the plugin is not told.** ratsnest passes it no tempo or play state, so
a tempo-synced LFO or delay inside the plugin does not follow the patch's
clock: set its time in Hz or seconds, or drive that param from the patch. Only
the plugin's main input and output are connected (a mono output plays on both
sides). Latency it reports is not compensated.

## Failure behavior

- A plugin that is missing, fails to load, has no param by a listed name, or
  cannot take a `set:` value prints a warning and runs silent. The patch still
  checks and plays, so a patch that names a plugin you have not installed is not an error.
- A plugin runs on ratsnest's audio thread, in-process. If its process()
  allocates or locks, that bends rule 3; if it crashes, it takes the session
  with it. ratsnest cannot prevent either without an out-of-process host.
- Libraries stay loaded until ratsnest exits; many plugins dislike unloading.


## Surge XT notes

Measured with Surge XT 1.3.4, the plugin the shipped albums use.

**Renders with Surge are not bit-identical.** Surge randomises oscillator
start phase and analog drift per note, so two renders of a patch differ
sample by sample (loudness agreed to 0.1 LU across three renders of
`patches/headless/window.patch`).

**Surge's velocity is flat above about 0.2.** Measured with Surge XT 1.3.4:
with `A Velocity > VCA Gain` at -48 dB a note gets about 8 dB louder from
`vel` 0.05 to 0.2 and no louder above that, and at the default 0 dB
velocity changes nothing. For accents, set `"A Velocity > VCA Gain=-48 dB"`
and scale the tracker's velocity into that range:
`vel: 0` in the `plugin` (its default of 0.8 would be added) and
`song.vel2 -> synth.vel : 0.2`. Twist's engines respond to velocity on
their own as well. Surge releases a note whose velocity is 0.

**Params can be bound by id.** Surge renames an oscillator's params when its
type or Twist engine changes, but their ids stay: `params: ["627352114"]` is
Osc 1's Twist engine whatever it is set to, so a tracker column can switch
engines per row (`patches/riffs/engine-room.patch`).

## ratsnest.clap

**Plugin folder.** `$RATSNEST_PLUGIN_DIR` if set, else
`$XDG_CONFIG_HOME/ratsnest/plugins`, else `~/.config/ratsnest/plugins`. Only
`*.patch` files at its top level are listed. Symlinks are followed to the real
file, so relative `.sub`, `.trk` and `.wav` paths resolve beside the real
file. Adding or renaming a patch needs a plugin rescan; editing one does
not, except to add or remove `extin`.
A plugin's id is `org.ratsnest.patch.<file name>`, so a DAW project loses its
plugin if you rename the patch it uses.
Plugins appear under vendor `ratsnest`. `mise run plugin-install` builds and
copies `ratsnest.clap` to `~/.clap/`. `-DRATSNEST_CLAP=OFF` skips building it.

### Plugin types and ports

| Patch | Plugin type | Ports |
|---|---|---|
| reads no `extin` | instrument, synthesizer | note in, stereo out |
| uses `extin` | audio effect | note in, stereo in, stereo out |

The type is read when the host scans. A patch that does not compile then is
listed as an instrument, and adding `extin` to a patch needs a rescan.

- **Notes and MIDI.** Host notes and raw MIDI (CC, pitch bend, aftertouch,
  sustain) reach every `midi` module, sample-accurately: an event at frame 100
  of a block changes the gate at frame 100. Velocity maps to MIDI velocity
  1..127. A wildcard note-off from the host is All Notes Off. Note
  expressions (tuning, pressure and the rest) are ignored. Patches written
  for a keyboard under `ratsnest play` work unchanged.
- **Audio in.** The stereo input is mixed to mono and fed to every `extin`,
  in the same block (no added latency), whatever the block size.
- **Audio out.** `out.l` / `out.r`, unclipped float, as `render` writes it.
  The DAW mixes in float; keep a limiter in the patch if it can run hot.
  The plugin is stereo: `out.ch3` and up are not played.
- **Sample rate.** The patch compiles at the host's rate on activation.


### Hot-reload and errors

The plugin asks the host for a 200 ms timer and polls the patch and every file
it pulled in, as `play` does, including files a failed save named. Param edits
glide; topology edits crossfade over 50 ms. A save that fails to parse or compile logs `file:line:col: error: ...`
through the host's log and keeps the last good graph playing (rule 6). A patch
that is broken when the project opens still loads, silent, and starts playing
on the first good save. Hosts without timer support load the patch once and
log that hot-reload is off.


### Limits

- **Parameters.** No host-automatable knobs; the patch has no "exposed
  param" concept yet. Automate by sending MIDI CC into a `midi` module.
- **Transport sync.** Only through `transport { follow: midi }`: the plugin
  turns the host's tempo, play state and position into MIDI clock for it. A
  `clock` module, or a transport without `follow`, free-runs.
- **VST3 / LV2.** CLAP only. On Linux, Bitwig Studio, REAPER and Qtractor
  load CLAP plugins. For a VST3-only host, the MIT-licensed
  [clap-wrapper](https://github.com/free-audio/clap-wrapper) can wrap it as a
  separate build step (not set up here).


## Tests

`tests/test_plugin.cpp` loads `tests/plugin/test_tone.cpp`, a tiny CLAP
plugin built beside the tests, through the `plugin` module: audio latency,
param drive by name and id, note timing from a gate, tuning between
semitones (and none for notes in tune), keyboard MIDI with
`midi: on`, and silence (not failure) for a missing plugin or param.

`clap_host_test` (ctest `clap_plugin`) is a minimal host: it dlopens the built
`ratsnest.clap`, scans a scratch folder, plays host notes and raw MIDI and
checks they land on their frame, feeds audio through an `extin` patch,
rewrites a patch to hot-reload it on the host timer, and checks a bad save
reports `line:col` while the last good graph keeps playing.

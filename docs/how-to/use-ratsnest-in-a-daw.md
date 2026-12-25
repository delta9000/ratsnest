# Play a patch inside a DAW

`ratsnest.clap` puts your patches inside a DAW (Bitwig Studio, REAPER,
Qtractor, or any CLAP host). Every `.patch` file in the plugin folder shows up
in the host's plugin list as its own plugin, named after the file. The patch
file stays the source of truth: the plugin saves no state of its own, and
saving the file hot-reloads it inside the host, exactly like `ratsnest play`.

## Install the plugin and list a patch

```sh
mise run plugin-install                  # builds, copies ratsnest.clap to ~/.clap/
mkdir -p ~/.config/ratsnest/plugins
ln -s "$PWD/patches/keys-poly.patch" ~/.config/ratsnest/plugins/
```

Then rescan plugins in the host. `keys-poly` appears under vendor
`ratsnest`. Symlinks are followed to the real file, so a patch's relative
`.sub`, `.trk` and `.wav` paths resolve against the checkout, and editing the
file in the repo reloads it in the DAW.

The folder is `$RATSNEST_PLUGIN_DIR` if set, else
`$XDG_CONFIG_HOME/ratsnest/plugins`, else `~/.config/ratsnest/plugins`. Only
`*.patch` files at its top level are listed. Adding or renaming a patch needs
a plugin rescan; editing one does not, unless it adds or removes `extin`
(next section).

## Choose instrument or effect

A patch that reads no `extin` loads as an instrument; one that uses `extin`
loads as an audio effect, with the track's audio, mixed to mono, arriving on
`extin`. The host learns which it is when it scans, so rescan after adding the
first `extin` or removing the last. Host notes and MIDI reach every `midi`
module, so a patch written for a keyboard under `ratsnest play` works
unchanged. The full table of plugin types and ports is in [CLAP
reference](../reference/clap.md#ratsnestclap).

## Play in time with the project

Clock the patch from a `transport` that follows the host:

```text
t = transport { follow: midi, division: 4 }
song = tracker { file: "song.trk" }
t.clock -> song.clock
t.restart -> song.reset
```

The plugin turns the host's tempo, play and stop, and song position into MIDI
clock for every `transport { follow: midi }`. Beats land on the project's
beats, tempo changes follow, and pressing play from the start rewinds the
song through `restart`. Starting playback mid-song moves the transport's bars
and beats to the host's position, but a `tracker` keeps its own place in the
song; start from the top to line a tracker song up with the project. Echo
times can follow too, through a [`tempo`](../reference/modules.md#tempo)
module whose own `bpm` is 0, since cables add to it:

```text
dotted = tempo { bpm: 0, beats: .75 }
t.bpm -> dotted.bpm
dotted.seconds -> echo.time      # and time: 0 in the `delay`
```

## Edit while the project plays

Save the `.patch` (or any `.sub` or `.trk` it uses) and the plugin picks it up
within about 200 ms. A broken save is reported in the host's log as
`file:line:col` and the last good graph keeps playing. A host without timer
support never reloads, and the plugin says so in that log.

Keep a `limiter` at the end of the patch if it can run hot: the plugin
outputs unclipped float.

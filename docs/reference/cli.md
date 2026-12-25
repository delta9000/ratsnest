# Command line

The `ratsnest` binary (built to `build/ratsnest`) and the `mise` tasks that
wrap it. `ratsnest` with no arguments prints this summary with every
default, and `ratsnest <command> --help` (or `-h`) prints one command's part.
Exit status is 0 on success, 1 on a patch or file error, and 2 on a
usage error. The patch comes first, before any option.

```text
ratsnest check    <patch> [--notes]
ratsnest check    <song.trk> [--notes]
ratsnest render   <patch> [options]
ratsnest play     <patch> [options]
ratsnest describe [module_type] [--doc]
ratsnest plugins  [file ["Name=value"...]]
```

**Durations** (`-d`, `--tail`, `--start`, `--stats`) take `90`, `90s`, `500ms` or
`2m`. `<patch>` may be a `.patch` or a `.sub`; a `.sub` plays as an
instance with default params, and its `demo.*` section runs
([Subpatches](patch-syntax.md#subpatches)).

## `check`

```sh
ratsnest check patches/first.patch
```

Parses, expands subpatches and voice groups, and type-checks the patch
without running it. Errors print as `file:line:col: error: ...`; a
misspelled module, port, parameter, enum value or subpatch port comes with
its closest valid name. A slip in the text is one report for its line, so fix
it and check again. A mistake in a `.trk` file reports against that file.
Warns (without failing) when nothing is cabled into `out` (not for a file
that declares `output`s), when a cable only
adds to an input already resting at its maximum (`vel` on `fm`, `alloc` and
`chord`; `mix` on the dynamics modules: write `vel: 0`), about patterns
never played or notes left ringing in a tracker song
([Warnings](tracker-format.md#warnings)), and about these slips in the patch's
own lines: an audio module or sub that nothing reads, an effect with nothing
cabled in and no settings, a `sampler`, `tracker` or `plugin` with no `file:`,
the same cable written twice, and `steps` or `values` in the wrong kind of note
(`C4`, in Hz, where `v_oct` wants `C4v`). `render` and `play` print the same
warnings. Exits 1 on any
error. A clean check establishes that the patch is valid, not that it sounds
right.

After `ok` comes a line for each `tracker` in the patch, with its song's
length (`m:ss.mmm`) and rows:

```text
ok
song: 3:42.500, 512 rows
drums.song: loops 0:12.000..3:40.000, 448 rows
```

A `.trk` has no tempo, so the length is measured: the part of the patch that
clocks the trackers is run offline, with its swing, tempo columns and resets,
up to the sample where the tracker's `end` rises. A looping song shows where
it first enters its loop and where it first wraps. A song has no length, and
says why, when it sees no row for two minutes (no clock, or a MIDI one) or is
still playing after half an hour. Measuring costs about 0.2 s per minute of song.

`ratsnest check song.patch --notes` lists every note too, as below, each line
beginning with the time its row starts (`0:07.500`), or `-:--.---` for a row
the clock never reached. A late note (`@D`) shows the time of its row.

```sh
ratsnest check song.trk            # length, steps, and each track's notes
ratsnest check song.trk --notes    # every note and value change, as the synth plays them
```

A tracker song can be checked on its own. It prints the song's length in rows
and steps, and per track the number of notes, the range and the longest note
with where it starts (`x..x` is a track of hits with no pitch). `--notes`
lists the notes as the synth will play them, after every copy, transposition
and overlay, in the song's own notation:

```text
harm         Eb3?.5     vel .8     cva G3     4 row(s)  row 0 (step 0, verse: a row 0)
knob         .          cva 0>1 (6 rows) cvd 7       row 0 (step 0, verse: a row 0)
harm         .          vel .3      row 2 (step 0, verse: a row 2)
kick         x*3@.25    7.5 row(s) row 8 (step 1, a row 0)
```

- A note has its suffixes: chance `?P`, delay `@D`, ratchet `*N`. `~D4` is a
  slur, `x` a hit on a track that has had no pitch yet, `A3+14c` a pitch 14
  cents above A3. `@-.25` is early, and a track's `late` counts. The later
  notes of `C4,D4,E4` have lines of their own, on the row and `@D` they land.
- After it come the values it starts with, of the fields the song has written
  on that track so far, then how many rows it sounds, parts of a row included.
- `.` marks a line with no new note: values that change under a held note, or
  on a track without notes. `cva 0>1 (6 rows)` is a ramp, or any run of two
  or more equal steps, printed once where it starts.
- A value written as a note name prints as one, a number as a number.
- The place is the song row, the step (from 0), the section the step names, if
  any, and the row in the step's first pattern.

Pitches keep the accidental they were written with. One that was moved (`^N`,
`^Nd`, `inv`, `rekey`, a chord tone with an offset) is spelled in the `key` its
pattern was written in, moved by the same `^N`; with no `key`, it keeps the
accidental it was written with, or takes the one the song writes more often. A
plain chord tone is spelled as its source is.

## `render`

```sh
ratsnest render patches/first.patch -d 10s -o take.wav --stats
```

Offline render to a WAV, stereo unless the patch
cables [more channels](#more-than-two-channels). No audio device needed. Rendering is
deterministic: the same patch, options and seeds give the same bytes
(plugins hosted through `plugin` may not).

| Option | Default | Meaning |
|---|---|---|
| `-d <dur>` | `10s` | Length of the take, up to what a 4 GB WAV holds at 32 bits (about 3 hours of stereo at 48 kHz). |
| `-d song` | | Until every tracker song in the patch has ended, or, if it loops, first wrapped: the take stops on the sample before the last `end` rises. An error if no tracker has a length. |
| `-d loop` | | One pass of the tracker's loop, to repeat seamlessly. |
| `--tail <dur>` | `0` | Render this much more after `-d`, for the last releases and reverb. The default adds nothing, so `-d song` is exactly the song and a looping one does not run into its second pass. |
| `--start <dur>` | `0` | Begin the take this far in. The patch still runs from zero (a stateful graph has no seek) and the skipped samples are discarded, so it costs the same time as rendering the whole span. Stats report absolute piece time. |
| `-o <file.wav>` | `out.wav` | Output path; an existing file is replaced. Always a WAV, whatever the extension. A `.patch`, `.sub` or `.trk`, the patch itself and the `--midi` file are refused. |
| `--rate <hz>` | `48000` | Sample rate, 8000 to 384000. Modules sound the same at any rate ([Signal conventions](patch-syntax.md#signal-conventions)). |
| `--bits 16\|24\|32` | `32` | `32` is float and keeps headroom above 0 dBFS. `16`/`24` write integer PCM with TPDF dither from a fixed seed, so a take's bytes repeat, and stop at 0 dBFS: a take or tap that peaks past it is clipped, with a warning. |
| `--stats [<dur>]` | window `10s` | Print peak (dBFS), true peak (dBTP), integrated loudness (LUFS, ITU-R BS.1770-4 gating), loudness range (LU, EBU Tech 3342), RMS, DC and brightness (Hz), then a timeline of RMS, peak, LUFS and brightness per window. |
| `--tap 'NAME=node->node'` | | The same, for what the patch's own cables carry from one node to another, after their gains. Either side may be left out: `--tap 'verb=->rev'` is all that enters `rev`. |
| `--tap NAME[=node[.port]]` | | Also write `<out-stem>.NAME.wav` from that endpoint and print its own stats table. Repeatable. `NAME` alone taps the node of that name. |
| `--values NAME[=...]` | | A `--tap` (either form) whose table shows values instead of levels, for a control signal. |
| `--seed <N>\|random` | seeds as written | Another take of a patch with chance in it: every `seed` in the patch (written or default) moves to a new value worked out from it and `N`, 1 to 9999. The same `N` gives the same take. `random` picks one and prints it, so you can have it again. Modules that share a seed go on sharing one, and a `piano` or `guitar` stays the same instrument. |
| `--midi <file.mid>` | | Play a Standard MIDI File (format 0 or 1, any tempo map) into every `midi` module, each event on its own sample. Without it, `midi` modules output their defaults offline. |

**`-d loop`** writes the second pass, from the first wrap to the next, so the
tails of the pass before are already in it and the file's end runs into its own
start. The length is a whole number of samples at any `--rate`. It repeats
exactly when the rest of the patch does: a free-running `lfo`, noise or a
`x?` chance differs from pass to pass and leaves a seam. With several looping trackers
it takes the longest loop and warns about each one that does not fit a whole
number of times into it. It is an error when nothing loops (`|:` in the
[order](tracker-format.md)), and with `--start` or `--tail`. With `-d song`,
`--start` skips into the song and the take still stops at its end. `--midi`
counts towards both: a song clocked from the file has a length.

```sh
ratsnest render song.patch -d song --tail 4s -o song.wav
ratsnest render groove.patch -d loop --rate 44100 --bits 24 -o groove.wav
```

A tap reads the endpoint itself, before any cable gain, and does not change
the mix. It is stereo when the endpoint has `l`/`r` or `out_l`/`out_r`. It
may name anything a cable source can: a sub's output, a voice member (the sum
of its voices), a default port. Names reach into subs at any depth: `--tap g=band.gl_s`,
`--tap 'k=band.kick_s->band.bus'`, with sub params and cable depths applied.
Each `NAME` must be distinct, non-empty, and free of `/`, `\`
and `..`:

```sh
ratsnest render x.patch -o take.wav --stats 8s --tap kick --tap pad=pad_s
# writes take.wav, take.kick.wav and take.pad.wav
```

An arrow taps cables instead, so it hears a part at the level it has in the
mix. Constants cabled in are left out. With two or more audio taps a last table puts the loudness of each beside the
mix's, a line per window:

```sh
ratsnest render x.patch -o take.wav --stats 8s --tap 'kick=kick_s->bus' --tap 'pad=pad_s->bus'
```

A tap of a control signal prints the values it takes, over the take and per
window, and has no column in the loudness table:

```text
tap cut = song.cva3 (mono, values) -> take.cut.wav
min    0.1000   max    0.8000   mean    0.4500
    0.0s  start    0.1000  end    0.4500  min    0.1000  max    0.4500  mean    0.2750
    8.0s  start    0.4500  end    0.8000  min    0.4500  max    0.8000  mean    0.6250
```

`--tap` does this by itself when everything it reads comes from a module that
only makes controls: `adsr`, `alloc`, `bern`, `chord`, `clock`, `div`,
`euclid`, `follow`, `func`, `lfo`, `logic`, `midi`, `phrase`, `quant`,
`random`, `scene`, `stepseq`, `tempo`, `tracker`, `transport`, `turing`. For
a control that has passed through anything else (a `vca`, a `math`), ask with
`--values`.

`ratsnest render patches/first.patch -d 4s -o f.wav --stats 2s` prints:

```text
rendered 4.0s -> f.wav
peak   -6.7 dBFS   true peak   -6.2 dBTP   rms  -15.8 dBFS   dc -0.00018
loudness  -13.8 LUFS integrated   range  0.8 LU   brightness  1096 Hz
    0.0s  rms  -15.6  peak   -6.7  lufs  -13.7  bright  1070  |##############------|
    2.0s  rms  -16.1  peak   -7.3  lufs  -14.1  bright  1124  |##############------|
```

Brightness is the frequency of the sine whose sample-to-sample difference is
as strong beside its level: a sine reads its own frequency, white noise a
quarter of the sample rate, and closing a filter lowers it. It leans towards
the highs, so compare windows or takes at one sample rate rather than reading
it as a pitch.

If the mix passes +40 dBFS, `render` warns on stderr, with or without
`--stats`, and says where it came from. The take is still written and the
exit code is still 0:

```text
x.patch: warning: the mix runs away: past +40 dBFS at 0.002 s; the loop v -> v has gain above 1 and nothing to limit it
```

Float output is never clipped. Put a `clipper` or `limiter` in the patch
when peak control is part of the sound.

### More than two channels

A patch that cables `out.ch3` or higher has as many channels as the highest
one cabled, up to 16. `render` writes them all to one WAV, and `--stats` measures
them together: the peak is the loudest channel's, and loudness adds every channel at
equal weight. `play` opens that many outputs, shows a dB figure for each,
and reopens the device when a save changes the number.

Two, four, six and eight channels are labelled for the usual layouts, in WAV order.
Any other number is numbered, not named, and PipeWire is told not to mix it
down.

| Channels | `ch1`.. in order |
|---|---|
| 2 | front left, front right |
| 4 | front left, front right, rear left, rear right |
| 6 | front left, front right, centre, LFE, rear left, rear right |
| 8 | front left, front right, centre, LFE, rear left, rear right, side left, side right |

## `play`

```sh
ratsnest play patches/first.patch --latency 256/48000
```

Live output through PipeWire, with hot-reload. A build without PipeWire (the
`render-only` preset) has no `play`: it prints an error and exits 2.

| Option | Default | Meaning |
|---|---|---|
| `--latency <N/RATE>` | PipeWire's choice | Requested buffer as frames/rate, e.g. `256/48000`. |
| `--rate <hz>` | `48000` | Graph sample rate, 8000 to 384000. A warning prints if the device runs at another rate. |
| `--seed <N>\|random` | seeds as written | Another take of a patch with chance in it, as in [`render`](#render). `random` prints the number it picked. Hot-reload keeps it. |
| `--watch <mod[.port]>` | | Show that signal's current value in the status line. Names a module: a voice member needs its number (`'harp.osc#0'`), and a sub's own ports have no name here, so watch the module behind one (`k.kosc`). |

The status line shows a peak meter per side (a dB figure per channel past two), the xrun count, and the
watched value. `play` also opens a PipeWire MIDI input port
(`ratsnest-midi`) that feeds every `midi` module, and an audio capture
stream (`ratsnest-capture`) that feeds every `extin`. If either cannot be
opened, a warning prints and playback continues without it. If PipeWire
restarts, all three reconnect; cables you patched to them by hand need
linking again. The device
boundary clamps output to ±1; nothing inside the graph does.

**Hot-reload.** `play` watches the patch and every file it pulled in
(every `.sub` and `.trk`). On save:

- An edit that only changes values glides the changed inputs to their new
  bases. Inputs whose `glide` is false in `describe` (such as
  `tracker.clock`, `scene.request`, `bern.reset`) jump instead.
- Any other edit (modules or cables added, removed or retyped, a config or a
  cable depth changed) compiles
  a new graph and crossfades to it over 50 ms. Modules whose name and type
  are unchanged carry their state across (filter memory, envelope phase,
  sequencer and tracker position).
- A patch that fails to parse or compile prints `file:line:col` errors and
  the previous graph keeps playing (design rule 6). The files that edit
  names are watched too, so fixing the mistake in a `.sub` or `.trk` reloads.
- A folder that is deleted or replaced (a git checkout) is watched again when
  its path comes back, and its files reload.

Ctrl-C quits. `kill` and logging out end the session the same way, so `rec`
takes are written.

## `describe`

```sh
ratsnest describe          # every module, one JSON object per line in an array
ratsnest describe fm       # one module
ratsnest describe fm --doc # its section of the module reference
```

`--doc` prints what each port means, with ranges and defaults, as text: read
it instead of the whole of [Modules](modules.md) when you know which module you
want. It is built into the binary, so rebuild after editing the page.

JSON for each built-in module: `type`, `inputs` (each with `name`, `base`
default, and `glide`), `configs` (each with `name`, `kind` — `number`,
`text`, `enum`, `number_array`, `text_array`, `enum_array` — and `values`
for enums), `outputs`, and `default_output`. It leaves out config defaults
([Modules](modules.md)) and the units inputs take
([Units](patch-syntax.md#units)). Compile-time constructs
(`voice`, `sub`, `param`, ...) are not modules and are not listed.

## `plugins`

```sh
ratsnest plugins                                   # installed CLAP plugins and their ids
ratsnest plugins "Surge XT"                        # one plugin file's params
ratsnest plugins "Surge XT" "FX A1 FX Type=Reverb 2"   # params after these sets
```

Lists CLAP plugins on the search path, and with a file, each plugin's params
with their range, current value and that value as a `p` base. A
`Name=value` that is refused is reported on stderr. With a file, exits 1 when
no plugin in it could be loaded with the values given. See
[CLAP reference](clap.md).

## Environment

| Variable | Used by | Meaning |
|---|---|---|
| `CLAP_PATH` | `plugins`, `plugin` module | Extra CLAP search directories, separated by `:`, searched before `~/.clap`, `/usr/lib/clap`, `/usr/local/lib/clap`. |
| `RATSNEST_PLUGIN_DIR` | `ratsnest.clap` | Folder of patches to expose as plugins. Falls back to `$XDG_CONFIG_HOME/ratsnest/plugins`, then `~/.config/ratsnest/plugins`. |
| `RATSNEST_UPDATE_BASELINE` | `mstests` | Set to `1` to rewrite the render baseline (what `mise run baseline` does). |

## `mise` tasks

`mise tasks` lists them. Arguments after `--` pass through to the command.

| Task | Runs |
|---|---|
| `build` | `cmake --preset dev && cmake --build build` |
| `test` | build, then `ctest --test-dir build --output-on-failure` |
| `test-san` | the tests under ASan + UBSan in `build-san/` |
| `ci` | `test-san`, then the warnings-as-errors build (`build-ci/`) and the PipeWire-free one (`build-render/`), each with its tests |
| `check -- <patch or .trk>` | `ratsnest check` |
| `check-all` | `ratsnest check` on every `.patch` and `.sub` under `patches/` |
| `render -- <patch> [opts]` | `ratsnest render` |
| `play -- <patch> [opts]` | `ratsnest play` |
| `infinidub` | `ratsnest play patches/infinidub/infinidub.patch --seed random`: endless dub techno, a new set each time |
| `syx -- <bank.syx> -o <dir>` | `tools/syx2patch.py` ([DX7 voices](../how-to/import-dx7-voices.md)) |
| `plugin-install` | build, then copy `ratsnest.clap` to `~/.clap/` and create the plugin folder |
| `complexity` | `tools/complexity.py --check` against the ceiling in `docs/complexity.json` |
| `baseline` | rewrite `tests/data/render-baseline.txt` and `song-notes.txt` |

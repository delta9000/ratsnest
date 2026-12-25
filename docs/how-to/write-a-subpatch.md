# Write a subpatch

When the same handful of modules keeps appearing in your patches, put them in
a `.sub` file and instantiate it by name. A subpatch is stamped in at compile
time, so it costs nothing at run time and its insides stay addressable. The
full rules are in [Subpatches](../reference/patch-syntax.md#subpatches).

## 1. Start from the patch that works

Copy the modules and cables of the voice into a new file, for example
`patches/mine/pluck.sub` (`patches/mine/` is ignored by git and by the render
baseline, so it is the place for your own work). Keep it playing as a patch
first, so you know what it should sound like. The finished version of this
example ships as `patches/lib/mallet.sub`.

## 2. Declare the interface

Add `param`, `input` and `output` declarations. That makes the file a
subpatch.

```text
tune  = param { default: A2 }        # compile-time value, not a signal
decay = param { default: 0.4s }

trig = input {}                      # a destination from outside
cv   = input { default: 0 }          # read when nothing is cabled in
main = output {}                     # first output: what a bare instance reads
aux  = output {}
```

- A **param** is a value fixed when the patch compiles: a pitch, a time, a
  waveform name. Use it in a config (`freq: tune`), as a constant cable
  source (`tune -> osc.freq`), or as a cable depth (`x -> y.in : tune`). Its
  unit travels with it, so `default: 220hz` used as a `rise` is an error.
- An **input** is a signal from outside. Inside, it is a source; outside, a
  destination. Its `default` is what it reads when nothing is cabled.
- An **output** is the reverse. The first declared is the default.

## 3. Wire the body to the interface

```text
osc = vco { freq: tune, wave: tri }
cv -> osc.v_oct
env = func { rise: 0.004, fall: decay, curve: log }
trig -> env.trig
amp = vca { gain: 0 }
osc -> amp.in
env -> amp.cv
amp -> main.in
env -> aux.in
```

A subpatch may not cable into `out` outside its demo section.

## 4. Add a demo so it plays itself

Declarations named `demo.*` run only when the file is played or rendered
directly, with `demo.out` as the sink:

```text
demo.clk = clock { bpm: 120 }
demo.clk -> trig
main -> demo.out.in : 0.6
```

```sh
mise run play -- patches/mine/pluck.sub
mise run check -- patches/mine/pluck.sub
```

## 5. Use it

```text
m = sub { file: "pluck.sub", tune: E3, decay: 0.8s }
clk -> m.trig
m -> out.in : 0.5                    # bare name: the first output, main
m.aux -> duck.trig
```

The `file:` path is relative to the file that contains the `sub`; from
another folder it would be `"../mine/pluck.sub"`. Once a voice is worth
sharing across pieces, move it into `patches/lib/`. Every key
other than `file:` overrides a param; an unknown key is an error with a
suggestion, and an input is set by a cable instead (`5 -> m.cv`). The same file with different params gives independent instances.
Saving the `.sub` hot-reloads every patch that uses it.

## Put a whole band in one file

When several songs share one set of voices, strips and master, put all of it
in a `.sub` and pass the score in as a param:

```text
# band.sub
score = param { default: "demo.trk" }
bpm   = param { default: 120 }
l = output {}
r = output {}

t    = transport { bpm: bpm, division: 4 }
song = tracker { file: score }
t.clock -> song.clock

kick = sub { file: "../lib/kit/kick.sub" }
song.kick.gate -> kick.trig
bass = sub { file: "../lib/synth-voice.sub", cutoff: 300hz, env_amt: 1500hz }
song.bass.voct -> bass.voct
song.bass.gate -> bass.gate
song.bass.vel  -> bass.vel

master = sub { file: "../lib/master-chain.sub" }
kick -> master.in_[l, r] : 0.6
bass -> master.in_[l, r] : 0.4
master.l -> l.in
master.r -> r.in
```

Each song is then a score and a few lines:

```text
# one.patch
band = sub { file: "band.sub", score: "one.trk", bpm: 124 }
band.l -> out.left
band.r -> out.right
```

**The score's path resolves from the folder of `band.sub`**, where the
`tracker` is declared, not from the folder of the song's patch. Keep the
songs beside `band.sub` and the bare name works from both. From elsewhere the
path has to start at the `.sub`: `score: "../songs/one.trk"`. If a file with
the same name sits in both folders, the one beside `band.sub` is played.

Every score must declare the tracks the band reads (here `kick` and `bass`, in
any order), under the same names. Make a param or input of anything a song
should be able to change.

## Tips

- **Measure its level** before using it in a mix: render the `.sub` or tap
  the instance (`--tap m`). Note the level in the header comment, as the files
  in `patches/lib/` do.
- **Reach inside when you must:** `0.1 -> m.osc.v_oct` works. The declared
  interface is the stable surface; the insides may change.
- **Pass files in:** a param can hold a sample, a `.trk` or another `.sub`
  (`wav = param { default: "hit.wav" }`, `s = sampler { file: wav }`). The
  path is relative to the file it is typed in, so a patch names its own
  samples: `m = sub { file: "../lib/hit.sub", wav: "samples/clap.wav" }`. Do
  not call the param `file`; that key is the `sub`'s own.
- **Inline templates:** for a voice used only in one patch, declare
  `td = subdef {}` and prefix its body with `td.`, then
  `t = sub { def: td }`.
- **Per-voice subpatches:** a `sub` can be a voice group member
  (`pad.v = sub { file: "lib/synth-voice.sub" }`), and a voice group can live
  inside a `.sub` (`lib/poly-pad.sub`).

Shipped examples to read: `patches/lib/mallet.sub` (the smallest complete
one), `lib/synth-voice.sub`, `lib/strip.sub`. All of them are listed in
[Subpatch library](../reference/subpatch-library.md).

# Perform a piece in scenes

How to build a patch whose sections you can jump between while it plays,
always on the next bar. A `scene` module counts bars and outputs the current
section's number; `switch` modules turn that one number into everything a
section changes. The tracker is the better tool for a fixed form; scenes are
for a form you decide live. The worked example is `patches/keepsake.patch`.
Port details: [`scene`](../reference/modules.md#scene) and
[`switch`](../reference/modules.md#switch).

## 1. Count bars into sections

```text
time = transport { bpm: 100, beats: 4, division: 4 }
form = scene { bars: [4, 8, 4] }
time.bar -> form.clock
```

Three sections of 4, 8 and 4 bars. `form.index` is 0, 1 or 2; the last
section wraps to the first. `form.trig` pulses on entry to each section.

## 2. Turn the section number into settings

One `switch { mode: addr }` per thing that changes, each holding one value
per section:

```text
root  = switch { mode: addr, n: 3, in1: 0, in2: 5, in3: 7, fade: 0 }
hats  = switch { mode: addr, n: 3, in1: 0.3, in2: 0.8, in3: 0.2 }
form.index -> root.addr
form.index -> hats.addr

root -> key.root                 # a quant's root moves per section
hats -> hat_coin.prob            # hat density per section
```

`key` (a `quant`) and `hat_coin` (a `bern`) stand for modules in your patch.

`mode: addr` is required: the default mode steps on a clock and ignores the
address. Use `fade: 0` for anything carrying pitch or gates, so the change is
instant; leave the default short fade on audio and levels. One `switch` holds
up to eight sections; nest them for more.

Cable `form.trig` to anything that should restart with a section, such as a
`phrase` or a sequencer's `reset`.

## 3. Jump while it plays

```sh
mise run play -- patches/keepsake.patch
```

Edit the `scene` line and save:

- `request: 2` queues section 2 for the next bar. Sections count from 0, so
  that is the third. Another request replaces it; `request: -1` cancels.
- `hold: 1` repeats the current section instead of moving on.
- `launch: 1` queues the section in `request` again, even the current one. Use
  it to return to a section you already requested, since saving the same
  `request` twice does nothing. Set it back to 0 before the next launch.

Requests and holds jump rather than glide on reload, and the scene keeps its
place across every save, so you can rework a section's sound while the piece
runs.

## 4. Check the whole form offline

```sh
mise run render -- patches/keepsake.patch -d 40 --stats 9.6 -o keepsake.wav
```

Offline, the form plays straight through. Four bars at 100 BPM last 9.6 s, so
here the 4, 8 and 4 bar sections read as one, two and one lines. The fifth line
is the form starting again.

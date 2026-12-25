# Debug a patch that is silent, clipping or wrong

`check` proves a patch is valid. It says nothing about whether a signal
reaches the output. Most patch bugs are a signal that dies somewhere, or a
number off by a factor you cannot see, and both are found the same way:
measure one stage at a time before changing any value. The
`ratsnest-debugging` skill in `.claude/skills/` is the long version of this
page.

## First, read what it printed

An error stops the patch and names the place (`x.patch:2:6: error: ...`), often
with the closest valid name. A warning does not stop anything, and usually names
the bug. These print after `warning: `, most of them with the file in front:

| Message | What to do |
|---|---|
| `nothing is cabled into 'out'; the patch is silent` | Cable the last stage to `out.in`, or `out.left` and `out.right`. `play` does not print this one. |
| `cable into 'o.vel' adds to its default of 1 and is clamped; write vel: 0 in o to let it play` | The input already rests at its maximum, so the cable does nothing. Set the base to 0. |
| `cannot load sample 'no.wav'; using silence` | Fix the path. It starts from the folder of the patch or sub that names it. |
| `` plugin 'No Such': not found (see `ratsnest plugins`); it will be silent `` | Use a name that `ratsnest plugins` lists. |
| `'E4' on row 4 of 'a', track 'lead', has no length and rings on for 32 rows after the pattern stops (end it with 'off' or a length: C4:4, 'len 4')` | A tracker note is still held when its pattern ends. Do as it says. |
| `'x' on track 'tom' sounds before any pitch is written there, so it plays A3 (write the first note as a pitch: C3, or t1 with 'from')` | Write the first hit as a note. |
| `pattern 'c' is never played` | The `order` leaves it out, often by a misspelled name. |
| `the mix runs away: past +40 dBFS at 3.001 s; the loop d -> v -> d has gain above 1 and nothing to limit it` | See [too loud](#3-if-it-is-too-loud-or-distorts). Only `render` prints it. |

The rest of the tracker's are in
[Tracker file format](../reference/tracker-format.md#warnings). If a tracker part
plays the wrong notes, `ratsnest check song.patch --notes` lists every note
with its time, as the synth will play it.

## 1. Find the stage with taps

Tap the stages you suspect in one render. The mix renders unchanged, and
each tap prints its own level table:

```sh
./build/ratsnest render x.patch -d 20s -o /tmp/p.wav --stats 4s \
    --tap osc=bass_osc --tap f=bass_f.lp --tap amp=bass_amp --tap strip=bass_s
```

A stage inside a sub is tapped by its full name, at any depth:
`--tap g=band.gl_s`.

The first tap that reads −240 dBFS is where the signal dies. For a long
chain, tap the middle first: present there means the bug is downstream,
absent means upstream.

An envelope, a tracker lane or an `lfo` prints its values (start, end, min,
max, mean) in place of levels, so an envelope that never opens reads max 0.
After a `vca`, `math` or `switch`, ask for values with `--values cut=lane_scale`.

## 2. If it is silent

In rough order of how often each is the cause:

| Check | Why |
|---|---|
| `vca { gain: 0 }` with nothing on `cv` | The most common cause. A zeroed base needs a cable. |
| An envelope whose `gate` or `trig` is never cabled | `func` without a trigger slews toward its input instead. |
| A part never cabled to `out` | `check` warns only when nothing at all reaches `out`. |
| `logic` fed a level below 0.5 | Gates and logic threshold at 0.5. |
| A note name on a `freq:` base that is not 220 Hz | `v_oct` is relative to the base, so a 55 Hz base plays two octaves down. |
| `grains` at the start of a render | Silent for `position × secs` seconds while its buffer fills. |
| `midi` under `render` | Silent unless you pass `--midi file.mid`. |
| `extin` under `render` | Always silent offline. |
| `modal`, `string` or `piano` never struck | Resonators need `strike`, `gate` or audio on `in`. |
| A hosted `plugin` that is missing | It prints a warning and runs silent rather than failing. |

## 3. If it is too loud or distorts

- **Peak at or above 0 dBFS:** something reaches `out` near unity. Every
  `vco` is full scale, and cables sum with no automatic scaling. Lower the
  cable depths, then put a `limiter` or `lib/master-chain.sub` last.
- **Peak equal to RMS in a window:** squared off. `drive { amount: 0.5 }`
  is already a hard limiter; use `overdrive { mix: 0.5 }` for gentle grit.
- **Louder after doubling a part:** two copies at the same pitch add 6 dB.
- **`warning: the mix runs away`:** the loop it names, in signal order, has gain
  above one and nothing in it that saturates. Lower a cable depth or
  `feedback` in that loop, or put a `limiter` in it. When it says
  `it starts at 'a'` instead, there is no loop: `a` is too loud by itself.
- **Fine at 30 s, clipping at 3 minutes:** a feedback loop with gain above
  one, too slow to have reached the +40 dBFS warning. Render five minutes and
  read every window before trusting a patch with a delay or reverb that feeds
  itself.

## 4. If it is out of tune

| Symptom | Cause |
|---|---|
| Off by whole octaves | Note names or `voct` on a `freq:` base that is not 220 Hz. |
| Off by an odd interval | A `freq:` base that is not an A. |
| An interval wrong, root right | A `…v` note name used where an interval fraction belongs. `C4v` is a pitch; a fifth is `0.58333`. |
| A note retunes in its own tail | Pitch changes after the gate falls; hold it with `sh`. |
| A filter sweep starts too bright | `cutoff:` is the floor, and cables add on top. |

## 5. If the shape is wrong over time

RMS and LUFS measure level, not timbre: a drone that fails to darken reads the
same as one that works. The `bright` column of `--stats` should fall as it
darkens; to see which band moved, use the band-split check in
[Patch craft](../explanation/patch-craft.md#verify-timbre-not-just-level). A
window of perfectly flat RMS means nothing in the arrangement moved there.

## 6. Live

```sh
mise run play -- x.patch --watch lead.env
```

The status line shows that output's current value. Watch what drives an input,
not the input itself. A voice needs its number (`'keys.env#0'`); see [Watch a value](play-live.md#watch-a-value). Rename a
runaway module to reset its state without stopping playback.

## Before you call it fixed

Render again and read the numbers.

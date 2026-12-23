# Render and measure a patch

Offline renders need no audio device and are repeatable, which makes them
the main way to check a patch. Every option is listed in
[CLI: render](../reference/cli.md#render).

## Render a take

```sh
mise run render -- patches/first.patch -d 30s -o take.wav
```

The result is a stereo 32-bit float WAV at 48 kHz. Float keeps anything
above 0 dBFS instead of clipping it, so a hot patch shows up in the numbers.

For a file to share, write integer PCM. It is dithered with a fixed seed, so
re-rendering gives the same bytes:

```sh
mise run render -- song.patch -d 3m -o song.wav --bits 24
```

## Read the levels

Add `--stats`, optionally with a window length:

```sh
mise run render -- song.patch -d 2m -o take.wav --stats 8s
```

The summary gives sample peak (dBFS), true peak (dBTP), integrated loudness
(LUFS), loudness range (LU), RMS, DC and brightness (Hz). Then one line per
window with RMS, peak, LUFS and brightness. Set the window to a section length (or a multiple of the bar)
so each line is a section.

What to look for:

- **True peak above 0 dBTP:** the patch needs a `limiter` (or
  `lib/master-chain.sub`) at the end, or lower levels.
- **Peak equal to RMS in a window:** the signal is squared off; back off a
  `drive` or clipper.
- **DC far from 0:** a pulse wave at `pw` other than 0.5, or an asymmetric
  shaper; add `dcblock`.
- **A window of −240 dBFS** where you expect sound: something is not
  reaching `out`. See [Debug a patch](debug-a-patch.md).
- **Brightness that never moves** in a piece about timbre: the filter or
  noise colour is not doing what you think. A closing filter lowers it.
- **`warning: the mix runs away`:** a feedback loop with gain above 1; the
  warning names it and the time it passed +40 dBFS.
- **The last window hotter than the first** on a feedback patch: the loop
  gain is above 1. Render a few minutes before trusting it.

## Measure one part without editing the patch

`--tap` writes any endpoint to its own file and prints its own stats, while
the main mix renders unchanged:

```sh
mise run render -- song.patch -d 60s -o take.wav --stats 8s \
    --tap kick --tap bass=bass_strip --tap f=bass_f.lp
```

This writes `take.kick.wav`, `take.bass.wav` and `take.f.wav`. `NAME` alone
taps the node of that name; `NAME=node.port` names a port. A tap reads the
endpoint before any cable gain; `--tap 'bass=bass_strip->bus'` reads the cables
between two nodes after their gains, which is the part as the mix hears it. Both
reach inside subs: `--tap 'kick=band.kick_s->band.bus'`. With
several taps the render ends with one table of every part's loudness per window,
which turns mixing into arithmetic.

To proofread a knob lane or an envelope, tap it the same way
(`--tap cut=song.cva3`): a control prints its start, end, min, max and mean
per window. Use `--values` in place of `--tap` for a control that has been
through a `vca` or `math`.

## Render from later in a piece

```sh
mise run render -- patches/longwave/4-lydian.patch --start 10m -d 60s --stats 10s
```

The patch still runs from zero (a running graph cannot seek), so this takes
as long as rendering the full eleven minutes. Only the window is written, and
stats report absolute piece time.

## Render a patch that expects a keyboard

`midi` modules output nothing offline unless you give them a MIDI file:

```sh
mise run render -- patches/keys-poly.patch --midi performance.mid -d 45s -o keys.wav
```

Format 0 and 1 files work, with any tempo map. Every `midi` module in the
patch receives the events (filtered by its own `channel`).

## Check it at another sample rate

```sh
mise run render -- song.patch -d 30s -o take96.wav --rate 96000 --stats 10s
```

Built-in modules should measure within about half a dB of the 48 kHz render.
If a patch moves more than that, something in it depends on the rate. The
usual cause is a tight feedback loop made of cables: the closing cable is a
one-sample delay, so the loop is shorter at 96 kHz and rings higher. Use the
module's own feedback (`delay.feedback`, a filter's `res`), or put a `delay`
of 5 ms or more in the loop and tune it with that in place. See
[Sound quality](../explanation/audio-quality.md#the-same-patch-at-any-sample-rate).

## Then listen

Numbers catch clipping, buried parts and dropouts. They cannot tell you
whether a filter sweep happened or a section works musically.
[Patch craft](../explanation/patch-craft.md#verify-timbre-not-just-level)
has a band-split check for timbre.

## Proofread a tracker score

`ratsnest check song.trk` prints the song's length in rows and each track's
range and longest note; `--notes` lists every note and value change as it
will be played ([how to read it](../reference/cli.md#check)).

## Render a whole song, or one loop of it

Create the output directory before rendering. `ratsnest check song.patch`
prints how long each tracker's song lasts, and `-d song` renders exactly
that. Add a `--tail` for the last release or reverb:

```sh
mise run render -- song.patch -d song --tail 4s -o song.wav
```

A song with a loop point (`|:`) stops at its first wrap. To export a file
that repeats without a seam, render one pass of the loop:

```sh
mise run render -- groove.patch -d loop -o groove.wav
```

Without a tracker, choose a length yourself: in 4/4 at a fixed tempo, a bar
lasts 240 / BPM seconds.

Compare integrated loudness and true peak across finished files with
`--stats` or measure an exported file independently with FFmpeg.

```sh
ffmpeg -hide_banner -nostats -i take.wav -af ebur128=peak=true:framelog=verbose -f null -
```

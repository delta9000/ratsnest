# Place sounds around you

How to put a sound at a direction, height and distance round the listener's
head, on headphones or on speakers. Port details:
[`place`](../reference/modules.md#place) and
[`stage`](../reference/modules.md#stage). How it works:
[Spatial sound](../explanation/spatial.md).

To hear what it can do, put headphones on and play the listening tour:

```sh
mise run play -- patches/spatial/tour.patch
```

## Put one sound somewhere

```text
hiss = noise { color: pink }
whisper = place { az: 90, dist: 0.15 }     # by the right ear
hiss -> whisper.in : 0.1
whisper.[l, r] -> out.[left, right]
```

`az` is degrees round the head (0 ahead, 90 right, -90 left, 180 behind),
`el` degrees up, `dist` metres from the middle of the head. All three are
ordinary inputs, so cable an `lfo` or a tracker lane to move the sound:

```text
circle = lfo { freq: 12s, wave: saw }
circle -> whisper.az : 180                 # once round every 12 s
```

## Bring it close to the ear

Set `dist` between 0.12 and 0.3 with `az` near 90 or -90. The sound gathers at that
ear and the other ear nearly loses it. It does not get louder, so you can
move `dist` freely; for the natural rise in level, set `approach: 1`, turn
the source down first, and put a `limiter` after it.

Closeness is heard against something. Keep a quiet sound two or more metres
away, or a little room, so there is a far to be nearer than.
`patches/spatial/ear-to-ear.patch` works this way.

## Mix a whole piece on a stage

End the patch with one `stage` instead of a `mix`, one slot per part:

```text
s = stage { az1: 0,   dist1: 1.5,
            az2: -40, dist2: 2,
            az3: 60,  dist3: 0.3 }
drums -> s.in1
pad   -> s.in2
voice -> s.in3 : 0.5
s.[l, r] -> out.[left, right]
```

Then shape all of it at once: `width` spreads or narrows the parts, `depth`
moves everything nearer or farther, `turn` rotates it, `room` and `decay` set
how much room there is. Each can be cabled, so a tracker lane can open the
stage in a chorus.

- **Kick and bass** belong near `az: 0`. Bass far to one side is tiring on
  headphones.
- **Parts that are already stereo** go to `in_l` and `in_r` and are left as they are.
- **Voice groups:** give the group a `place`, and send its `l`, `r` and `room` to
  the stage's `in_l`, `in_r` and `room_in`, so every note has its own spot.
  `patches/spatial/ensemble.patch` does this for its pad.
- **Do not add width afterwards.** A `stereo` widener, `chorus` or
  a loudness clipper after the stage blurs the difference between the ears. An `eq` and
  a `limiter` treat both sides alike and are safe.

## Play it on speakers

List where each speaker stands, in degrees, and cable that many channels:

```text
s = stage { speakers: [-45, 45, -135, 135] }     # front pair, rear pair
s.ch[1, 2, 3, 4] -> out.ch[1, 2, 3, 4]
```

`render` writes a four-channel WAV and `play` opens four outputs. The parts
keep their places; only this line knows about speakers. Any layout works, up
to 16: list what you have.

- **Speakers above or below you:** add `heights: [0, 0, 30, 30]`, degrees up,
  in the same order.
- **Speakers at different distances:** add `distances: [2, 2, 1.4, 1.4]`,
  metres, and the near ones are delayed and turned down to match.
- **5.1 and 7.1:** channels follow the
  [usual order](../reference/cli.md#more-than-two-channels), in which `ch4` is
  the subwoofer. The stage does not feed a subwoofer: list the five
  main speakers and cable round it, then send the low band of a `crossover` to
  `out.ch4` if you want one.

```text
s = stage { speakers: [-30, 30, 0, -110, 110] }
s.ch[1, 2, 3, 4, 5] -> out.ch[1, 2, 3, 5, 6]
```

Do not play the headphone outputs `l` and `r` on speakers, or the reverse:
the ear filters are for sound that reaches each ear alone.

If the channels come out of the wrong speakers, look at the links in `qpwgraph` or `pw-link -l`.

## Use your own ears

The built-in ears belong to a measuring dummy. Direction to the sides is
reliable for nearly everyone; front against back, and height, depend on the
shape of your own ears, so ahead may sound behind or inside your head. If you
have a measurement of yours, or of a head that suits you better, as a `.sofa` file:

```sh
pip install numpy h5py
python3 tools/hrtf.py mine.sofa -o patches/ears.wav
```

It prints a head radius. Use both:

```text
s = stage { file: "ears.wav", head: 8.6 }
```

Public sets of measured heads are listed at
[sofaconventions.org](https://www.sofaconventions.org/mediawiki/index.php/Files).
Compare a few with the tour patch and keep the one in which ahead is ahead.

## If it does not sound right

- **Everything sits inside the head:** add some `room`, and let the sound move
  a little. Still, dry sounds are the hardest to hear as outside.
- **No sense of place at all:** the source may be too dull. Direction is heard mostly
  above 2 kHz and height above 5 kHz; a sine bass has nearly none.
- **Pitch bends while it moves:** `doppler` is `on`. Turn it off, or move slower.

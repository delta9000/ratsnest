# Spatial sound

Why [`place`](../reference/modules.md#place) and
[`stage`](../reference/modules.md#stage) are built the way they are, and what
they leave out. To use them, read
[Place sounds around you](../how-to/place-sounds-around-you.md).

## What tells you where a sound is

Your two ears hear three differences.

- **Time.** A sound from the right reaches the right ear first, by up to about
  0.65 ms. This dominates below roughly 1.5 kHz.
- **Level.** The head shades the far ear, more so at high frequencies: about
  5 dB at 500 Hz and 20 dB at 8 kHz in the built-in head.
- **Tone.** The outer ear colours sound differently from every direction. This
  is all there is to tell ahead from behind and up from down, where time and
  level are the same at both ears.

A head-related transfer function (HRTF) is a measurement of all three: a
microphone in each ear canal, and a loudspeaker moved round the head.

## From a measurement to a filter

The built-in head is MIT's KEMAR dummy (Gardner and Martin, 1994), chosen
because its terms allow anyone to ship it. `tools/hrtf.py` prepares it:

- **The average over all directions is divided out**, so what remains is
  only what changes with direction. Your headphones and your own ear canal
  already supply the rest, and a mix keeps its overall tone.
- **The bass is replaced.** A short measurement in a small chamber cannot
  measure 100 Hz. A sphere the size of a head can be computed exactly, and
  down there a head behaves like one.
- **Time is taken out.** Each filter is minimum phase and 64 samples long. The
  arrival time at each ear is computed from the head's radius and applied by a
  delay that reads between samples. Averaging two filters whose delays differ
  would comb; averaging these does not, so sources move smoothly through a grid of
  10 degree steps.

The radius was fitted to the measured arrival times: 8.0 cm, with a median error of
10 microseconds, about the smallest difference people can hear.

## Close to the ear

KEMAR was measured at 1.4 m, and a source at 10 cm is not a louder source at
1.4 m. The nearer ear gains far more than the farther one, also in the bass, where a
distant source sounds equal in both. That bass difference is the strongest
sign of closeness there is, and it is what makes a whisper feel like it is at the ear.

It can be calculated for a sphere (Duda and Martens, 1998). At 500 Hz, a source
to the side differs between the ears by 3.6 dB at about 1.1 m and 21.6 dB at
12.5 cm. The modules apply the change from 1.4 m with one gentle shelf per ear, which
follows the calculation to within 0.43 dB rms. The outer ear's own
near-field effects are not modelled.

The same physics would make a sound at the ear almost 30 dB louder than at a metre. By
default the modules take that rise off again. A patch author who types
`dist: 0.12` wants near, not loud, and the unexpected version is unpleasant
on headphones. `approach: 1` gives it back.

## Distance

Loudness alone says little about distance, because you do not know how loud
the source was. The room says more: walk away from a sound and it falls while
the room it excites stays level. So a source's feed to the room stays constant
beyond 1 m, and the balance shifts by itself.

`stage` builds the room from its `size`. Each source's first echo off each of
the six walls arrives at the time, level and direction that geometry gives (Allen
and Berkley's image method, first order), and moves as the source moves. After
that a feedback delay network supplies the tail, heard from all six
directions. Its level comes from the usual formula for a room of that volume
and decay, so `room: 1` is what the real one would do. That is wetter than
most mixes want, hence the default 0.3. It is a box, not a building: no furniture,
no second echoes, and the listener always stands in the middle.

## Loudspeakers

In a real room your own head does the filtering, so the speaker outputs
have none. A source between speakers plays from the two or three round it,
with gains that sum to constant power (Pulkki's vector base amplitude panning).
Where a layout has a hole, such as nothing overhead, the modules
imagine a speaker there and share its sound among the nearest real ones,
so nothing goes missing as a sound passes.

Vector panning was chosen over ambisonics because it works with any layout as
listed, stays sharp off-centre, and needs no decoder design for each room. It is best on
the spot in the middle.

## What to expect

- **Someone else's ears.** Left and right work for almost everyone. Front
  and back are often confused with another person's HRTF, and height is weak.
  Movement helps and so does [your own measurement](../how-to/place-sounds-around-you.md#use-your-own-ears).
- **No head tracking.** Turn your head and the stage turns with it.
- **Headphones are not corrected.** Models differ by more than the finer
  details of the filters, above 5 kHz especially.
- **Measured, not judged.** `tests/test_spatial.cpp` checks the timing, level,
  near-field and room behavior; `tools/hrtf.py` prints the radius and the two
  fit errors. How convincing it is to a listener is not something a test can say.

Sources and licences: [Attribution](../attribution.md).

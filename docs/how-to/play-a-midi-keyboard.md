# Play from a MIDI keyboard

A `midi` module turns keyboard input into ordinary signals: a gate, a pitch
and a velocity per voice, plus pitch bend, aftertouch and up to four mapped
controllers. A `voice` group stamps a copy of your sound per voice. Port
details: [`midi`](../reference/modules.md#midi) and
[Voice groups](../reference/patch-syntax.md#voice-groups).

## A mono synth

```text
mid = midi { voices: 1, mode: last }
osc = vco { freq: 220hz, wave: saw }
env = adsr { attack: 0.005, decay: 0.3, sustain: 0.6, release: 0.3 }
amp = vca { gain: 0 }
mid.voct1 -> osc.v_oct
mid.gate1 -> env.gate
osc -> amp.in
env -> amp.cv
amp -> out.in : 0.3
```

The oscillator's base is 220 Hz because `voct` is 0 at A3 (MIDI 57, 220 Hz).
`mode: last` plays legato: holding one key and pressing another changes the
pitch without retriggering the envelope. `mode: lowest` makes the lowest held
key win. `mode` counts only with `voices: 1`.

## A polyphonic synth

```text
mid = midi { voices: 4, cc: [74, 1] }
keys = voice { notes: mid }
keys.osc  = vco { freq: 220hz, wave: saw }
keys.env  = adsr { attack: 0.006, decay: 1.2, sustain: 0.65, release: 0.8 }
keys.filt = ladder { cutoff: 800, res: 0.25 }
keys.amp  = vca { gain: 0 }

mid.voct -> keys.osc.v_oct          # each voice reads its own voctN
mid.gate -> keys.env.gate
keys.osc -> keys.filt.in
keys.env -> keys.filt.cutoff : 2400
mid.cc1  -> keys.filt.cutoff : 4000 # CC 74 opens the filter
keys.filt -> keys.amp.in
keys.env -> keys.amp.cv
keys.amp -> out.in : 0.16           # the sum of four voices: stage it down
```

`patches/keys-poly.patch` is a fuller version of this patch, with velocity
and a reverb. Inside the voice
group, `mid.voct` and `mid.gate` read each voice's own bank port. Cabling
from a voice member to something outside sums every voice, with no
automatic scaling, so lower the level as voices increase. With every voice
in use, a new key takes over the oldest one; `voices` goes up to 16.

A whole subpatch can be the voice: `keys.v = sub { file: "lib/synth-voice.sub" }`
then `mid.voct -> keys.v.voct`, `mid.gate -> keys.v.gate`,
`mid.vel -> keys.v.vel`. The same works for converted DX7 voices
([Play your own DX7 voices](import-dx7-voices.md)) and for `piano`, one
note per voice into a shared `soundboard` (`patches/piano/`).

## Connect the keyboard

`play` opens a PipeWire MIDI input port named `ratsnest-midi`:

```sh
mise run play -- patches/keys-poly.patch
```

Connect your controller to `ratsnest-midi` in a patchbay (qpwgraph, Helvum,
or `pw-link`). The port survives hot-reloads, so the connection stays made
while you edit. Every `midi` module in the patch hears it; set `channel` on
a module (1 to 16) to split a keyboard or a multi-channel controller.

## Controllers, bend and pedal

- `cc: [74, 1, 64]` maps `cc1` to controller 74, `cc2` to the mod wheel and
  `cc3` to the sustain pedal, each as 0..1. Up to four. A controller reads 0
  until you move it.
- Pitch bend is already added into every `voct`, scaled by `bend` semitones
  (default 2). The `bend` output carries it too, for vibrato depth or
  anything else.
- `at` is channel aftertouch, 0..1.
- The sustain pedal (CC 64) holds notes without any mapping. Map it as well
  if a `piano` or `soundboard` needs it on its `pedal` input.

## Follow a drum machine or another sequencer

A device that sends MIDI clock into `ratsnest-midi` can set the tempo and
start and stop the patch. Give the patch a `transport { follow: midi }` and
clock everything from it, with `t.restart -> song.reset` if a tracker should
start from the top when the device starts. Until the first clock arrives the
transport runs on its own `bpm`, so the patch still renders offline. Details:
[`transport`](../reference/modules.md#transport).

## Record what you play, then render it

Record your performance as a MIDI file in any recorder, then render the patch
offline with it:

```sh
mise run render -- patches/keys-poly.patch --midi take.mid -d 60s -o keys.wav
```

To keep the audio of a live take directly, see
[Record a take](play-live.md#record-a-take).

## Play it inside a DAW instead

Put the patch in the plugin folder and it is a CLAP instrument that takes the
DAW's notes and MIDI. See [Play a patch inside a DAW](use-ratsnest-in-a-daw.md).

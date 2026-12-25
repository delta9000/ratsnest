---
name: ratsnest-genres
description: Use when a ratsnest patch is asked for by style — techno, house, dub techno, acid, trance, drum and bass, jungle, breakcore, IDM, ambient, drone, dark ambient, Berlin School, kosmische, motorik, synthwave, dubstep, neuro — or a style without its own card (metal, hip-hop, lo-fi, garage, chiptune, folk, gamelan), or when a request names an artist, a record, a club, a mood with a genre attached.
---

# Genre cards

Each card is a **departure point, not a destination**. It tells you the tempo,
the clock tree, which ratsnest modules do the genre's signature work, the
arrangement shape, and the mix targets — so you can get a convincing version
running in twenty minutes and then spend your time on the thing that makes it
yours.

Load `ratsnest-patching` first; `ratsnest-composition` for form and mix numbers;
`ratsnest-synthesis` for the voices the cards call for.
Source research: `docs/research/2026-07-20-genre-synthesis-technique.md`.

## The cards

| Card | BPM | The one thing that makes it that genre |
|---|---|---|
| `references/ambient.md` | none | drone plus sparse events; nothing resolves |
| `references/dark-ambient-drone.md` | none | rumble is low frequency *plus grain*; crescendo by unmasking |
| `references/berlin-school.md` | 90–140 | a locked sequence, transposed live, through cross-delay |
| `references/kosmische-motorik.md` | 120–140 | a beat that never varies against a pad that never moves |
| `references/dub-techno.md` | 115–130 | the chord's decay is the composition |
| `references/techno-acid.md` | 120–135 | accent widens the filter envelope; slide suppresses the retrigger |
| `references/deep-house.md` | 118–124 | 7ths and 9ths, never triads; the pump is the groove |
| `references/trance-prog.md` | 132–140 | strip → rebuild → lift, on a 32-bar grid |
| `references/breaks-jungle.md` | 160–180 | chop the break, layer weight underneath, half-time the feel |
| `references/idm.md` | any | the process makes the pattern; the tape degrades it |
| `references/synthwave.md` | 80–118 | gated reverb snare, arpeggiated bass, PWM lead |
| `references/bass-music.md` | 140 / 172 | a delayed LFO on a resonant filter; FM index as a formant |

## No card for it? Start here

| Asked for | Closest card or tool |
|---|---|
| metal, rock, punk | `patches/metal-riff.patch` (riff, amp, cabinet) and `patches/power-metal.patch` (a whole song); "Build a guitar amp" in `docs/how-to/recipes.md`; `lib/metal-amp.sub` into `lib/cab-4x12.sub` |
| folk, fingerstyle, acoustic guitar | the `guitar` module; `patches/guitar/fireside.patch` |
| hip-hop, boom-bap, lo-fi, trip-hop | `patches/floor-plan/cloakroom.patch` (88 BPM) and `patches/ghost-notes/paper-lanterns.patch`; swing on `transport`; slicing from `breaks-jungle.md` move 1; `crush` for the sampler |
| trap | the pinged boom kick in `techno-acid.md` move 4, hat ratchets (`x*3`) in a `.trk`, half-time drums from `bass-music.md` |
| UK garage, 2-step | `patches/ghost-notes/glasshouse.patch` (132 BPM, swung) |
| chiptune, 8-bit | `synthwave.md` for form; `vco { wave: pulse, pw: 0.25 }` for the leads, `wave: tri` for the bass, `noise` into `crush` for drums, tracker tuplets (`C4,E4,G4`) for the fast arpeggios |
| industrial | `patches/floor-plan/plant-room.patch`, then `techno-acid.md` |
| synth-pop | `patches/floor-plan/glass-lift.patch`, then `synthwave.md` |
| disco, funk | `deep-house.md`, with a busier bass |
| vaporwave, slushwave | `patches/skylight/` |
| dub, reggae | `dub-techno.md` for the echo; `patches/echo-first/half-speed-ferry.patch` for an organ skank |
| minimalism (Reich, Glass) | `berlin-school.md` move 3; "Gradual phasing" in `docs/how-to/recipes.md` |
| gamelan, other tunings | `patches/slendro.patch` and the `retune` module |
| piano, neo-classical | `patches/piano/`, `patches/floor-plan/atrium.patch` |

## How to use a card

1. Read it once. Build the skeleton exactly as written and `check` it.
2. Render 30 s, read `--stats`, fix the levels.
3. **Then break one rule on purpose.** Every card ends with a "how to break it"
   section for exactly this. A patch that follows a card perfectly is a genre
   exercise; a patch that follows it and then does one wrong thing is a track.

## Genres are recipes, not identities

The cards overlap heavily, and that's the useful part:

- Dub techno's filtered-delay chain works on an ambient bell just as well as on
  a chord stab.
- The Berlin School "one sequence, transposed" trick is how you get melodic
  motion out of a generative patch without writing a melody.
- Motorik's separation of *motion* (drums) from *stasis* (pad) is the structural
  skeleton of half the ambient techno ever made.
- The analog drum-machine hi-hat (six inharmonic squares → high-pass) is a bell if you drop the
  high-pass and lengthen the envelope.

If a request doesn't name a genre, don't pick one. Ask what it should *feel*
like and build from `ratsnest-inspiration` instead.

## Cross-genre defaults

If a card doesn't say otherwise:

- Clock tree from one `clock` at 4× tempo through `div { by: 2 }`, as each card
  prints it. For swing, a tempo in plain BPM, or a tracker song, use
  `t = transport { bpm: 130, division: 4 }` instead and cable `t.gate` wherever
  the card has `master`; the `div`s below it stay as they are.
- The cards arrange with `stepseq` lanes so that each snippet stands alone. For a
  whole song, put the notes and the section levels in `.trk` files
  (`docs/how-to/arrange-and-mix-a-song.md`).
- Bass mono below 150 Hz, one element in the sub slot at a time.
- Duck at three depths: channel, FX return, bus glue comp.
- Phrase in 4/8/16/32-bar blocks; break the grid once, deliberately.
- Kick channel ~0.85, premaster peak ≈ −3 dBFS, limiter at −0.4.

Ambient and drone are the exception to the last one. See
`ratsnest-composition/references/mastering.md`.

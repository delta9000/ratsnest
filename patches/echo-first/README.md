# The Echo Arrives First

*A melodic dub techno album about echoes that do things echoes can't.* Eight
tracks, 40:37, all native Ratsnest (no plugins, no samples).

A delay can only repeat what it heard, later and duller. On these tracks many
of the echoes are written instead: the tracker copies the melody a few rows
along and moves the copy, so a repeat can climb the scale, turn into harmony,
or come before the note it repeats. The other tracks bend real delay lines in
their own ways.

| # | Title | Length | Key, tempo | What the echo does |
|---|---|---|---|---|
| 1 | Stairs Under Water | 5:18 | D minor, 118 | Each repeat of the tune lands two steps higher up the scale, so every phrase leaves a staircase behind it. In the break the stairs go down. |
| 2 | Sevens on the Pier | 5:05 | G minor, 122 | A marimba loops every 7 sixteenths, a bell every 11, a wood block every 5, all spelling the same chords, with echoes 5 and 7 sixteenths long. The kick joins the sevens for seven bars before the drop. |
| 3 | The Echo Arrives First | 5:14 | E minor, 120 | For the first half every echo comes before its note: three swells, each cut off by the next. After the break, time runs forwards. |
| 4 | Wet Rope | 5:04 | C minor, 124 | No chord instrument. Rim shots, hats and noise go through a tape echo into four tuned strings, so the percussion plays the harmony. A fifth string is bowed for the tune. |
| 5 | Half-Speed Ferry | 5:19 | A♭ major, 112 in triplets | The tape machine is the soloist. It drops to half speed and the chords sink an octave, then the motor catches up. Organ skank and melodica. |
| 6 | Tonnage | 4:59 | A minor, 126 | One held chord behind a diffraction grating (`talbot`): a single number per four bars decides whether you hear it two, three, five or seven times a bar. Track 1's tune returns as a foghorn. |
| 7 | Nobody's Lighthouse | 5:22 | F♯ minor, 123 | A slow lamp turns once every 7.3 seconds and lights whatever it crosses. The tune is a round: a second voice a bar late and a third higher, then a third voice a sixth below. |
| 8 | Last Repeat | 4:18 | D minor to D major, 118 | Track 1's tune at half speed. Its last four bars are caught in a tape loop, everything stops playing, and the loop wears out over twelve passes. |

**The thread.** Track 1's tune (5 ♭3 4 1 ♭7) is the foghorn of track 6 and
the whole of track 8, where it ends in major.

## How it was checked

Nobody has listened to this yet. There was no listening model available, so
every judgment comes from measurement:

- **Balance.** Every part was tapped and rebalanced per section over several
  passes. Breaks sit below the drops that
  follow them, except on Half-Speed Ferry, where the half-speed section is
  about 0.5 dB louder.
- **Early echoes** (track 3). The envelope of the last early voice was measured
  against the note: it rises about 20 dB over its three sixteenths and is
  silent once the note sounds.
- **Strings** (track 4). The bowed string holds the written notes to within
  about 3 cents, measured since `string`'s tuning was corrected in #54.
- **Gratings** (track 6). The pulses per bar were counted from the render: 2
  at 1/4, 3 at 1/3, 4 at 1/8, 5 at 1/5.
- **Low end.** Left/right correlation below 150 Hz is 0.97 or higher on tracks
  1 to 7. The worn loop on track 8 drifts apart on purpose.

| # | Integrated | LRA |
|---|---|---|
| 1 | −14.2 LUFS | 8.0 LU |
| 2 | −14.2 | 5.3 |
| 3 | −14.7 | 8.0 |
| 4 | −14.4 | 8.3 |
| 5 | −13.4 | 5.9 |
| 6 | −13.5 | 6.0 |
| 7 | −13.4 | 7.0 |
| 8 | −17.9 | 9.0 |

The table was measured on the album's masters, before #54 changed `string` and
`fm`, so a render today can differ: Wet Rope now reads −14.8 LUFS, 7.5 LU.

True peak of the masters is −1.0 dBTP (track 8: −3.9).

## Files

Each track is a `.patch` (the sound), a `.trk` (the score) and a `-form.trk`
(the mix, one row per bar). Five small instruments are shared:

- `dub-chord.sub`: four notes into one resonant filter.
- `dub-room.sub`: two cross-fed tape echoes and a hall, with inputs for
  feedback throws, tape speed and ducking.
- `round-kick.sub`, `tine.sub` (the melody voice), `haze.sub` (hiss and
  crackle).

```sh
mise run render -- patches/echo-first/tonnage.patch -d 299s -o tonnage.wav --bits 24 --stats 30s
```

Render lengths in seconds: 318, 304.5, 314, 303.5, 318.5, 299, 321.5, 258.
Every part is seeded, so renders repeat exactly.

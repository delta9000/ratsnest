# Longwave

One hour of music in five movements, all native Ratsnest (no plugins, no
samples). The movements share a tonic, a motif and a dub echo room; the mode
and the tempo change from one to the next. The plan of the whole hour is in the
header of `1-dorian.patch`.

| # | Patch | Movement | Key, tempo | Starts at | Render |
|---|---|---|---|---|---|
| 1 | `1-dorian` | dub | D dorian, 126 | 0:00 | `-d 900s` |
| 2 | `2-phrygian` | IDM scherzo | D phrygian, 168 | 14:00 | `-d 840s` |
| 3 | `3-aeolian` | slow movement, no kick | D aeolian, 84 | 27:00 | `-d 600s` |
| 4 | `4-lydian` | EDM finale | F lydian, 126 | 36:00 | `-d 1080s` |
| 5 | `5-coda` | dub, at rest | D dorian, 63 | 53:01 | `-d 420s` |

One movement, from the repo root:

```sh
mise run render -- patches/longwave/3-aeolian.patch -d 600s -o 3-aeolian.wav --stats 30s
```

The whole hour, which needs a built `./build/ratsnest`, `ffmpeg` and `bc`:

```sh
patches/longwave/assemble.sh longwave.wav
```

`assemble.sh` renders all five at once, overlaps each with the next by 60
seconds, and fades the end. To redo only the crossfades, keep the renders: set
`LONGWAVE_WORK` to a folder for the first run, then add
`LONGWAVE_SKIP_RENDER=1`.

Render to the lengths above. The arrangement lanes wrap back to the start soon
after them (at 914 s in the first movement).

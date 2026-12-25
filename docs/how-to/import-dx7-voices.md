# Play your own DX7 voices

`tools/syx2patch.py` turns voice banks for the classic 1983 six-operator FM
instrument (the DX7 family's `.syx` files) into ordinary ratsnest subpatches
built on the `fm` module: one plain-text `.sub` per voice that you can read,
diff, and play. The repo doesn't bundle any voice data, so bring your own
banks. How each voice parameter maps, and where the result differs from the
hardware: [DX7 SysEx mapping](../reference/dx7-syx.md).

## Convert a bank

```sh
mise run syx -- my-bank.syx -o patches/mine/my-bank              # all 32 voices
python3 tools/syx2patch.py my-bank.syx -o out --voice 11       # just one
```

It reads the 32-voice packed bulk dump (4104 bytes), the bare 4096-byte voice
block some librarians save, and single-voice edit-buffer dumps (163 bytes).
A file can hold several messages. Checksum mismatches produce a warning, and
the voices are still converted.

Use a folder under `patches/mine/`, which git ignores. Anywhere else in
`patches/`, the bank's `play.patch` fails the `render_baseline` test until you
add it with `mise run baseline`.

## Audition and play

```sh
mise run play -- patches/mine/my-bank/03-some-voice.sub   # its demo riff
mise run play -- patches/mine/my-bank/play.patch          # MIDI keyboard
```

## Use a voice in your own patch

Each `NN-name.sub` has inputs `voct` (0 = A3, as `midi` emits), `gate` and
`vel` (0..1), output `main`, and a `level` param (default 0.25, the carriers'
straight sum times this). It also carries a `demo.*` arpeggio so the file
plays itself. `play.patch` is an 8-voice MIDI wrapper with ±2 semitone bend;
change its `file:` to pick a voice.

```text
v = sub { file: "my-bank/03-some-voice.sub", level: 0.3 }
```

The path is relative to your patch, here one in `patches/mine/`.

To play one from the tracker, feed it a track's ports
(`song.lead.[voct, gate, vel] -> v.[voct, gate, vel]` for `track lead`) and
take `v.main` (or bare `v`) to your mix. For chords, stamp it per note in a
voice group bound to a `chord` or `midi` module
([Voice groups](../reference/patch-syntax.md#voice-groups)).

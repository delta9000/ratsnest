# A chord answers itself

In [Fifth Mirror](../../patches/fifth-mirror.patch) listen at **62, 66 and
70 seconds**. C major and G major answer with the same four attacks. E
minor answers with the pattern running backwards around beat one. The
player stops writing during each answer. Only the readout changes.

The same idea connects the two pitches a chord keeps to the ones it gives up. The shared
instrument is [talbot-net.sub](../../patches/lib/talbot-net.sub).

## What the experiment tests

A **Euclidean rhythm** distributes attacks as evenly as possible around a
cycle. A **Tonnetz** maps harmonic relationships onto a lattice. Here,
neighbouring triads share an edge. The **Talbot effect** supplies the
model for splitting and refocusing a periodic pattern through phase changes.
See [prior work](#where-this-sits) and [the DSP sources](../attribution.md).

In this patch a turn of a chord changes which slots receive emphasis.
The testable claim is specific to the score and readout below. C and G
give the same low attacks, and Em reverses their positions around zero.
The probe checks that prediction. Whether earlier instruments combined
these techniques in the same way remains an open historical question.

## Play it

```sh
mise run build
./build/ratsnest render patches/fifth-mirror.patch -d 84s -o fifth-mirror.wav
./build/ratsnest render patches/etudes/talbot.patch -d 22s -o borrowed-downbeat.wav
./build/ratsnest render patches/other-staircase.patch -d 72s -o other-staircase.wav
python3 tools/probe_talbot.py
```

Edit the four rows of `lrpr` in [the score](../../patches/fifth-mirror.trk)
while playing. The numbers are moves. Each turns the triangle over its
shared edge and keeps two pitch classes. From minor the sign reverses.

| Move from C | Score | Next chord | Five low attacks | Upper change | Low attacks replaced |
|---|---:|---|---|---|---:|
| Start | 0 | C | C D E G A | — | — |
| R, relative | 0 | Am | C D E G A | G → A | 0 |
| L, leading-tone exchange | 1 | Em | D E G A B | C → B | 1 |
| P, parallel | −3 | Cm | C E♭ F G B♭ | E → E♭ | 3 |

One bar has twelve slots. The same address selects a sixteenth note in
3/4 and a semitone above C. B is one step before C on this circle. In
the ascending scan that small move carries the downbeat almost a whole
bar away. The chord names describe the accented pitch classes, regardless
of which note sounds first.

### Why two Euclidean clocks suffice

Let `f` count fifths from C to the **major pentatonic collection**.
The first clock puts five hits in twelve slots. The second gets a clock
edge only on those hits and accents three of the five. Both reset on
each bar. With ratsnest's rotation convention, the useful rotations are

```text
r = 8 + 5 f                         outer E(5,12)
s = floor(5 (r − 1) / 12) − 2 m     inner E(3,5)
m = 0 for major, 1 for relative minor
```

Increasing the outer rotation by five moves the sounding set forward
seven slots modulo twelve. Counting how many of its hits crossed the
bar line gives the correction in the inner rotation. The patch uses
`round(5r/12 − 7/8)` for the floor term. The possible fractional parts
are twelfths, so the rounding boundary lies between two of them.

For C, the inner rotations 2 and 0 select C E G and C E A. Other inner
rotations can give suspended chords. The score deliberately uses just
the major and relative minor choices. Each L R P R circuit takes a
major chord through four moves, for example C → Em → G → Gm → B♭.
The net shift is −2 fifths. Six circuits visit all 24 triads and return.

### What the Talbot bank contributes

Two [talbot](../reference/modules.md#talbot) modules start from identical strikes.
At spread 1/24 the twelve addresses have equal power 1/12. Each visit
changes the phase of one address in the first bank. A 13-slot `phrase`
reads twelve writes back so a held note needs zero additional turn.
The second bank is the reference. Compare their complex outputs.

| Role | Phase factor | Detector value, 3 × squared distance from reference |
|---|---|---:|
| Rest | 1 | 0 |
| Passing note | i | ½ |
| Chord tone | −1 | 1 |

The two thresholds are 0.30 and 0.75. At the writing spread the power
of either bank alone reveals none of this. Set the cable from `write`
to `ring.turn` to depth zero and start a **fresh** render of Fifth Mirror.
The Euclidean triggers still fire, but both banks cancel and the speakers
fall silent. A live reload keeps previous edits.

The shell taps measure change in detector value. R swaps two accents
with passing notes, giving ½ + ½. L removes one accent and adds one,
giving 1 + 1. P additionally exchanges two pairs of passing notes.
The total absolute change is **1, 2, 4** respectively. These are control
values for this encoding, independent of the resulting acoustic loudness.

### Why the answer runs backwards

Hold the phase factors `m[j]` still and change spread to zero. Completing
the square in the quadratic phase gives the following detector values on
the twelve addresses. The reference accounts for the subtraction of 1.

```text
weight[l] = 3 | (1/12) Σⱼ (m[j] − 1) exp(−2πi j l / 12) |²
```

Transposing the mask changes only the phase of its Fourier coefficients.
Inverting the pitches reflects the index, so minor exchanges slots
`l` and `−l mod 12`. The quarter turns matter. With only real factors
the power pattern would already be symmetric and the reversal inaudible.

| Time | Stored chord | Low slots, numbered from zero | Accents |
|---:|---|---|---|
| 62 s | C | 0 5 7 9 | 0 5 |
| 66 s | Em | 0 3 5 7 | 0 7 |
| 70 s | G | 0 5 7 9 | 0 5 |
| 74 s | Em | 0 3 5 7 | 0 7 |

This predicts the gates. The audio waveform, instrument tails and stereo
position can still differ. The probe compares all twelve detector values
before thresholding and reads the sounded gates independently.

## Inside the 48-mode instrument

For harmonic numbers 1 through 48, position `x` and spread `d` in cycles,
let `b[k] = exp(2πi (kx + k²d))`. The field is `z = Σ c[k] b[k] / 48`.
A strike sets `c[k] = conj(b[k])`. A turn of `a` cycles adds
`z (exp(2πi a) − 1) conj(b[k])` to each coefficient. The 48 positions
spaced 1/48 apart form an orthogonal basis at fixed spread. Only the
current component rotates, so their powers continue to sum to one after
a strike. This statement concerns the sampled field. The audible readout
uses its own oscillator phase, 1/k weighting and a Nyquist taper.

- **Borrowed Downbeat** holds the tuning at 110 Hz. The first split
  refocuses unchanged. A half turn on the next split moves the low pluck
  from 8 to 9 seconds. At 12 and 16 seconds the same power rhythm has
  respectively odd and even harmonics.
- **The Other Staircase** holds the tuning at 55 Hz. Given q equal,
  in-phase pulses at j/q, only multiples of q survive in the spectrum.
  To double q, turn the q original positions by −¼ at spread 1/(4q²).
  To triple q, turn them by −⅓ at 1/(3q²). Return to zero spread to
  hear the result. These recipes require the new count to divide 48.
  Reverse a step with the opposite angle at its original positions and
  spread. The [score](../../patches/other-staircase.trk) takes a different
  path down, leaving the A octaves for the third harmonic and its octaves.

## Where this sits

[Clough and Douthett](https://ehess.modelisationsavoirs.fr/atiam/biblio/Clough%26DouthettJMT-1991.pdf)
develop maximal evenness in pitch sets.
[Jason Yust, pp. 23–25](https://people.bu.edu/jyust/tonnetzTopologyRev.pdf#page=23)
connects cyclic timelines and Tonnetze, using a broader definition of
Euclidean rhythm that also admits reordered gaps. The closest precedent
for this harmonic construction is [Richard Plotkin, Example 32 and
§3.2.4](https://www.mtosmt.org/issues/mto.19.25.2/mto.19.25.2.plotkin.php).
He studies the 3 → 5 → 12 arrangement and distinguishes R within a
pentatonic collection from L between collections.

The [Rhythmicon](https://mtosmt.org/issues/mto.16.22.4/mto.16.22.4.rehding.php)
has a long-standing claim on the musical link between harmonics and
pulse counts. [Romero Cortés and colleagues, §4](https://onlinelibrary.wiley.com/doi/full/10.1002/lpor.201900176)
show how phase operations control pulse trains and frequency combs in
optics. See also [the implementation sources](../attribution.md).

The experiment here is the playable combination. In one patch you can
hear a pitch as an attack, hear how much emphasis it gained or lost, and
let the stored chord generate a rhythm after its clock has stopped writing.

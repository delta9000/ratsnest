# Sound quality: what the engine guarantees

A synthesizer can be correct (every module does what its reference says) and
still sound cheap: aliasing, clipping nobody asked for, a patch that sounds
different at 96 kHz, a fix that quietly changes last month's song. This page
explains how ratsnest guards against each of those, and where the limits
are. The numbers live in [Modules](../reference/modules.md); this is the why.

## Headroom is kept, not clipped

The graph runs in 32-bit float, and nothing inside it clamps to ±1. Sums can
exceed full scale, and a float WAV from `render` keeps that headroom. An
overload is something you can see in `--stats` and fix, not something
silently squared off.

Only two places clip. The live audio-device boundary in `play` clamps to ±1,
because a DAC cannot do anything else. And any `clipper`, `saturate` or
`limiter` you put in the patch clips, because you asked it to. If a render
peaks above 0 dBFS, the patch needs a limiter or lower levels. The engine
will not fix it for you, because a hidden clip is a sound you did not choose.

## True peak, not just sample peak

A DAC reconstructs a smooth waveform between samples, and that waveform can
overshoot the samples by 2 to 3 dB on a dense master. A limiter that only
watches sample peaks lets those overs through, and they clip in the listener's
converter or in a lossy encoder.

So `limiter` detects true peak by default: it estimates the reconstructed
waveform at 4× oversampling (ITU-R BS.1770-4 style) and holds it under the
threshold. `--stats` reports true peak (dBTP) beside sample peak, and the
shipped master chains end under 0 dBTP. Turn `true_peak` off only when the
limiter is an effect, not a safety net.

## Band-limited sources

Digital oscillators alias: a sawtooth's harmonics above Nyquist fold back as
inharmonic tones. ratsnest's `vco` reads saw, triangle and pulse from shared
Fourier-series tables whose highest partial stays below Nyquist at every
pitch, and morphs between tables so no harmonic pops in as pitch moves. Sine
is computed directly.

Hard sync resets the phase mid-cycle, which creates a step that a table
cannot fix. From its first sync, a `vco` draws ideal waveforms and smooths
every step with a minimum-phase BLEP placed at the sub-sample instant the
sync input crossed, which brings sync aliasing from about −15 dB down to near
−60 dB. Fast FM, PWM and phase modulation can still alias, because the
discontinuities they create are not predictable from the waveform alone.

## Oversampled nonlinearities

A waveshaper creates new harmonics, and those can alias too. The mastering
`clipper`, `saturate`, `overdrive` and the limiter's true-peak detector run
at 4× oversampling, by two polyphase allpass half-bands flat to 20 kHz that
take 99 dB off what a shape adds between 22 kHz and the 4× Nyquist. Their
`mix` blends dry and wet inside the oversampler, so a parallel blend stays
in phase (blending a delayed dry outside it notched 10 kHz by up to 30 dB),
and the hard `clipper` adds antiderivative anti-aliasing for the partials
past 4×. `drive` and `fold` offer a choice: `quality: raw`
(the default, no latency, may alias) or `quality: clean` (8× elliptic
oversampling and a four-sample latency). Raw is often the sound people want
from a folder; clean is there when it is not.

## The same patch at any sample rate

Modules are voiced at 48 kHz and sound the same at 44.1, 96 or any other
rate. This matters because `ratsnest.clap` runs at whatever rate the DAW
chooses. Times, corners and decays are in seconds and Hz, not samples. White
noise keeps its power per hertz, so the audible band is as loud at 96 kHz as
at 48 kHz. An impulse lasts one 48 kHz sample at any rate. Physical models
(`modal`, `string`) scale their damping by rate, so a struck bar decays in the
same time.

`tests/test_rate_invariance.cpp` holds this to 0.5 dB. The one thing that
does change is randomness: random sources draw different sequences at
different rates.

## Nothing changes by accident

The `render_baseline` test renders every native patch in `patches/` for 8
seconds and compares level and brightness, second by second, against
`tests/data/render-baseline.txt`, to 0.2 dB. A refactor that was meant to be
inaudible either is, or the test fails and names the patch that moved.

When a change is meant to move the sound (a bug fix, a better filter), the
baseline is rewritten in the same commit with `mise run baseline`, and the
commit says which patches moved and why. The history of what you hear is
then in `git log`.

Offline renders are deterministic: the same patch, options and seeds produce
the same bytes. Integer WAVs are dithered with a fixed seed so that holds for
`--bits 16` and `--bits 24` too. Hosted plugins are the exception: Surge XT,
for one, randomizes oscillator phase per note.

## Measure, then listen

`--stats` gives integrated loudness (LUFS), loudness range, true peak, RMS, DC,
brightness and a per-window timeline, and `--tap` gives the same for one part of the mix
without editing the patch. These catch clipping, a buried part, DC offset
and a section that drops out. They do not tell you whether it sounds good.
[Patch craft](patch-craft.md#measure-the-render-audition-the-music) has
the measuring habits that work, and
[Render and measure a patch](../how-to/render-and-measure.md) the commands.

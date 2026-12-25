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

Clipping happens where a format has no room above ±1: at the audio device in
`play`, and in the integer WAVs of `render --bits 16` and `--bits 24`. Beyond
that, only the modules whose job it is to clip, limit or saturate do so,
because you asked them to. If a render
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
`clipper`, `saturate`, `overdrive`, `tube` and `poweramp` run
at 4× oversampling, by two polyphase allpass half-bands flat to 20 kHz that
take 99 dB off what would fold back below 22 kHz. (`limiter` does not
shape the wave; it uses a separate 4× interpolator, only to find peaks.) In
the first three, the dry share of `mix` takes the same trip through the
oversampler, so a parallel blend stays in phase (blending in a delayed dry
notched 10 kHz by up to 30 dB),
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

`tests/test_rate_invariance.cpp` renders `modal`, `string`, `dust` and every
`noise` color at 44.1 and 96 kHz and holds them to 0.5 dB of the 48 kHz level
(0.75 dB for violet noise). Two things
do change. Random sources draw different sequences at different rates. And a
loop you build out of cables is shorter in time at a higher rate.

The cable that closes a loop reads the previous sample
([How a patch becomes sound](architecture.md#compiling-the-graph)), which is
21 µs at 48 kHz and 10 µs at 96 kHz. An echo loop or a trigger loop does not
notice. A tight audio loop does, because that sample is part of what sets
its pitch: a filter driven into howling by an inverted cable from its own
output measured 3139 Hz at 48 kHz and 4428 Hz at 96 kHz.

To make such a loop hold its pitch, give it a length in seconds that dwarfs
one sample. With a `delay { time: 5ms, feedback: 0, mix: 1, slew: 0 }` in the
same loop the two rates agreed to 3 cents (93.4 and 93.5 Hz); at 0.5 ms they
were 23 cents apart. The added time lowers the pitch, so tune the loop with
the delay in it. Better still, use feedback inside one module, which has no
extra sample: a `delay`'s own `feedback`, or the `res` of `svf` and `ladder`.
A 2 ms delay ringing at 0.98 stayed within 4 cents, against 9 cents for the
same loop closed by a cable, and a resonant `svf` at 800 Hz did not move.

## Nothing changes by accident

The `render_baseline` test renders every native patch in `patches/` for 8
seconds and compares level and brightness, second by second, against
`tests/data/render-baseline.txt`, to 0.2 dB. A refactor that was meant to be
inaudible either is, or the test fails and names the patch that moved. What
happens after the first 8 seconds, or only on channels past the first two,
is not covered.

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

# Add a module or change the engine

The checklist for a change to `src/`: a new module, a fix that changes how
something sounds, or a refactor. CI (`.github/workflows/ci.yml`) runs the
complexity check, a warnings-as-errors build with every test, the tests again
under ASan and UBSan, and a build and test without PipeWire. Each step below is
something one of those gates checks. The `live_smoke` test
(`tests/live_smoke.sh`) starts a private, headless PipeWire and checks that
`play` really sounds, hot-reloads, survives a bad save and takes MIDI from
another client; it is skipped on a machine without `pipewire`, `wireplumber`
and `pw-cat`, and CI installs them.

## 1. Decide that it should be a module

Modules are small and single-purpose, and cables compose them. Before adding
one, check whether a [recipe](recipes.md) or a
[subpatch](write-a-subpatch.md) already does the job. A new module should
add something cables cannot build, or replace a construction that is
fragile or expensive.

## 2. Write it

Each module is one file in `src/dsp/modules/`. Copy a short one, such as
`sh.cpp`. In outline:

```cpp
constexpr InputInfo kIns[] = {{"in", 0.f}, {"trig", 0.f}};
constexpr const char* kModes[] = {"sample", "track", nullptr};
constexpr ConfigInfo kCfg[] = {{"mode", kModes}};
constexpr OutputInfo kOuts[] = {{"out"}};

class Sh final : public Module {
  void init(double rate, const Config& cfg) override;  // allocate here
  void process(const float* ins, float* outs) override; // one sample
  void copy_state_from(const Module& other) override;   // hot-reload state
};

const ModuleInfo sh_info{"sh", kIns, kCfg, kOuts, &make};
```

Then declare `extern const ModuleInfo sh_info;` in `src/dsp/modules.h` and
add `&sh_info` to the registry in `src/dsp/registry.cpp`. The build picks up
new `.cpp` files on its own. If every output is a control signal (a gate, a
pitch, an envelope), also add the name to `kControls` in `src/graph/tap.cpp`,
so `render --tap` prints its values, and to the list under `--tap` in
[`docs/reference/cli.md`](../reference/cli.md#render); no test catches this one.

The rules that matter here:

- **`process()` never allocates, locks or does I/O**, and nor does anything
  it calls. Allocate in `init()`. `tests/test_rt_alloc.cpp` plays every
  patch in `patches/` and fails on any allocation on the audio thread, so
  the demo patch from step 4 is what puts your module under that check.
- **Follow the signal conventions.** Audio and bipolar CV ±1, unipolar 0..1,
  pitch in v/oct with A3 = 0, gates rising through 0.5
  ([Signal conventions](../reference/patch-syntax.md#signal-conventions)).
- **Declare units** for inputs that measure something: `in_hz`, `in_secs`,
  `in_bpm`, `in_voct` from `src/dsp/module.h`. Mark an input discrete
  (`{"name", 0.f, false}`) when a ramp between two values would be wrong,
  such as a step address, a count or a reset; a reload then jumps it rather
  than gliding. `./build/ratsnest describe <module>` shows each input's
  `glide`: `tracker.clock` and `piano.gate` are discrete, most gates glide.
- **Spell ports as the newer modules do:** the pitch input is `voct`
  (`in_voct("voct", 0.f)`), as on `alloc`'s outputs and every instrument, and
  stereo ports are `in_l`/`in_r` and `out_l`/`out_r`. Older modules that say
  `v_oct` keep it, since renaming breaks patches. `tests/test_surface.cpp`
  checks the pitch input.
- **Express times and frequencies in seconds and Hz,** not samples, so the
  module sounds the same at every rate. `tests/test_rate_invariance.cpp`
  checks only the modules it names; add yours if it has a filter, a decay or
  noise.
- **Recover from bad input.** NaN, infinity or a huge value on an input may
  not stay in the module's state. `tests/test_module_hostile.cpp` tries it on
  every registered module, and `tests/test_reload_random.cpp` reloads each one
  between random settings. `sanitize` and `sanitize_clamp` in
  `src/dsp/mastering.h` do the usual cleaning.
- **Implement `copy_state_from`** for anything a listener would hear reset
  on a reload: phases, filter memory, envelope stage, buffers.

## 3. Test it

Add `tests/test_<module>.cpp` with doctest cases that drive the module
directly (see `tests/test_sh.cpp`). Measure the behavior the reference will
claim: frequency response, timing, levels, edge cases. Then:

```sh
mise run test          # build and every test
mise run test-san      # the same under ASan + UBSan
```

`mise run test` fails in `test_docs.cpp` until step 4 is done, and in
`render_baseline` from the demo patch until step 6.

## 4. Document it

- Add a `` ## `name` `` section to
  [`docs/reference/modules.md`](../reference/modules.md) and name the module
  in the Quick palette table. `tests/test_docs.cpp` fails if either is
  missing.
- Add a recipe to [`docs/how-to/recipes.md`](recipes.md) if it is used in
  combination with others.
- Add a short demo patch in `patches/`. Every `.patch` and `.sub` there is
  checked by ctest, and each `.patch` joins the render baseline.

## 5. Record where the idea came from

If the algorithm is adapted from a paper, a product or someone's code,
record the primary source and license before you write it. Add a comment at
the implementation and an entry in [`docs/attribution.md`](../attribution.md),
and copy any required notice into `THIRD_PARTY_NOTICES.md`. Never copy code
whose license is absent, unclear or incompatible with MIT. `CLAUDE.md` has
the full rule.

## 6. Hold the render baseline

```sh
mise run test
```

The `render_baseline` test renders every patch and compares it with
`tests/data/render-baseline.txt` to 0.2 dB. It hears only 8 seconds, so
`unit_song_notes` compares every song's whole note list and length with
`tests/data/song-notes.txt`. If it fails and the change was
not meant to change the sound, it found a bug. If it was meant to (or you
added a patch), rewrite the baseline and commit it with the change, naming
the patches that moved and why:

```sh
mise run baseline
```

## 7. Hold the complexity ceilings

```sh
mise run complexity
mise run complexity -- --hotspots   # functions past the limits
```

`docs/complexity.json` has two ceilings. `core` counts decisions in the
language, graph, engine and tracker reader. `surface` counts modules, inputs and
configs, and `tests/test_surface.cpp` holds it. Past either, simplify or
remove something in the same change. Raising a ceiling is the owner's decision:
ask first, and say why in the commit. A function over 80 lines or with
cyclomatic complexity over 15 is a hotspot and costs ten points.

A stumble in writing patches is fixed first in the docs or a skill, or by
removing what trips people, and only then in code. New tracker notation needs a
shipped song that uses it.

## 8. Commit

Conventional prefixes (`feat:`, `fix:`, `test:`, `docs:`, `chore:`), and the
docs in the same commit as the behavior they describe. Run
`mise run check-all` if you touched patches, and `mise run ci` for the
warnings-as-errors, sanitizer and PipeWire-free builds that CI runs.

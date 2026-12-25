#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>
#include "dsp/modules.h"
#include "io/wav.h"

using namespace ms::dsp;

namespace {
std::filesystem::path write_fixture(const char* name, const std::vector<float>& mono,
                                    int rate) {
  auto path = std::filesystem::temp_directory_path() / name;
  REQUIRE(ms::io::write_wav_f32(path.string(), mono.data(), mono.size(), 1, rate));
  return path;
}

std::unique_ptr<Module> make_sampler(const std::string& file, const char* loop = "off",
                                     double rate = 48000.0, double slices = 1.0,
                                     const char* play = "trig") {
  const ModuleInfo* info = find_module("sampler");
  REQUIRE(info != nullptr);
  auto m = info->create();
  Config cfg;
  cfg.push_back({"file", ConfigValue{file, 0.0, {}, false}});
  cfg.push_back({"loop", ConfigValue{std::string(loop), 0.0, {}, false}});
  cfg.push_back({"slices", ConfigValue{{}, slices, {}, true}});
  cfg.push_back({"play", ConfigValue{std::string(play), 0.0, {}, false}});
  m->init(rate, cfg);
  return m;
}
}  // namespace

TEST_CASE("sampler: metadata") {
  const ModuleInfo* info = find_module("sampler");
  REQUIRE(info != nullptr);
  REQUIRE(info->inputs.size() == 5);
  CHECK(std::string(info->inputs[0].name) == "trig");
  CHECK(std::string(info->inputs[1].name) == "pitch");
  CHECK(std::string(info->inputs[2].name) == "level");
  CHECK(std::string(info->inputs[3].name) == "start");
  CHECK(std::string(info->inputs[4].name) == "reverse");
  REQUIRE(info->configs.size() == 4);
  CHECK(std::string(info->configs[0].name) == "file");
  CHECK(std::string(info->configs[1].name) == "loop");
  CHECK(std::string(info->configs[2].name) == "slices");
  CHECK(std::string(info->configs[3].name) == "play");
  REQUIRE(info->outputs.size() == 4);
  CHECK(std::string(info->outputs[0].name) == "out");
  CHECK(std::string(info->outputs[1].name) == "eos");
  CHECK(std::string(info->outputs[2].name) == "out_l");
  CHECK(std::string(info->outputs[3].name) == "out_r");
}

TEST_CASE("sampler: plays a mono buffer once and emits eos at the end") {
  auto path = write_fixture("ratsnest_ramp.wav", {0.1f, 0.2f, 0.3f, 0.4f}, 48000);
  auto m = make_sampler(path.string(), "off");
  float ins[5] = {0.0f, 0.0f, 1.0f};  // trig, pitch, level
  float outs[4];
  float got[300], eos[300];
  for (size_t i = 0; i < 300; ++i) {
    m->process(ins, outs);
    got[i] = outs[0];
    eos[i] = outs[1];
  }
  std::filesystem::remove(path);
  CHECK(got[0] == doctest::Approx(0.1f));
  CHECK(got[1] == doctest::Approx(0.2f));
  CHECK(got[2] == doctest::Approx(0.3f));
  CHECK(got[3] == doctest::Approx(0.4f));
  CHECK(eos[3] == doctest::Approx(1.0f));  // eos on the sample that finishes
  CHECK(eos[4] == doctest::Approx(0.0f));
  // Stopped: the end-of-file step slews to silence over 5 ms (240 samples).
  CHECK(got[4] == doctest::Approx(0.4f));
  for (size_t i = 5; i < 300; ++i) CHECK(got[i] <= got[i - 1]);
  CHECK(got[4 + 240] == doctest::Approx(0.0f));
  CHECK(got[299] == 0.0f);
}

TEST_CASE("sampler: loop wraps around") {
  std::vector<float> ramp(1000);
  for (size_t i = 0; i < ramp.size(); ++i) ramp[i] = 0.1f + 0.0003f * static_cast<float>(i);
  auto path = write_fixture("ratsnest_loop.wav", ramp, 48000);
  auto m = make_sampler(path.string(), "on");
  float ins[5] = {0.0f, 0.0f, 1.0f};
  float outs[4];
  std::vector<float> got(1600);
  for (float& g : got) {
    m->process(ins, outs);
    g = outs[0];
  }
  std::filesystem::remove(path);
  for (size_t i = 0; i < 1000; ++i) CHECK(got[i] == doctest::Approx(ramp[i]));
  // Wrapped back to the start: the seam's ~0.3 step down is slewed out over
  // 5 ms (240 samples) instead of cut, then the buffer plays exactly again.
  float max_step = 0.0f;
  for (size_t i = 1000; i < 1300; ++i) max_step = std::max(max_step, std::abs(got[i] - got[i - 1]));
  CHECK(max_step < 0.3f / 240.0f + 0.0004f);
  for (size_t i = 1250; i < 1600; ++i) CHECK(got[i] == doctest::Approx(ramp[i - 1000]));
}

TEST_CASE("sampler: +1 v/oct pitch doubles playback rate") {
  auto path = write_fixture("ratsnest_pitch.wav", {0.1f, 0.2f, 0.3f, 0.4f}, 48000);
  auto m = make_sampler(path.string(), "off");
  float ins[5] = {0.0f, 1.0f, 1.0f};  // pitch +1 octave
  float outs[4];
  float got[300], eos[3];
  for (size_t i = 0; i < 300; ++i) {
    m->process(ins, outs);
    got[i] = outs[0];
    if (i < 3) eos[i] = outs[1];
  }
  std::filesystem::remove(path);
  CHECK(got[0] == doctest::Approx(0.1f));  // pos 0
  CHECK(got[1] == doctest::Approx(0.3f));  // pos 2 (step of 2)
  CHECK(eos[1] == doctest::Approx(1.0f));  // pos 4 -> end
  CHECK(got[299] == doctest::Approx(0.0f));  // stopped (after the slew)
}

TEST_CASE("sampler: level scales output") {
  auto path = write_fixture("ratsnest_level.wav", {0.8f, 0.8f}, 48000);
  auto m = make_sampler(path.string(), "off");
  float ins[5] = {0.0f, 0.0f, 0.5f};  // half level
  float outs[4];
  m->process(ins, outs);
  std::filesystem::remove(path);
  CHECK(outs[0] == doctest::Approx(0.4f));
}

TEST_CASE("sampler: trig rising edge restarts from the beginning") {
  auto path = write_fixture("ratsnest_trig.wav", {0.1f, 0.2f, 0.3f, 0.4f}, 48000);
  auto m = make_sampler(path.string(), "off");
  float ins[5] = {0.0f, 0.0f, 1.0f};
  float outs[4];
  m->process(ins, outs);  // 0.1
  m->process(ins, outs);  // 0.2
  ins[0] = 1.0f;          // trig high -> rising edge
  m->process(ins, outs);
  std::filesystem::remove(path);
  // Restarted at the beginning (0.1) while the old voice (at 0.3) fades.
  CHECK(outs[0] == doctest::Approx(0.1f + 0.3f));
}

TEST_CASE("sampler: missing file is silent, not a crash") {
  auto m = make_sampler("/nonexistent/nope.wav", "off");
  float ins[5] = {1.0f, 0.0f, 1.0f};
  float outs[4] = {9.0f, 9.0f};
  for (size_t i = 0; i < 10; ++i) m->process(ins, outs);
  CHECK(outs[0] == doctest::Approx(0.0f));
  CHECK(outs[1] == doctest::Approx(0.0f));
}

TEST_CASE("sampler: retrigger crossfades the old voice out instead of cutting") {
  std::vector<float> tone(48000);
  for (size_t i = 0; i < tone.size(); ++i)
    tone[i] = std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(i) / 48000.0f);
  auto path = write_fixture("ratsnest_retrig.wav", tone, 48000);
  auto m = make_sampler(path.string(), "off");
  float ins[5] = {0.0f, 0.0f, 1.0f};
  float outs[4], prev = 0.0f, steady = 0.0f, event = 0.0f;
  for (size_t i = 0; i < 4800; ++i) {
    ins[0] = i >= 2455 ? 1.0f : 0.0f;  // retrigger near a crest
    m->process(ins, outs);
    const float step = std::abs(outs[0] - prev);
    if (i > 0 && i < 2455) {
      steady = std::max(steady, step);
      CHECK(outs[0] == doctest::Approx(tone[i]));  // untouched before the event
    }
    if (i >= 2455 && i < 2455 + 240) event = std::max(event, step);
    if (i >= 2455 + 240) CHECK(outs[0] == doctest::Approx(tone[i - 2455]));
    prev = outs[0];
  }
  std::filesystem::remove(path);
  CHECK(steady == doctest::Approx(0.0288f).epsilon(0.02));
  CHECK(event < 1.5f * steady);  // a hard cut stepped by ~1 here
}

namespace {
// Amplitude of the f-Hz component of x (Goertzel, normalized to a sine's peak).
double tone(const std::vector<float>& x, double f, double rate) {
  const double w = 2.0 * 3.14159265358979323846 * f / rate, c = 2.0 * std::cos(w);
  double s1 = 0.0, s2 = 0.0;
  for (float v : x) {
    const double s0 = v + c * s1 - s2;
    s2 = s1;
    s1 = s0;
  }
  return std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / (static_cast<double>(x.size()) / 2.0);
}

std::vector<float> play(const std::string& file, float pitch, size_t skip, size_t n,
                        double rate = 48000.0) {
  auto m = make_sampler(file, "on", rate);
  float ins[5] = {0.0f, pitch, 1.0f}, outs[4];
  std::vector<float> got;
  for (size_t i = 0; i < skip + n; ++i) {
    m->process(ins, outs);
    if (i >= skip) got.push_back(outs[0]);
  }
  return got;
}
}  // namespace

TEST_CASE("sampler: pitching up does not fold partials back below Nyquist") {
  // A 15 kHz partial an octave up is 30 kHz: above Nyquist, it must vanish,
  // not fold to 18 kHz. A 3 kHz partial must land at 6 kHz at full level.
  const auto sine = [](double f) {
    std::vector<float> d(48000);
    for (size_t i = 0; i < d.size(); ++i)
      d[i] = static_cast<float>(0.4 * std::sin(2.0 * 3.14159265358979323846 * f *
                                               static_cast<double>(i) / 48000.0));
    return d;
  };
  const auto high = sine(15000.0), low = sine(3000.0);
  auto hp = write_fixture("ratsnest_alias_hi.wav", high, 48000);
  auto lp = write_fixture("ratsnest_alias_lo.wav", low, 48000);
  constexpr double kFloor = 0.4 * 0.01;  // -40 dB under the partial
  CHECK(tone(play(hp.string(), 1.0f, 2000, 4800), 18000.0, 48000.0) < kFloor);
  CHECK(tone(play(lp.string(), 1.0f, 2000, 4800), 6000.0, 48000.0) ==
        doctest::Approx(0.4).epsilon(0.03));
  // Between octaves the crossfade still suppresses the fold:
  // 15 kHz x 2^1.5 = 42.4 kHz would fold to 5.6 kHz.
  CHECK(tone(play(hp.string(), 1.5f, 2000, 4800), 48000.0 - 15000.0 * std::exp2(1.5),
             48000.0) < kFloor);
  CHECK(tone(play(lp.string(), 1.5f, 2000, 4800), 3000.0 * std::exp2(1.5), 48000.0) ==
        doctest::Approx(0.4).epsilon(0.05));
  // Unpitched playback is untouched: level 0 is the file itself.
  const auto same = play(hp.string(), 0.0f, 0, 64);
  for (size_t i = 0; i < same.size(); ++i) CHECK(same[i] == doctest::Approx(high[i]));
  // A 96 kHz file at a 48 kHz engine is a step of 2 at pitch 0, decimated
  // too: its 30 kHz partial (15 kHz in samples) would fold to 18 kHz.
  auto fast = write_fixture("ratsnest_alias96.wav", high, 96000);
  CHECK(tone(play(fast.string(), 0.0f, 2000, 4800), 18000.0, 48000.0) < kFloor);
  for (const auto& f : {hp, lp, fast}) std::filesystem::remove(f);
}

TEST_CASE("sampler: an edit that makes it playable starts it without a trig") {
  auto path = write_fixture("ratsnest_edit.wav", std::vector<float>(1000, 0.5f), 48000);
  auto shorter = write_fixture("ratsnest_edit_short.wav", std::vector<float>(100, 0.5f), 48000);
  const float ins[5] = {0.0f, 0.0f, 1.0f};
  auto after = [&](const std::string& f0, const char* loop0, const std::string& f1,
                   const char* loop1) {
    auto a = make_sampler(f0, loop0), b = make_sampler(f1, loop1);
    float outs[4];
    for (int i = 0; i < 2500; ++i) a->process(ins, outs);
    b->copy_state_from(*a);
    for (int i = 0; i < 500; ++i) b->process(ins, outs);
    return outs[0];
  };
  const std::string p = path.string();
  CHECK(after("missing.wav", "on", p, "on") == doctest::Approx(0.5f));  // file name fixed
  CHECK(after(p, "off", p, "on") == doctest::Approx(0.5f));             // loop turned on
  CHECK(after(p, "on", shorter.string(), "on") == doctest::Approx(0.5f));
  CHECK(after(p, "off", p, "off") == 0.0f);  // a finished one-shot stays finished
  std::filesystem::remove(path);
  std::filesystem::remove(shorter);
}

namespace {
// A 9600-frame ramp 0..0.96: every frame names its own position.
std::filesystem::path ramp_file() {
  std::vector<float> x(9600);
  for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<float>(i) * 1e-4f;
  return write_fixture("ratsnest_slices.wav", x, 48000);
}
// Triggers `m` at `start`, then runs `n` samples.
std::vector<float> hit(Module& m, float start, int n) {
  float ins[5] = {0.0f, 0.0f, 1.0f, start}, outs[4];
  std::vector<float> y;
  for (int i = 0; i < n; ++i) {
    m.process(ins, outs);
    y.push_back(outs[0]);
    ins[0] = i == 0 ? 1.0f : 0.0f;
  }
  return y;
}
}  // namespace

TEST_CASE("sampler: start picks a slice, on its exact frame, and stops at its end") {
  auto m = make_sampler(ramp_file().string(), "off", 48000.0, 32);
  CHECK(hit(*m, 0.0f, 1)[0] == 0.0f);  // a chopped file waits for its trig
  const auto y = hit(*m, 10.0f, 700);
  // Slice 10 of 32 is frames 3000..3299; past the 5 ms slew it is the file.
  CHECK(y[1 + 250] == doctest::Approx(0.3250f));
  CHECK(y[1 + 299] == doctest::Approx(0.3299f));
  CHECK(y[1 + 299 + 260] == 0.0f);
  // A slice number a rounding error short is still that slice.
  CHECK(hit(*m, 9.99999f, 300)[1 + 250] == doctest::Approx(0.3250f));
  CHECK(std::abs(hit(*m, 40.0f, 600)[599]) < 1e-3f);  // past the end: nothing
  auto loop = make_sampler(ramp_file().string(), "on", 48000.0, 32);
  CHECK(std::abs(hit(*loop, 40.0f, 600)[599]) < 1e-3f);  // looping or not
  CHECK(hit(*loop, 31.0f, 600)[599] > 0.9f);
}

TEST_CASE("sampler: slices played in order are the file") {
  auto m = make_sampler(ramp_file().string(), "off", 48000.0, 32);
  float ins[5] = {0.0f, 0.0f, 1.0f, 0.0f}, outs[4];
  m->process(ins, outs);
  for (int i = 0; i < 9600; ++i) {
    ins[0] = i % 300 == 0 ? 1.0f : 0.0f;
    ins[3] = static_cast<float>(i / 300);
    m->process(ins, outs);
    REQUIRE(std::abs(outs[0] - static_cast<float>(i) * 1e-4f) < 3e-4f);
  }
}

TEST_CASE("sampler: start on a whole file is a fraction of it, read at load too") {
  auto m = make_sampler(ramp_file().string());
  float ins[5] = {0.0f, 0.0f, 1.0f, 0.5f}, outs[4];
  for (int i = 0; i < 1000; ++i) m->process(ins, outs);
  CHECK(outs[0] == doctest::Approx(0.4800f + 0.0999f));
  auto l = make_sampler(ramp_file().string(), "on", 48000.0, 4);
  const auto y = hit(*l, 1.0f, 1 + 2 * 2400 + 500);  // loops inside slice 1
  CHECK(y.back() == doctest::Approx(0.24f + 0.0499f));
}

TEST_CASE("sampler: play: gate sounds only under a high trig, looped or not") {
  auto path = write_fixture("ratsnest_gate.wav", std::vector<float>(1000, 0.5f), 48000);
  float ins[5] = {0.0f, 0.0f, 1.0f}, outs[4];
  auto run = [&](Module& m, float trig, int n) {
    ins[0] = trig;
    float eos = 0.0f;
    for (int i = 0; i < n; ++i) m.process(ins, outs), eos += outs[1];
    return eos;
  };
  auto m = make_sampler(path.string(), "on", 48000.0, 1.0, "gate");
  run(*m, 0.0f, 100);
  CHECK(outs[0] == 0.0f);  // waits at load
  run(*m, 1.0f, 4500);
  CHECK(outs[0] == doctest::Approx(0.5f));  // held: loops on
  run(*m, 0.0f, 120);
  CHECK(outs[0] == doctest::Approx(0.25f));  // half way through the 5 ms fade
  // A new note in the fade starts at full level over what is left of the old.
  run(*m, 1.0f, 1);
  CHECK(outs[0] == doctest::Approx(0.75f));
  run(*m, 1.0f, 200);
  CHECK(outs[0] == doctest::Approx(0.5f));
  CHECK(run(*m, 0.0f, 240) == 0.0f);  // a release is not an end of file
  CHECK(outs[0] == 0.0f);
  // A reload mid-fade carries the fade on.
  run(*m, 1.0f, 500);
  run(*m, 0.0f, 120);
  auto n = make_sampler(path.string(), "on", 48000.0, 1.0, "gate");
  n->copy_state_from(*m);
  run(*n, 0.0f, 1);
  CHECK(outs[0] == doctest::Approx(0.5f * 119.0f / 240.0f));
  run(*n, 0.0f, 200);
  CHECK(outs[0] == 0.0f);
  // Fixing the file name starts it only while the gate is held.
  for (float trig : {0.0f, 1.0f}) {
    auto a = make_sampler("missing.wav", "on", 48000.0, 1.0, "gate");
    auto b = make_sampler(path.string(), "on", 48000.0, 1.0, "gate");
    run(*a, trig, 10);
    b->copy_state_from(*a);
    run(*b, trig, 300);
    CHECK(outs[0] == doctest::Approx(0.5f * trig));
  }
  // A one-shot that reaches its end under the gate still says so.
  auto one = make_sampler(path.string(), "off", 48000.0, 1.0, "gate");
  CHECK(run(*one, 1.0f, 2000) == 1.0f);
  std::filesystem::remove(path);
}

TEST_CASE("sampler: reverse is the file, or its slice, from the end") {
  const std::string file = ramp_file().string();
  float outs[4];
  auto whole = make_sampler(file);
  float ins[5] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f};
  for (int i = 0; i < 9600; ++i) {
    whole->process(ins, outs);
    REQUIRE(outs[0] == doctest::Approx(static_cast<float>(9599 - i) * 1e-4f));
    REQUIRE(outs[1] == (i == 9599 ? 1.0f : 0.0f));
    ins[4] = 0.0f;  // read when the note starts, not after
  }
  // Slice 10 of 32, frames 3299 down to 3000, looping within it.
  auto m = make_sampler(file, "on", 48000.0, 32);
  float hit[5] = {1.0f, 0.0f, 1.0f, 10.0f, 1.0f};
  std::vector<float> y;
  for (int i = 0; i < 700; ++i) {
    m->process(hit, outs);
    y.push_back(outs[0]);
    if (i == 280) {  // a reload keeps the direction
      auto n = make_sampler(file, "on", 48000.0, 32);
      n->copy_state_from(*m);
      m = std::move(n);
    }
  }
  CHECK(y[250] == doctest::Approx(0.3299f - 0.0250f));
  CHECK(y[299] == doctest::Approx(0.3000f));
  CHECK(y[300 + 250] == doctest::Approx(0.3299f - 0.0250f));
  CHECK(std::abs(y[300] - y[299]) < 3e-4f);  // the seam is slewed
  // Fractional steps, below frame 0 and past unity, mirror the forward read.
  for (float pitch : {-0.3f, 0.7f, 2.2f}) {
    CAPTURE(pitch);
    std::vector<float> tone(9600), turned(9600);
    for (size_t i = 0; i < tone.size(); ++i)
      turned[9599 - i] = tone[i] = std::sin(static_cast<float>(i * i) * 5e-6f);
    auto pa = write_fixture("ratsnest_rev_a.wav", tone, 48000);
    auto pb = write_fixture("ratsnest_rev_b.wav", turned, 48000);
    auto a = make_sampler(pa.string()), b = make_sampler(pb.string());
    float ra[5] = {0.0f, pitch, 1.0f, 0.0f, 1.0f}, fb[5] = {0.0f, pitch, 1.0f, 0.0f, 0.0f}, ob[4];
    float worst = 0.0f;
    for (int i = 0; i < 12000; ++i) {
      a->process(ra, outs);
      b->process(fb, ob);
      // Decimated levels sit on even frames and hold the last one, so above
      // unity the first few samples differ more, and the rest a little.
      if (pitch < 0.0f || i >= 8) worst = std::max(worst, std::abs(outs[0] - ob[0]));
    }
    CHECK(worst < (pitch > 0.0f ? 0.02f : 1e-5f));
    std::filesystem::remove(pa);
    std::filesystem::remove(pb);
  }
}

TEST_CASE("sampler: a retrigger the other way crossfades from where the voice was") {
  auto m = make_sampler(ramp_file().string());
  float ins[5] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f}, outs[4];
  for (int i = 0; i < 1000; ++i) m->process(ins, outs);
  ins[0] = ins[4] = 1.0f;
  m->process(ins, outs);
  CHECK(outs[0] == doctest::Approx(0.9599f + 0.1000f));
  m->process(ins, outs);
  CHECK(outs[0] == doctest::Approx(0.9598f + 0.1001f * 239.0f / 240.0f));
}

TEST_CASE("sampler: out_l and out_r are the file's sides, out their mono mix") {
  std::vector<float> lr(2 * 2000);
  for (size_t i = 0; i < 2000; ++i) {
    lr[2 * i] = 0.3f * std::sin(static_cast<float>(i) * 0.05f);
    lr[2 * i + 1] = 0.6f * std::sin(static_cast<float>(i) * 0.031f + 1.0f);
  }
  const auto path = (std::filesystem::temp_directory_path() / "ratsnest_stereo.wav").string();
  REQUIRE(ms::io::write_wav_f32(path, lr.data(), 2000, 2, 48000));
  auto m = make_sampler(path);
  float ins[5] = {0.0f, 0.0f, 0.5f}, outs[4];
  for (size_t i = 0; i < 2000; ++i) {
    if (i == 700) {
      auto n = make_sampler(path);
      n->copy_state_from(*m);
      m = std::move(n);
    }
    m->process(ins, outs);
    REQUIRE(outs[0] == (lr[2 * i] + lr[2 * i + 1]) / 2.0f * 0.5f);
    REQUIRE(outs[2] == doctest::Approx(0.5f * lr[2 * i]).epsilon(1e-4));
    REQUIRE(outs[3] == doctest::Approx(0.5f * lr[2 * i + 1]).epsilon(1e-4));
  }
  float prev_l = outs[2], prev_r = outs[3];  // the end slews out on both sides
  for (int i = 0; i < 250; ++i) {
    m->process(ins, outs);
    CHECK(std::abs(outs[2] - prev_l) < 0.01f);
    CHECK(std::abs(outs[3] - prev_r) < 0.01f);
    prev_l = outs[2], prev_r = outs[3];
  }
  CHECK(outs[2] == 0.0f);
  CHECK(outs[3] == 0.0f);
  std::filesystem::remove(path);

  auto mono = make_sampler(ramp_file().string());
  for (int i = 0; i < 100; ++i) mono->process(ins, outs);
  CHECK(outs[0] > 0.0f);
  CHECK(outs[2] == outs[0]);
  CHECK(outs[3] == outs[0]);
}

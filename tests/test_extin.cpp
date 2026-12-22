#include <doctest/doctest.h>
#include <string>
#include <vector>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
std::unique_ptr<Module> make_extin() {
  const ModuleInfo* info = find_module("extin");
  REQUIRE(info != nullptr);
  auto m = info->create();
  m->init(48000.0, {});
  return m;
}
}  // namespace

TEST_CASE("extin: metadata opts into audio capture") {
  const ModuleInfo* info = find_module("extin");
  REQUIRE(info != nullptr);
  CHECK(info->wants_audio_in == true);
  CHECK(info->inputs.size() == 0);
  REQUIRE(info->outputs.size() == 1);
  CHECK(std::string(info->outputs[0].name) == "out");
}

TEST_CASE("extin: emits captured samples in order, silence on underrun") {
  auto m = make_extin();
  const float chunk[3] = {0.1f, 0.2f, 0.3f};
  m->on_audio_in(chunk, 3);

  float outs[1];
  m->process(nullptr, outs);
  CHECK(outs[0] == doctest::Approx(0.1f));
  m->process(nullptr, outs);
  CHECK(outs[0] == doctest::Approx(0.2f));
  m->process(nullptr, outs);
  CHECK(outs[0] == doctest::Approx(0.3f));
  m->process(nullptr, outs);
  CHECK(outs[0] == doctest::Approx(0.0f));  // ring empty -> silence
}

TEST_CASE("extin: outputs silence when no audio has been delivered (offline)") {
  auto m = make_extin();
  float outs[1] = {9.0f};
  for (int i = 0; i < 100; ++i) {
    m->process(nullptr, outs);
    CHECK(outs[0] == doctest::Approx(0.0f));
  }
}

TEST_CASE("extin: copy_state_from preserves pending samples across reload") {
  auto a = make_extin();
  const float c[2] = {0.5f, -0.5f};
  a->on_audio_in(c, 2);

  auto b = make_extin();
  b->copy_state_from(*a);
  float outs[1];
  b->process(nullptr, outs);
  CHECK(outs[0] == doctest::Approx(0.5f));
  b->process(nullptr, outs);
  CHECK(outs[0] == doctest::Approx(-0.5f));
}

TEST_CASE("extin: the delay left by a playback stall drains away") {
  auto m = make_extin();
  // A ramp, so an output's distance from the newest input is the delay.
  int fed = 0;
  const auto feed = [&](int n) {
    for (int i = 0; i < n; ++i) {
      const float x = static_cast<float>(fed++) * 1e-6f;
      m->on_audio_in(&x, 1);
    }
  };
  float out[1];
  const auto play = [&](int blocks) {
    for (int b = 0; b < blocks; ++b) {
      feed(256);
      for (int i = 0; i < 256; ++i) m->process(nullptr, out);
    }
    return static_cast<float>(fed) - out[0] * 1e6f;  // frames behind
  };
  CHECK(play(1000) < 5.0f);  // over 5 s in step: nothing to skip, no added delay
  feed(3000);                // playback stalled while capture went on
  CHECK(play(10) > 2900.0f);
  CHECK(play(1000) < 260.0f);  // down to the 5 ms kept for jitter
}

TEST_CASE("extin: holds a whole block of the largest size") {
  auto m = make_extin();
  std::vector<float> in(8192, 0.25f);
  in[0] = 0.75f;
  m->on_audio_in(in.data(), in.size());
  float out[1];
  m->process(nullptr, out);
  CHECK(out[0] == 0.75f);
}

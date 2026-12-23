#include <cmath>
#include <doctest/doctest.h>
#include <string>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
struct FuncRig {
  std::unique_ptr<Module> module;
  float ins[4] = {0.0f, 0.0f, 0.01f, 0.02f};  // trig, in, rise, fall

  explicit FuncRig(const char* curve = "lin", const char* cycle = "off") {
    const ModuleInfo* info = find_module("func");
    REQUIRE(info != nullptr);
    module = info->create();
    Config cfg;
    cfg.push_back({"curve", ConfigValue{curve, 0, {}, false}});
    cfg.push_back({"cycle", ConfigValue{cycle, 0, {}, false}});
    module->init(1000.0, cfg);
  }

  void tick(float (&out)[3]) { module->process(ins, out); }

  void trigger(float (&out)[3]) {
    ins[0] = 1.0f;
    tick(out);
    ins[0] = 0.0f;
  }
};
}  // namespace

TEST_CASE("function generator honors rise and fall times") {
  FuncRig func;
  float out[3];
  func.trigger(out);
  CHECK(out[0] == doctest::Approx(0.1f));
  for (int i = 1; i < 10; ++i) func.tick(out);
  CHECK(out[0] == doctest::Approx(1.0f));
  CHECK(out[1] == doctest::Approx(1.0f));
  CHECK(out[2] == doctest::Approx(0.0f));

  for (int i = 0; i < 20; ++i) func.tick(out);
  CHECK(out[0] == doctest::Approx(0.0f));
  CHECK(out[2] == doctest::Approx(1.0f));
}

TEST_CASE("function completion outputs are one-sample pulses") {
  FuncRig func;
  float out[3];
  func.trigger(out);
  for (int i = 1; i < 10; ++i) func.tick(out);
  REQUIRE(out[1] == doctest::Approx(1.0f));
  func.tick(out);
  CHECK(out[1] == doctest::Approx(0.0f));
  for (int i = 1; i < 20; ++i) func.tick(out);
  REQUIRE(out[2] == doctest::Approx(1.0f));
  func.tick(out);
  CHECK(out[2] == doctest::Approx(0.0f));
}

TEST_CASE("function curves shape progress without changing timing") {
  FuncRig linear("lin");
  FuncRig exponential("exp");
  FuncRig logarithmic("log");
  float lin[3], exp[3], log[3];
  linear.trigger(lin);
  exponential.trigger(exp);
  logarithmic.trigger(log);
  for (int i = 1; i < 5; ++i) {
    linear.tick(lin);
    exponential.tick(exp);
    logarithmic.tick(log);
  }
  CHECK(exp[0] > lin[0]);  // convex RC rise
  CHECK(log[0] > lin[0]);
  for (int i = 5; i < 10; ++i) {
    linear.tick(lin);
    exponential.tick(exp);
    logarithmic.tick(log);
  }
  CHECK(lin[0] == doctest::Approx(1.0f));
  CHECK(exp[0] == doctest::Approx(1.0f));
  CHECK(log[0] == doctest::Approx(1.0f));
}

TEST_CASE("cycle starts another rise after end of cycle") {
  FuncRig func("lin", "on");
  float out[3];
  func.trigger(out);
  for (int i = 1; i < 30; ++i) func.tick(out);
  REQUIRE(out[2] == doctest::Approx(1.0f));
  func.tick(out);
  CHECK(out[0] > 0.0f);
}

// Guards the double-precision progress accumulator: with float accumulation
// the per-sample increment rounds to a no-op once rise * rate exceeds 2^25
// samples, and the envelope freezes short of completion, never firing eor.
TEST_CASE("long rises complete instead of stalling on float precision") {
  FuncRig func;            // rate 1000 Hz
  func.ins[2] = 40000.0f;  // 40e6 samples: past the 2^25 float stall point
  float out[3];
  func.trigger(out);
  const long expected = 40'000'000;
  long fired_at = -1;
  for (long i = 1; i <= expected + 1000; ++i) {
    func.tick(out);
    if (out[1] > 0.5f) {
      fired_at = i;
      break;
    }
  }
  REQUIRE(fired_at > 0);
  CHECK(fired_at >= expected - 1000);
}

TEST_CASE("idle function generator slews its input") {
  FuncRig func;
  func.ins[1] = 1.0f;
  float out[3];
  for (int i = 0; i < 5; ++i) func.tick(out);
  CHECK(out[0] == doctest::Approx(0.5f));
  for (int i = 5; i < 10; ++i) func.tick(out);
  CHECK(out[0] == doctest::Approx(1.0f));

  func.ins[1] = 0.0f;
  for (int i = 0; i < 10; ++i) func.tick(out);
  CHECK(out[0] == doctest::Approx(0.5f));
}

namespace {
// A `slew: time` func at 1 kHz with 50 ms rise and 100 ms fall.
FuncRig timed() {
  FuncRig f;
  f.module = find_module("func")->create();
  f.module->init(1000.0, {{"slew", ConfigValue{"time", 0, {}, false}}});
  f.ins[2] = 0.05f;
  f.ins[3] = 0.1f;
  return f;
}
}  // namespace

TEST_CASE("func slew: time covers 99% of any interval in the same time") {
  for (float size : {1.0f / 12.0f, 1.0f, 40.0f}) {
    CAPTURE(size);
    FuncRig f = timed();
    float out[3];
    f.tick(out);
    f.ins[1] = size;
    for (int i = 0; i < 25; ++i) f.tick(out);
    CHECK(out[0] / size == doctest::Approx(0.9f));  // half the time, a tenth left
    for (int i = 0; i < 25; ++i) f.tick(out);
    CHECK(out[0] / size == doctest::Approx(0.99f));
    for (int i = 0; i < 1000; ++i) f.tick(out);
    CHECK(out[0] == size);  // arrives
    f.ins[1] = 0.0f;
    for (int i = 0; i < 100; ++i) f.tick(out);
    CHECK(out[0] / size == doctest::Approx(0.01f));
  }
}

TEST_CASE("func slew: time starts on its input; reload and a trigger keep the level") {
  FuncRig f = timed();
  float out[3];
  f.ins[1] = -40.0f;  // a level lane in dB
  f.tick(out);
  CHECK(out[0] == -40.0f);
  f.ins[1] = NAN;  // held
  f.tick(out);
  CHECK(out[0] == -40.0f);
  f.ins[1] = 0.0f;
  f.tick(out);
  CHECK(out[0] < -30.0f);
  FuncRig g = timed();
  g.module->copy_state_from(*f.module);
  const float before = out[0];
  g.tick(out);
  CHECK(out[0] > before);
  CHECK(out[0] < -30.0f);
  // A rate func edited to time glides on from where it was.
  FuncRig rate, h = timed();
  rate.ins[1] = 1.0f;
  for (int i = 0; i < 5; ++i) rate.tick(out);
  h.module->copy_state_from(*rate.module);
  h.ins[1] = 0.0f;
  h.tick(out);
  CHECK(out[0] > 0.45f);
  // The envelope stages do not change with `slew`.
  FuncRig env = timed();
  env.trigger(out);
  for (int i = 1; i < 50; ++i) env.tick(out);
  CHECK(out[0] == doctest::Approx(1.0f));
  for (int i = 0; i < 50; ++i) env.tick(out);
  CHECK(out[0] == doctest::Approx(0.5f).epsilon(0.03));
}

TEST_CASE("func exp fall is an RC decay that lands on zero; quad keeps x^2") {
  FuncRig exponential("exp");
  FuncRig quadratic("quad");
  exponential.ins[2] = quadratic.ins[2] = 0.0f;  // instant rise
  exponential.ins[3] = quadratic.ins[3] = 1.0f;  // 1000-sample fall
  float e[3], q[3];
  exponential.trigger(e);
  quadratic.trigger(q);
  float prev = 1.0f;
  for (int i = 0; i < 500; ++i) {
    exponential.tick(e);
    quadratic.tick(q);
    CHECK(e[0] <= prev);
    prev = e[0];
  }
  CHECK(e[0] == doctest::Approx(0.0307).epsilon(0.01));
  CHECK(q[0] == doctest::Approx(0.75).epsilon(0.01));
  for (int i = 500; i < 1000; ++i) exponential.tick(e);
  CHECK(e[0] == 0.0f);
  CHECK(e[2] == 1.0f);  // end of cycle on time
}

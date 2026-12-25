#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <string>
#include <vector>
#include "dsp/modules.h"
#include "dsp/triode.h"

using namespace ms::dsp;

namespace {
constexpr double kPi = std::numbers::pi;

std::unique_ptr<Module> make(const char* type, const char* key = nullptr,
                             const char* value = nullptr, double rate = 48000.0) {
  const ModuleInfo* info = find_module(type);
  REQUIRE(info != nullptr);
  auto m = info->create();
  Config cfg;
  if (key) cfg.push_back({key, ConfigValue{value, 0.0, {}, false}});
  m->init(rate, cfg);
  return m;
}

// First output for `x` on input 0, with the other inputs held.
std::vector<float> run(Module& m, const std::vector<float>& x, std::vector<float> ins) {
  std::vector<float> y;
  float out[2] = {};
  for (float v : x) {
    ins[0] = v;
    m.process(ins.data(), out);
    y.push_back(out[0]);
  }
  return y;
}
std::vector<float> sine(double hz, float amp, int n, double rate = 48000.0) {
  std::vector<float> x;
  for (int i = 0; i < n; ++i)
    x.push_back(amp * static_cast<float>(std::sin(2.0 * kPi * hz * i / rate)));
  return x;
}
// Amplitude of `hz` over the second half.
double level(const std::vector<float>& y, double hz, double rate = 48000.0) {
  std::complex<double> s;
  const size_t half = y.size() / 2;
  for (size_t i = half; i < y.size(); ++i)
    s += static_cast<double>(y[i]) * std::polar(1.0, -2.0 * kPi * hz * static_cast<double>(i) / rate);
  return 2.0 * std::abs(s) / static_cast<double>(y.size() - half);
}
}  // namespace

TEST_CASE("triode: gains and limits match the circuit") {
  const TriodeCurve warm({360.0, 220e3, 1800.0, 470e3, true});
  const TriodeCurve cold({350.0, 100e3, 39e3, 330e3, false});
  const auto gain = [](const TriodeCurve& c) { return (c.at(0.1f).out - c.at(-0.1f).out) / 0.2f; };
  CHECK(warm.at(0.0f).out == doctest::Approx(0.0).epsilon(0.05));
  CHECK(-gain(warm) > 50.0f);  // published: about 34-37 dB loaded
  CHECK(-gain(warm) < 80.0f);
  CHECK(-gain(cold) == doctest::Approx(2.2).epsilon(0.15));  // published: 7.7 dB unloaded
  // Biased near cutoff: about 10 V of room one way and over 100 the other.
  CHECK(cold.at(-50.0f).out < 15.0f);
  CHECK(cold.at(50.0f).out < -100.0f);
  // Falls all the way: no flat spots or reversals inside the live range.
  for (float e = -3.0f; e < 60.0f; e += 0.5f) CHECK(warm.at(e + 0.5f).out < warm.at(e).out);
}

TEST_CASE("tube: clean when quiet, clipped and level when loud") {
  auto quiet = make("tube"), loud = make("tube"), louder = make("tube");
  const std::vector<float> ins{0, 0, 20, 12000, 0};
  const auto a = run(*quiet, sine(200, 0.01f, 24000), ins);
  CHECK(level(a, 200) > 0.005);
  CHECK(level(a, 400) < 0.01 * level(a, 200));
  const auto b = run(*loud, sine(200, 5.0f, 24000), ins);
  const auto c = run(*louder, sine(200, 20.0f, 24000), ins);
  CHECK(level(b, 600) > 0.05 * level(b, 200));
  CHECK(level(c, 200) < 1.5 * level(b, 200));
}

TEST_CASE("tube: `tight` cuts lows") {
  for (const char* stage : {"warm", "bright", "cold"}) {
    auto open = make("tube", "stage", stage), tight = make("tube", "stage", stage);
    const auto x = sine(80, 0.01f, 24000);
    const double full = level(run(*open, x, {0, 0, 10, 12000, 0}), 80);
    const double cut = level(run(*tight, x, {0, 0, 800, 12000, 0}), 80);
    CHECK(20.0 * std::log10(cut / full) == doctest::Approx(-20.0).epsilon(0.05));
  }
}

TEST_CASE("tube: a loud burst blocks the grid, then lets go") {
  auto m = make("tube");
  const std::vector<float> ins{0, 0, 20, 12000, 0};
  const auto quiet = [&](int n) { return level(run(*m, sine(500, 0.02f, n), ins), 500); };
  const double before = quiet(9600);
  run(*m, sine(100, 60.0f, 9600), ins);
  CHECK(quiet(192) < 0.8 * before);   // 4 ms later the bias is still pushed cold
  quiet(24000);
  CHECK(quiet(9600) == doctest::Approx(before).epsilon(0.02));
}

TEST_CASE("tonestack: bass and treble raise their ends, mid at noon is scooped") {
  for (const char* model : {"modern", "crunch", "vintage", "clean", "chime"}) {
    CAPTURE(model);
    const auto at = [&](double hz, float bass, float mid, float treble) {
      auto m = make("tonestack", "model", model);
      return 20.0 * std::log10(level(run(*m, sine(hz, 1.0f, 24000), {0, bass, mid, treble}), hz));
    };
    CHECK(at(80, 1, .5f, .5f) > at(80, 0, .5f, .5f) + 5.0);
    CHECK(at(6000, .5f, .5f, 1) > at(6000, .5f, .5f, 0) + 6.0);
    CHECK(at(500, .5f, 1, .5f) > at(500, .5f, 0, .5f) + 3.0);
    CHECK(at(500, .5f, .5f, .5f) < at(6000, .5f, .5f, .5f));
    for (double hz : {50.0, 500.0, 5000.0}) CHECK(at(hz, 1, 1, 1) < 0.5);  // passive: never a boost
  }
}

TEST_CASE("poweramp: the boosts vanish as it clips, and the supply sags and recovers") {
  const auto boost = [](double hz, float presence, float depth, float amp) {
    auto flat = make("poweramp"), raised = make("poweramp");
    const auto x = sine(hz, amp, 24000);
    return 20.0 * std::log10(level(run(*raised, x, {0, 0, presence, depth, 0}), hz) /
                             level(run(*flat, x, {0, 0, 0, 0, 0}), hz));
  };
  CHECK(boost(110, 0, 1, 0.01f) == doctest::Approx(9.0).epsilon(0.03));
  CHECK(boost(110, 0, 1, 5.0f) < 0.5);
  CHECK(boost(10000, 1, 0, 0.01f) == doctest::Approx(9.0).epsilon(0.05));
  CHECK(boost(10000, 1, 0, 5.0f) < 0.5);
  CHECK(std::abs(boost(400, 1, 0, 0.01f)) < 0.5);

  auto m = make("poweramp");
  float ins[5] = {0, 0, 0, 0, 1}, out[2];
  for (float v : sine(110, 4.0f, 24000)) { ins[0] = v; m->process(ins, out); }
  CHECK(out[1] < 0.7f);
  ins[0] = 0.0f;
  for (int i = 0; i < 48000; ++i) m->process(ins, out);
  CHECK(out[1] > 0.99f);
}

TEST_CASE("amp modules: same sound at 96 kHz, and bad input does not stick") {
  for (const char* type : {"tube", "tonestack", "poweramp"}) {
    CAPTURE(type);
    const std::string t = type;
    const std::vector<float> ins = t == "tube"        ? std::vector<float>{0, 20, 60, 8000, 0}
                                   : t == "tonestack" ? std::vector<float>{0, .5f, .5f, .5f}
                                                      : std::vector<float>{0, 12, .5f, .5f, .5f};
    auto a = make(type), b = make(type, nullptr, nullptr, 96000.0);
    const auto x = run(*a, sine(300, 0.3f, 24000), ins);
    const auto y = run(*b, sine(300, 0.3f, 48000, 96000.0), ins);
    for (double hz : {300.0, 900.0})
      if (level(x, hz) > 1e-3)
        CHECK(level(y, hz, 96000.0) == doctest::Approx(level(x, hz)).epsilon(0.03));
    run(*a, {NAN, INFINITY, -INFINITY, 1e30f}, ins);
    for (float v : run(*a, sine(300, 0.3f, 48000), ins)) CHECK(std::isfinite(v));
    CHECK(level(run(*a, sine(300, 0.3f, 24000), ins), 300) == doctest::Approx(level(x, 300)).epsilon(0.02));
  }
}

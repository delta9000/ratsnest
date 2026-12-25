#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <memory>
#include <numbers>
#include <vector>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {

struct Rig {
  const ModuleInfo* info;
  std::unique_ptr<Module> module;
  std::vector<float> ins, outs;
  double rate;

  explicit Rig(const char* type, double sample_rate = 48000.0, const Config& cfg = {})
      : info(find_module(type)), rate(sample_rate) {
    REQUIRE(info != nullptr);
    for (const auto& in : info->inputs) ins.push_back(in.def);
    outs.resize(info->outputs.size());
    module = info->create();
    module->init(rate, cfg);
  }
  float& in(const char* name) { return ins[static_cast<std::size_t>(info->input_index(name))]; }

  std::vector<float> run(double seconds, std::size_t out = 0) {
    std::vector<float> x(static_cast<std::size_t>(seconds * rate));
    for (float& v : x) {
      module->process(ins.data(), outs.data());
      v = outs[out];
    }
    return x;
  }
  std::vector<float> strike(double seconds) {
    in("strike") = 1.0f;
    auto x = run(seconds);
    in("strike") = 0.0f;
    return x;
  }
};

Rig string_at(float hz, double rate = 48000.0) {
  Rig r("pluck", rate);
  r.in("freq") = hz;
  r.in("noise") = 0.0f;
  return r;
}

double peak(const std::vector<float>& x) {
  double m = 0.0;
  for (float v : x) m = std::max(m, std::abs(double(v)));
  return m;
}

// Level of one frequency over [from, to) seconds.
double level_at(const std::vector<float>& x, double hz, double rate, double from, double to) {
  const auto a = static_cast<std::size_t>(from * rate), n = static_cast<std::size_t>((to - from) * rate);
  std::complex<double> s = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    const double t = 2.0 * std::numbers::pi * static_cast<double>(i);
    s += (0.5 - 0.5 * std::cos(t / static_cast<double>(n))) * x[a + i] * std::polar(1.0, -t * hz / rate);
  }
  return std::abs(s) / static_cast<double>(n);
}

double strongest_near(const std::vector<float>& x, double hz, double rate) {
  double best = 0.0, at = 0.0;
  for (double c = -40.0; c <= 40.0; c += 1.0) {
    const double l = level_at(x, hz * std::exp2(c / 1200.0), rate, 0.05, 0.85);
    if (l > best) best = l, at = c;
  }
  return at;
}

Config wood(std::vector<double> freqs, std::vector<double> levels) {
  Config c;
  c.emplace_back("freqs", ConfigValue{"", 0.0, std::move(freqs)});
  c.emplace_back("levels", ConfigValue{"", 0.0, std::move(levels)});
  return c;
}

}  // namespace

TEST_CASE("pluck: silent until struck") {
  Rig r = string_at(220.0f);
  CHECK(peak(r.run(0.5)) == 0.0);
  CHECK(peak(r.strike(0.5)) > 0.05);
}

TEST_CASE("pluck: in tune at every rate") {
  for (double rate : {44100.0, 48000.0, 96000.0})
    for (float hz : {82.41f, 220.0f, 659.26f}) {
      Rig r = string_at(hz, rate);
      CAPTURE(rate);
      CAPTURE(hz);
      CHECK(std::abs(strongest_near(r.strike(1.0), hz, rate)) <= 4.0);
    }
}

TEST_CASE("pluck: high partials die sooner than low ones") {
  Rig r = string_at(110.0f);
  r.in("stiffness") = 0.0f;
  const auto x = r.strike(1.6);
  const auto lost = [&](double hz) { return level_at(x, hz, 48000.0, 1.0, 1.5) / level_at(x, hz, 48000.0, 0.05, 0.55); };
  CHECK(lost(110.0) > 0.3);
  CHECK(lost(1760.0) < 0.6 * lost(110.0));
}

TEST_CASE("pluck: muting stops the string, decay lengthens it") {
  const auto left = [](float mute, float decay) {
    Rig r = string_at(220.0f);
    r.in("mute") = mute;
    r.in("decay") = decay;
    r.strike(0.5);
    return peak(r.run(0.1));
  };
  CHECK(left(0.8f, 8.0f) < 0.01 * left(0.0f, 8.0f));
  CHECK(left(0.0f, 1.0f) < 0.5 * left(0.0f, 8.0f));
}

TEST_CASE("pluck: a harder pluck is louder and brighter") {
  const auto shine = [](float vel) {
    Rig r = string_at(220.0f);
    r.in("vel") = vel;
    r.in("stiffness") = 0.0f;
    const auto x = r.strike(0.6);
    return std::pair{level_at(x, 220.0, 48000.0, 0.02, 0.3), level_at(x, 220.0 * 9, 48000.0, 0.02, 0.3)};
  };
  const auto [soft, soft_top] = shine(0.3f);
  const auto [loud, loud_top] = shine(1.0f);
  CHECK(loud > 2.0 * soft);
  CHECK(loud_top / loud > 1.3 * soft_top / soft);
}

TEST_CASE("pluck: a pickup misses the partials that stand still over it") {
  const auto fifth = [](float pickup) {
    Rig r = string_at(220.0f);
    r.in("pickup") = pickup;
    r.in("stiffness") = 0.0f;
    const auto x = r.strike(0.6);
    return level_at(x, 1100.0, 48000.0, 0.02, 0.4) / level_at(x, 220.0, 48000.0, 0.02, 0.4);
  };
  CHECK(fifth(0.2f) < 0.25 * fifth(0.0f));
}

TEST_CASE("pluck and body: a NaN or a blast does not stick") {
  Config box = wood({110, 220, 900}, {0, 0, -6});
  for (const char* type : {"pluck", "body"}) {
    Rig r(type, 48000.0, box);
    for (float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1e30f}) {
      std::fill(r.ins.begin(), r.ins.end(), bad);
      r.run(0.02);
    }
    for (std::size_t i = 0; i < r.ins.size(); ++i) r.ins[i] = r.info->inputs[i].def;
    r.run(30.0);
    CHECK(peak(r.run(0.1)) < 1e-2);
  }
}

TEST_CASE("body: each mode keeps the same Q, so high ones die first") {
  Rig r("body", 48000.0, wood({200, 3200}, {0, 0}));
  r.in("width") = 0.0f;
  r.in("in") = 1.0f;
  r.run(1.0 / 48000.0);
  r.in("in") = 0.0f;
  const auto x = r.run(0.2);
  const auto lost = [&](double hz) { return level_at(x, hz, 48000.0, 0.06, 0.1) / level_at(x, hz, 48000.0, 0.0, 0.04); };
  CHECK(lost(200.0) > 0.1);
  CHECK(lost(3200.0) < 0.01);
}

TEST_CASE("body: levels are dB at the mode, at every rate, and size moves them down") {
  const auto gain = [](double rate, float size, double hz) {
    Rig r("body", rate, wood({400}, {-6}));
    r.in("size") = size;
    std::vector<float> x;
    for (int i = 0; i < static_cast<int>(rate); ++i) {
      r.in("in") = static_cast<float>(std::sin(2.0 * std::numbers::pi * hz * i / rate));
      r.module->process(r.ins.data(), r.outs.data());
      x.push_back(r.outs[0]);
    }
    return 4.0 * level_at(x, hz, rate, 0.4, 0.9);
  };
  for (double rate : {44100.0, 48000.0, 96000.0}) CHECK(gain(rate, 0.0f, 400.0) == doctest::Approx(0.501).epsilon(0.03));
  CHECK(gain(48000.0, 1.0f, 200.0) == doctest::Approx(0.501).epsilon(0.03));
}

TEST_CASE("body: bad lists are refused") {
  const ModuleInfo* info = find_module("body");
  REQUIRE(info != nullptr);
  CHECK(info->validate(wood({100, 200}, {0})) != "");
  CHECK(info->validate(wood({-5}, {0})) != "");
  CHECK(info->validate(Config{}) != "");
  CHECK(info->validate(wood({100}, {0})) == "");
}

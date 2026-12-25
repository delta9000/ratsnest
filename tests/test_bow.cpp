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
enum In { kFreq, kVoct, kSpeed, kPressure, kPosition, kBrightness, kDecay, kNoise };

struct BowRig {
  std::unique_ptr<Module> module;
  std::vector<float> ins;
  float out = 0.0f;
  double rate;

  explicit BowRig(float hz = 220.0f, double sample_rate = 48000.0) : rate(sample_rate) {
    const ModuleInfo* info = find_module("bow");
    REQUIRE(info != nullptr);
    REQUIRE(info->input_index("noise") == kNoise);
    for (const auto& in : info->inputs) ins.push_back(in.def);
    ins[kFreq] = hz;
    ins[kSpeed] = 0.5f;
    ins[kNoise] = 0.0f;
    module = info->create();
    module->init(rate, {});
  }

  std::vector<float> run(double seconds) {
    std::vector<float> x(static_cast<std::size_t>(seconds * rate));
    for (float& v : x) {
      module->process(ins.data(), &out);
      v = out;
    }
    return x;
  }
};

double rms(const std::vector<float>& x) {
  double s = 0.0;
  for (float v : x) s += static_cast<double>(v) * v;
  return std::sqrt(s / static_cast<double>(x.size()));
}

double level_at(const std::vector<float>& x, double hz, double rate) {
  std::complex<double> s = 0.0;
  for (std::size_t i = 0; i < x.size(); ++i) {
    const double t = 2.0 * std::numbers::pi * static_cast<double>(i);
    s += (0.5 - 0.5 * std::cos(t / static_cast<double>(x.size()))) * x[i] * std::polar(1.0, -t * hz / rate);
  }
  return std::abs(s) / static_cast<double>(x.size());
}

// Cents from `hz` to the strongest frequency within 40 cents of it.
double cents_off(const std::vector<float>& x, double hz, double rate) {
  double best = 0.0, at = 0.0;
  for (double c = -40.0; c <= 40.0; c += 0.5) {
    const double level = level_at(x, hz * std::exp2(c / 1200.0), rate);
    if (level > best) best = level, at = c;
  }
  return at;
}
}  // namespace

TEST_CASE("bow: silent until it moves, and it rings down when it stops") {
  BowRig b;
  b.ins[kSpeed] = 0.0f;
  CHECK(rms(b.run(0.2)) == 0.0);
  b.ins[kSpeed] = 0.5f;
  b.run(0.5);
  const double bowed = rms(b.run(0.2));
  CHECK(bowed > 0.1);
  b.ins[kSpeed] = 0.0f;
  b.ins[kDecay] = 0.3f;
  b.run(0.6);
  CHECK(rms(b.run(0.1)) < 0.01 * bowed);
}

TEST_CASE("bow: plays in tune from cello to violin, at any rate") {
  for (double rate : {44100.0, 48000.0, 96000.0}) {
    for (float hz : {98.0f, 220.0f, 440.0f, 880.0f}) {
      CAPTURE(rate);
      CAPTURE(hz);
      BowRig b(hz, rate);
      b.ins[kPressure] = 0.35f;
      b.run(1.0);
      CHECK(std::abs(cents_off(b.run(0.5), hz, rate)) <= 5.0);
    }
  }
}

TEST_CASE("bow: a clean note is a sawtooth missing the harmonics at the bow") {
  // Helmholtz motion: one slip a cycle, so harmonics fall as 1/n, but the bow
  // sits on a node of every harmonic that is a multiple of 1/position.
  BowRig b;
  b.ins[kPosition] = 0.2f;
  b.run(1.0);
  const auto x = b.run(0.5);
  const double h1 = level_at(x, 220.0, 48000.0);
  CHECK(20.0 * std::log10(level_at(x, 440.0, 48000.0) / h1) == doctest::Approx(-6.0).epsilon(0.2));
  CHECK(20.0 * std::log10(level_at(x, 660.0, 48000.0) / h1) == doctest::Approx(-9.5).epsilon(0.2));
  CHECK(level_at(x, 1100.0, 48000.0) < 0.7 * level_at(x, 1320.0, 48000.0));
}

TEST_CASE("bow: level follows speed, and either direction sounds") {
  std::vector<double> levels;
  for (float speed : {0.25f, 0.5f, -0.5f}) {
    BowRig b;
    b.ins[kSpeed] = speed;
    b.run(1.0);
    levels.push_back(rms(b.run(0.3)));
  }
  CHECK(levels[1] / levels[0] == doctest::Approx(2.0).epsilon(0.05));
  CHECK(levels[2] == doctest::Approx(levels[1]).epsilon(0.05));
}

TEST_CASE("bow: too much pressure breaks the note into a growl") {
  BowRig clean, crushed;
  crushed.ins[kPressure] = 2.0f;
  clean.run(1.0);
  crushed.run(1.0);
  const auto a = clean.run(0.5), b = crushed.run(0.5);
  CHECK(level_at(a, 220.0, 48000.0) / rms(a) > 3.0 * level_at(b, 220.0, 48000.0) / rms(b));
}

TEST_CASE("bow: hostile input never sticks in the string") {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  BowRig b;
  const auto calm = b.ins;
  for (float bad : {nan, inf, -inf, 1e30f, -1e30f}) {
    for (float& in : b.ins) in = bad;
    for (float v : b.run(0.02)) REQUIRE(std::isfinite(v));
  }
  b.ins = calm;
  b.run(1.0);
  const double level = rms(b.run(0.3));
  CHECK(level > 0.1);
  CHECK(level < 1.0);
}

TEST_CASE("bow: a reload carries the ringing string over") {
  BowRig a, b;
  a.run(0.7);
  b.module->copy_state_from(*a.module);
  a.ins[kSpeed] = b.ins[kSpeed] = 0.0f;
  const auto x = a.run(0.1), y = b.run(0.1);
  for (std::size_t i = 0; i < x.size(); ++i) REQUIRE(y[i] == doctest::Approx(x[i]).epsilon(1e-3));
}

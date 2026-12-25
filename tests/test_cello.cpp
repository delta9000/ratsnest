#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
enum In { kGate, kVoct, kVel, kString, kVibrato, kPressure, kNoise, kAttack, kRelease };
using Sound = std::vector<float>;

struct CelloRig {
  std::unique_ptr<Module> m;
  double fs;
  float ins[9] = {0.f, 0.f, 0.6f, 0.f, 0.f, 0.f, 1.f, 0.12f, 1.f};
  float out[1] = {};
  explicit CelloRig(double seed = 1.0, double rate = 48000.0) : fs(rate) {
    const ModuleInfo* info = find_module("cello");
    REQUIRE(info != nullptr);
    m = info->create();
    m->init(rate, {{"seed", {"", seed, {}, true}}});
  }
  void bow(int midi, float vel = 0.6f) {
    ins[kGate] = 0.f;
    m->process(ins, out);
    ins[kVoct] = static_cast<float>(midi - 57) / 12.0f;
    ins[kVel] = vel;
    ins[kGate] = 1.f;
  }
  Sound run(double seconds) {
    Sound y(static_cast<std::size_t>(seconds * fs));
    for (float& v : y) {
      m->process(ins, out);
      v = out[0];
    }
    return y;
  }
};

double rms_db(const Sound& x) {
  double s = 0.0;
  for (float v : x) s += static_cast<double>(v) * v;
  return 10.0 * std::log10(s / static_cast<double>(x.size()) + 1e-30);
}

// Energy of the derivative over the energy: rises with brightness.
double brightness(const Sound& x) {
  double e = 1e-30, d = 0.0;
  for (std::size_t i = 1; i < x.size(); ++i) {
    e += static_cast<double>(x[i]) * x[i];
    d += static_cast<double>(x[i] - x[i - 1]) * (x[i] - x[i - 1]);
  }
  return d / e;
}

// Hann-windowed level at f.
double level_at(const Sound& x, double f, double fs) {
  double re = 0.0, im = 0.0;
  const double w = 2.0 * std::numbers::pi * f / fs, n = static_cast<double>(x.size());
  for (std::size_t i = 0; i < x.size(); ++i) {
    const double t = static_cast<double>(i);
    const double v = (0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * t / n)) * x[i];
    re += v * std::cos(w * t);
    im -= v * std::sin(w * t);
  }
  return std::hypot(re, im) / n;
}

double hz(int midi) { return 440.0 * std::exp2((midi - 69) / 12.0); }

// Cents from f to the pitch whose first harmonics are strongest.
double cents_off(const Sound& x, double f, double fs) {
  double best = 0.0, top = -1.0;
  for (double c = -30.0; c <= 30.0; c += 1.0) {
    double l = 0.0;
    for (int k = 1; k <= 4; ++k) l += level_at(x, k * f * std::exp2(c / 1200.0), fs);
    if (l > top) {
      top = l;
      best = c;
    }
  }
  return best;
}

float biggest_step(const Sound& x) {
  float top = 0.0f;
  for (std::size_t i = 1; i < x.size(); ++i) top = std::max(top, std::abs(x[i] - x[i - 1]));
  return top;
}
}  // namespace

TEST_CASE("cello: notes are in tune and equally loud at any rate") {
  for (int midi : {36, 50, 69}) {
    double at48 = 0.0;
    for (double rate : {48000.0, 44100.0, 96000.0}) {
      CelloRig r(1.0, rate);
      r.bow(midi);
      r.run(0.5);
      const auto y = r.run(1.0);
      if (rate == 48000.0) at48 = rms_db(y);
      CAPTURE(rate);
      CAPTURE(midi);
      CHECK(std::abs(cents_off(y, hz(midi), rate)) < 7.0);  // it drifts a few cents, as a player does
      CHECK(std::abs(rms_db(y) - at48) < 2.0);
    }
  }
}

TEST_CASE("cello: a held note goes on and its harmonics keep moving") {
  CelloRig r;
  r.bow(45);
  r.run(1.0);
  const double early = rms_db(r.run(1.0));
  r.run(20.0);
  CHECK(std::abs(rms_db(r.run(1.0)) - early) < 4.0);
  double low = 1e9, high = 0.0;
  for (int i = 0; i < 12; ++i) {
    const double l = level_at(r.run(0.25), 8 * hz(45), r.fs);
    low = std::min(low, l);
    high = std::max(high, l);
  }
  CHECK(20.0 * std::log10(high / low) > 1.0);
}

TEST_CASE("cello: velocity swells a held note, louder and brighter") {
  CelloRig r;
  r.bow(50, 0.25f);
  r.run(0.8);
  const auto soft = r.run(0.5);
  r.ins[kVel] = 1.0f;
  r.run(0.3);
  const auto loud = r.run(0.5);
  CHECK(rms_db(loud) - rms_db(soft) > 10.0);
  CHECK(brightness(loud) > 1.5 * brightness(soft));
}

TEST_CASE("cello: a slur keeps the bow moving and does not click") {
  CelloRig r;
  r.bow(50);
  r.run(1.0);
  const float held = biggest_step(r.run(0.3));
  r.ins[kVoct] = static_cast<float>(57 - 57) / 12.0f;  // up a fifth, across a string
  const auto turn = r.run(0.1);
  CHECK(biggest_step(turn) < 2.5f * held);
  CHECK(rms_db(turn) > rms_db(r.run(0.3)) - 6.0);
  CHECK(std::abs(cents_off(r.run(0.5), hz(57), r.fs)) < 7.0);
}

TEST_CASE("cello: vibrato moves the harmonics' levels, each its own way") {
  // The body's narrow peaks are what does it: with levels frozen, the ratio
  // of two harmonics would stand still.
  const auto swing = [](float vibrato) {
    CelloRig r(3.0);
    r.ins[kVibrato] = vibrato;
    r.bow(50);
    r.run(1.0);
    double sum = 0.0, squares = 0.0;
    constexpr int kFrames = 60;
    for (int i = 0; i < kFrames; ++i) {
      const auto y = r.run(0.03);
      const double d = 20.0 * std::log10(level_at(y, 2 * hz(50), r.fs) / level_at(y, 3 * hz(50), r.fs));
      sum += d;
      squares += d * d;
    }
    return std::sqrt(squares / kFrames - sum * sum / kFrames / kFrames);
  };
  CHECK(swing(30.0f) > 1.5 * swing(0.0f));
}

TEST_CASE("cello: pressure brightens without changing the level much") {
  double dark = 0.0, hard = 0.0, level = 0.0;
  for (int take = 1; take <= 4; ++take) {
    CelloRig a(take), b(take);
    a.ins[kPressure] = -2.0f;
    b.ins[kPressure] = 1.0f;
    a.bow(43);
    b.bow(43);
    a.run(0.5);
    b.run(0.5);
    const auto x = a.run(0.5), y = b.run(0.5);
    dark += brightness(x);
    hard += brightness(y);
    level += (rms_db(y) - rms_db(x)) / 4.0;
  }
  CHECK(hard > 1.3 * dark);
  CHECK(std::abs(level) < 1.5);
}

TEST_CASE("cello: a lifted bow stops the note and then costs nothing to hear") {
  CelloRig r;
  r.bow(45);
  r.run(0.5);
  r.ins[kGate] = 0.0f;
  r.run(2.5);
  for (float v : r.run(0.2)) REQUIRE(std::abs(v) < 1e-5f);
}

TEST_CASE("cello: takes differ by seed and repeat exactly") {
  CelloRig a(1.0), b(1.0), c(2.0);
  for (CelloRig* r : {&a, &b, &c}) r->bow(52);
  const auto x = a.run(0.5), y = b.run(0.5), z = c.run(0.5);
  CHECK(x == y);
  CHECK(x != z);
}

TEST_CASE("cello: each string has its own tone") {
  CelloRig d, g;
  d.ins[kString] = 2.0f;
  g.ins[kString] = 3.0f;
  d.bow(55);
  g.bow(55);
  d.run(0.5);
  g.run(0.5);
  double gap = 0.0;
  const auto x = d.run(0.5), y = g.run(0.5);
  for (int k = 1; k <= 12; ++k) gap += std::abs(20.0 * std::log10(level_at(x, k * hz(55), d.fs) / level_at(y, k * hz(55), g.fs))) / 12.0;
  CHECK(gap > 2.0);
}

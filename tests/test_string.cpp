#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
Config seed_cfg(double seed) {
  Config cfg;
  ConfigValue v;
  v.num = seed;
  v.is_num = true;
  cfg.emplace_back("seed", v);
  return cfg;
}

// in, freq, v_oct, strike, structure, brightness, damping, position
struct StringRig {
  std::unique_ptr<Module> module;
  float ins[8] = {0.f, 220.f, 0.f, 0.f, 0.25f, 0.7f, 0.6f, 0.25f};
  float outs[2] = {};

  explicit StringRig(double seed = 1.0, double rate = 48000.0) {
    const ModuleInfo* info = find_module("string");
    REQUIRE(info != nullptr);
    REQUIRE(info->output_index("aux") == 1);
    module = info->create();
    module->init(rate, seed_cfg(seed));
  }

  float tick() {
    module->process(ins, outs);
    return outs[0];
  }

  std::vector<float> pluck_and_collect(int n) {
    ins[3] = 1.0f;
    std::vector<float> out(static_cast<std::size_t>(n));
    out[0] = tick();
    ins[3] = 0.0f;
    for (int i = 1; i < n; ++i) out[static_cast<std::size_t>(i)] = tick();
    return out;
  }
};

double rms(const std::vector<float>& x, std::size_t from, std::size_t to) {
  double s = 0.0;
  for (std::size_t i = from; i < to; ++i)
    s += static_cast<double>(x[i]) * x[i];
  return std::sqrt(s / static_cast<double>(to - from));
}

// Hann-windowed spectrum of n samples of x from `at`, at w radians per sample.
std::complex<double> bin(const std::vector<float>& x, std::size_t at, std::size_t n, double w) {
  std::complex<double> s = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    const double t = 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(n);
    s += (0.5 - 0.5 * std::cos(t)) * x[at + i] * std::polar(1.0, -w * static_cast<double>(i));
  }
  return s;
}

// Cents the partial nearest `hz` lies above it (within about 60): the phase
// it turns through between two windows, refined until it settles.
double cents_off(const std::vector<float>& x, double hz, double rate) {
  const auto n = static_cast<std::size_t>(12.0 * rate / hz);
  const std::size_t hop = n / 8, at = x.size() - n - hop;
  const double w0 = 2.0 * std::numbers::pi * hz / rate;
  double w = w0;
  for (int k = 0; k < 6; ++k) {
    const auto h = static_cast<double>(hop);
    w += std::arg(bin(x, at + hop, n, w) / bin(x, at, n, w) * std::polar(1.0, -w * h)) / h;
  }
  return 1200.0 * std::log2(w / w0);
}

// How far a plucked fundamental lands from the pitch asked for. The bare loop
// (out + aux), ten periods in, once the burst has settled.
double pluck_error(StringRig& s, double hz, double rate) {
  std::vector<float> x(static_cast<std::size_t>(rate * 24.0 / hz));
  s.ins[3] = 1.0f;
  for (auto& v : x) {
    s.tick();
    s.ins[3] = 0.0f;
    v = s.outs[0] + s.outs[1];
  }
  return cents_off(x, hz, rate);
}
}  // namespace

TEST_CASE("string is exactly silent without excitation") {
  StringRig s;
  for (int i = 0; i < 4800; ++i) CHECK(s.tick() == 0.0f);
}

TEST_CASE("string plays the pitch asked for") {
  for (const double rate : {44100.0, 48000.0, 96000.0})
    for (const float hz : {40.0f, 220.0f, 880.0f, 2000.0f})
      for (const float brightness : {0.0f, 0.5f, 1.0f})
        for (const float damping : {0.3f, 0.6f, 1.0f})
          for (const float structure : {0.245f, 0.25f, 0.3f, 0.5f, 0.75f}) {
            CAPTURE(rate);
            CAPTURE(hz);
            CAPTURE(brightness);
            CAPTURE(damping);
            CAPTURE(structure);
            StringRig s(1.0, rate);
            s.ins[1] = hz;
            s.ins[4] = structure;
            s.ins[5] = brightness;
            s.ins[6] = damping;
            CHECK(std::abs(pluck_error(s, hz, rate)) < 1.0);
          }
}

TEST_CASE("string v_oct doubles the pitch") {
  StringRig s;
  s.ins[2] = 1.0f;
  CHECK(std::abs(pluck_error(s, 440.0, 48000.0)) < 1.0);
}

TEST_CASE("string pitch has no steps as structure sweeps") {
  // Each step of structure here is well under a sample of allpass tap.
  double worst = 0.0;
  for (int i = 0; i <= 200; ++i) {
    StringRig s;
    s.ins[4] = 0.26f + 0.0025f * static_cast<float>(i);
    worst = std::max(worst, std::abs(pluck_error(s, 220.0, 48000.0)));
  }
  CHECK(worst < 0.1);
}

TEST_CASE("string pickup at the middle cancels the second partial") {
  StringRig s;
  s.ins[1] = 880.0f;
  s.ins[6] = 0.8f;
  s.ins[7] = 0.5f;
  const auto x = s.pluck_and_collect(14400);
  const double w = 2.0 * std::numbers::pi * 880.0 / 48000.0;
  CHECK(std::abs(bin(x, 4800, 9600, 2.0 * w)) < 0.01 * std::abs(bin(x, 4800, 9600, w)));
}

TEST_CASE("string strike does not depend on the control block") {
  // The same two notes, the second at a new pitch, slid across the 32-sample grid.
  auto level = [](int offset) {
    StringRig s;
    s.ins[1] = 110.0f;
    for (int i = 0; i < 640 + offset; ++i) s.tick();
    s.pluck_and_collect(6050);
    s.ins[1] = 494.0f;
    s.ins[5] = 0.4f;
    return 20.0 * std::log10(rms(s.pluck_and_collect(4800), 0, 4800));
  };
  const double ref = level(0);
  for (int offset = 1; offset < 32; ++offset) CHECK(std::abs(level(offset) - ref) < 0.3);
}

TEST_CASE("string damping orders decay time; damping 1 sustains") {
  auto tail = [](float damping) {
    StringRig s;
    s.ins[6] = damping;
    const auto x = s.pluck_and_collect(96000);
    return std::pair{rms(x, 24000, 48000), rms(x, 72000, 96000)};
  };
  const auto [mid_lo, late_lo] = tail(0.3f);
  const auto [mid_hi, late_hi] = tail(0.8f);
  CHECK(mid_hi > 2.0 * mid_lo);
  const auto [mid_inf, late_inf] = tail(1.0f);
  CHECK(late_inf > 0.8 * mid_inf);  // within ~1 dB: infinite sustain
}

TEST_CASE("string is seed-deterministic") {
  StringRig a(7.0), b(7.0), c(8.0);
  const auto xa = a.pluck_and_collect(4096);
  const auto xb = b.pluck_and_collect(4096);
  const auto xc = c.pluck_and_collect(4096);
  CHECK(xa == xb);
  CHECK(xa != xc);
}

TEST_CASE("string structure dead zone is pure Karplus-Strong") {
  StringRig a(3.0), b(3.0), c(3.0);
  a.ins[4] = 0.245f;
  b.ins[4] = 0.255f;
  c.ins[4] = 0.6f;
  const auto xa = a.pluck_and_collect(8192);
  const auto xb = b.pluck_and_collect(8192);
  const auto xc = c.pluck_and_collect(8192);
  CHECK(xa == xb);   // both in the 0.24..0.26 dead zone
  CHECK(xa != xc);   // dispersion audibly engaged outside it
}

TEST_CASE("string survives hostile inputs and recovers") {
  StringRig s;
  s.ins[3] = 1.0f;
  s.tick();
  s.ins[3] = 0.0f;
  s.ins[0] = std::numeric_limits<float>::quiet_NaN();
  s.ins[1] = -std::numeric_limits<float>::infinity();
  s.ins[7] = 1e18f;
  for (int i = 0; i < 512; ++i) s.tick();
  s.ins[0] = 0.0f;
  s.ins[1] = 220.0f;
  s.ins[7] = 0.25f;
  bool finite = true;
  float last = 0.0f;
  for (int i = 0; i < 48000; ++i) last = s.tick();
  for (int i = 0; i < 256; ++i) finite = finite && std::isfinite(s.tick());
  CHECK(finite);
  (void)last;
}

TEST_CASE("string state migrates across instances") {
  StringRig a(5.0), b(5.0);
  a.ins[3] = 1.0f;
  a.tick();
  a.ins[3] = 0.0f;
  for (int i = 0; i < 3000; ++i) a.tick();
  b.module->copy_state_from(*a.module);
  for (int i = 0; i < 256; ++i) {
    const float ya = a.tick();
    const float yb = b.tick();
    CHECK(ya == doctest::Approx(yb).epsilon(1e-4));
  }
}

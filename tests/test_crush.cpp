#include <cmath>
#include <doctest/doctest.h>
#include <set>
#include <vector>

#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
struct CrushRig {
  std::unique_ptr<Module> m = find_module("crush")->create();
  float in[3] = {0, 8, 12000}, out[1] = {0};
  explicit CrushRig(double rate = 48000) { m->init(rate, {}); }
  float run(float x) {
    in[0] = x;
    m->process(in, out);
    return out[0];
  }
};
}  // namespace

TEST_CASE("crush rounds to 2^bits levels across -1..1") {
  CrushRig r;
  r.in[1] = 3;     // 8 levels: steps of 0.25
  r.in[2] = 48000; // no hold at 48 kHz
  std::set<float> levels;
  for (int i = 0; i <= 2000; ++i) levels.insert(r.run(-1.f + static_cast<float>(i) / 1000.f));
  CHECK(levels == std::set<float>{-1, -.75f, -.5f, -.25f, 0, .25f, .5f, .75f, 1});
  CHECK(r.run(.1f) == 0.f);   // zero is a level
  CHECK(r.run(.13f) == .25f);
}

TEST_CASE("crush never leaves -1..1, however hot the input") {
  CrushRig r;
  r.in[2] = 48000;
  for (const float bits : {1.f, 1.7f, 3.f, 8.f, 24.f}) {
    r.in[1] = bits;
    CAPTURE(bits);
    CHECK(r.run(2.f) == 1.f);
    CHECK(r.run(-1e30f) == -1.f);
    CHECK(std::abs(r.run(1.f)) <= 1.f);
  }
}

TEST_CASE("crush fractional bits sit between whole ones") {
  CrushRig r;
  r.in[2] = 48000;
  auto distinct = [&](float bits) {
    r.in[1] = bits;
    std::set<float> levels;
    for (int i = 0; i <= 4000; ++i) levels.insert(r.run(-1.f + static_cast<float>(i) / 2000.f));
    return levels.size();
  };
  CHECK(distinct(4) < distinct(4.5f));
  CHECK(distinct(4.5f) < distinct(5));
}

TEST_CASE("crush holds each sample for the rate's period, at any engine rate") {
  for (const double rate : {44100.0, 48000.0, 96000.0}) {
    CrushRig r(rate);
    r.in[1] = 24;
    r.in[2] = 1000;  // a new sample every millisecond
    int changes = 0;
    float last = r.run(0.f);
    const int n = static_cast<int>(rate);  // one second of a rising ramp
    for (int i = 1; i < n; ++i) {
      const float y = r.run(static_cast<float>(i) / static_cast<float>(n));
      if (y != last) ++changes;
      last = y;
    }
    CAPTURE(rate);
    CHECK(changes == doctest::Approx(1000).epsilon(.002));
  }
}

TEST_CASE("crush at full depth and rate passes the input") {
  CrushRig r;
  r.in[1] = 24;
  r.in[2] = 48000;
  for (int i = 0; i < 100; ++i) {
    const float x = std::sin(static_cast<float>(i) * .1f) * .7f;
    CHECK(r.run(x) == doctest::Approx(x).epsilon(1e-6));
  }
}

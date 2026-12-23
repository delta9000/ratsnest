#include <cmath>
#include <limits>
#include <string>
#include <vector>
#include <doctest/doctest.h>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
Config scale(std::vector<double> cents, double period = 1200.0) {
  return {{"cents", ConfigValue{"", 0, std::move(cents), false}}, {"period", ConfigValue{"", period, {}, true}}};
}
struct Rig {
  std::unique_ptr<Module> m = find_module("retune")->create();
  explicit Rig(const Config& cfg) { m->init(48000.0, cfg); }
  float voct(float in, float root = 0.f) {
    const float ins[2] = {in, root};
    float out[1];
    m->process(ins, out);
    return out[0];
  }
  // The pitch of scale step `s`, in cents, the input as a tracker writes it.
  double cents(double s) { return 1200.0 * static_cast<double>(voct(static_cast<float>(s / 12.0))); }
};
const std::vector<double> kSlendro = {0, 231, 474, 717, 955};
}  // namespace

TEST_CASE("retune: uneven five-step and Bohlen-Pierce scales land within 0.1 cent") {
  std::vector<double> bp;
  for (int i = 0; i < 13; ++i) bp.push_back(1901.955 * i / 13);
  bp[4] += 7.0;  // uneven, so a wrong degree cannot pass
  for (const auto& [cents, period] : {std::pair{kSlendro, 1200.0}, std::pair{bp, 1901.955}}) {
    Rig r(scale(cents, period));
    const int n = static_cast<int>(cents.size());
    for (int octave = -3; octave <= 3; ++octave)
      for (int d = 0; d < n; ++d) {
        CAPTURE(octave);
        CAPTURE(d);
        const double want = cents[static_cast<size_t>(d)] + octave * period;
        CHECK(std::abs(r.cents(octave * n + d) - want) < 0.1);
      }
  }
}

TEST_CASE("retune: twelve equal steps are the identity") {
  std::vector<double> equal;
  for (int i = 0; i < 12; ++i) equal.push_back(100.0 * i);
  Rig r(scale(equal));
  for (float v = -6.0f; v < 6.0f; v += 0.00917f)
    CHECK(std::abs(r.voct(v) - v) <= std::abs(v) * std::numeric_limits<float>::epsilon());
}

TEST_CASE("retune: root moves the result; steps between entries interpolate") {
  Rig r(scale(kSlendro));
  CHECK(r.voct(0.f) == 0.f);
  CHECK(r.voct(1.f / 12.f, .25f) == doctest::Approx(231.0 / 1200.0 + .25));
  CHECK(r.cents(0.5) == doctest::Approx(115.5).epsilon(1e-4));
  CHECK(r.cents(4.5) == doctest::Approx(1077.5).epsilon(1e-4));   // into the next period
  CHECK(r.cents(-0.5) == doctest::Approx(-122.5).epsilon(1e-4));  // and the one below
  // A slow glide never jumps.
  float prev = r.voct(-2.f);
  for (float v = -2.f; v < 2.f; v += 0.001f) {
    CHECK(std::abs(r.voct(v) - prev) < 0.004f);
    prev = r.voct(v);
  }
  Rig one(scale({0}, 702.0));  // a single step stacks its period
  CHECK(one.cents(3) == doctest::Approx(2106.0));
}

TEST_CASE("retune: a scale it cannot play is refused") {
  const auto validate = find_module("retune")->validate;
  CHECK(validate(scale(kSlendro)).empty());
  CHECK(validate(scale(std::vector<double>(128, 0.0))).empty());
  CHECK_FALSE(validate({}).empty());
  CHECK_FALSE(validate(scale(std::vector<double>(129, 0.0))).empty());
  CHECK_FALSE(validate(scale({0, NAN})).empty());
  for (double period : {0.0, -1200.0, HUGE_VAL, static_cast<double>(NAN)})
    CHECK_FALSE(validate(scale(kSlendro, period)).empty());
}

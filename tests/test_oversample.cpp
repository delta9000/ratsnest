#include <doctest/doctest.h>

#include <cmath>
#include <numbers>

#include "dsp/oversample.h"

using ms::dsp::Oversampler4x;

namespace {

constexpr double kRate = 48000.0;

// Level (dB) at `hz` of the 4x round trip of a unit sine at `in_hz`, with
// `extra(n4)` added to every 4x sample (n4 counts 4x samples).
template <typename Extra>
double level_db(double in_hz, double hz, Extra extra) {
  Oversampler4x os;
  constexpr int kSkip = 4800, kN = 48000;
  double re = 0.0, im = 0.0;
  long n4 = 0;
  for (int n = 0; n < kSkip + kN; ++n) {
    const float x = static_cast<float>(std::sin(2.0 * std::numbers::pi * in_hz * n / kRate));
    const float y = os.process(x, [&](float v) { return v + extra(n4++); });
    if (n < kSkip) continue;
    const double ph = 2.0 * std::numbers::pi * hz * n / kRate;
    re += y * std::cos(ph);
    im += y * std::sin(ph);
  }
  return 20.0 * std::log10(2.0 * std::hypot(re, im) / kN + 1e-30);
}

}  // namespace

TEST_CASE("oversample: the 4x round trip is flat to 20 kHz") {
  for (double hz : {100.0, 1000.0, 10000.0, 16000.0, 20000.0}) {
    CAPTURE(hz);
    CHECK(std::abs(level_db(hz, hz, [](long) { return 0.0f; })) < 0.01);
  }
}

TEST_CASE("oversample: what a shape adds above 22 kHz does not fold back") {
  // A full-scale 80 kHz tone added at 4x (192 kHz) would fold to 16 kHz at
  // 48 kHz; 22 kHz..74 kHz is where the half-bands must remove it.
  for (double tone : {30000.0, 50000.0, 80000.0}) {
    CAPTURE(tone);
    const double folded = std::abs(std::remainder(tone, kRate));
    const double db = level_db(1000.0, folded, [&](long n4) {
      return static_cast<float>(std::sin(2.0 * std::numbers::pi * tone * static_cast<double>(n4) / (4.0 * kRate)));
    });
    CHECK(db < -90.0);
  }
}

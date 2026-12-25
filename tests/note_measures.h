#pragma once
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

// What the tests of the learned instruments measure on a rendered note.

inline double rms_db(const std::vector<float>& x) {
  double s = 0.0;
  for (float v : x) s += static_cast<double>(v) * v;
  return 10.0 * std::log10(s / static_cast<double>(x.size()) + 1e-30);
}

// Energy of the derivative over the energy: rises with brightness.
inline double brightness(const std::vector<float>& x) {
  double e = 1e-30, d = 0.0;
  for (std::size_t i = 1; i < x.size(); ++i) {
    e += static_cast<double>(x[i]) * x[i];
    d += static_cast<double>(x[i] - x[i - 1]) * (x[i] - x[i - 1]);
  }
  return d / e;
}

// Level with the spectrum tilted `order` times 6 dB an octave: what the highs do.
inline double highs_db(std::vector<float> y, int order = 2) {
  for (int n = 0; n < order; ++n)
    for (std::size_t i = y.size() - 1; i > 0; --i) y[i] -= y[i - 1];
  return rms_db({y.begin() + order, y.end()});
}

// Hann-windowed level at f.
inline double level_at(const std::vector<float>& x, double f, double fs) {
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

inline double hz(int midi) { return 440.0 * std::exp2((midi - 69) / 12.0); }

// Cents from f to the strongest frequency near it.
inline double cents_off(const std::vector<float>& x, double f, double fs) {
  double best = 0.0, top = -1.0;
  for (double c = -30.0; c <= 30.0; c += 0.5) {
    const double l = level_at(x, f * std::exp2(c / 1200.0), fs);
    if (l > top) {
      top = l;
      best = c;
    }
  }
  return best;
}

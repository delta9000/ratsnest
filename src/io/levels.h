#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

namespace ms::io {

// What one channel did over one window: enough for its level, its brightness
// and, for a control signal, the values it took.
struct Window {
  double min = std::numeric_limits<double>::infinity(), max = -min;
  double sum = 0.0, energy = 0.0;
  double diff = 0.0;  // energy of the first difference: how fast it moves
  double start = 0.0, last = std::numeric_limits<double>::quiet_NaN();
  size_t n = 0;

  void add(double x) {
    if (std::isnan(last)) last = x;  // the first sample of all is no step
    if (n++ == 0) start = x;
    min = std::min(min, x);
    max = std::max(max, x);
    sum += x;
    energy += x * x;
    diff += (x - last) * (x - last);
    last = x;
  }
  // The following window, still empty.
  Window next() const {
    Window w;
    w.last = last;
    return w;
  }
  double mean() const { return sum / static_cast<double>(n); }
};

// Brightness in Hz: the frequency of the sine whose first difference is as
// strong beside its level. A sine reads its own frequency, white noise a
// quarter of the sample rate. 0 for silence.
inline double brightness(double energy, double diff, double rate) {
  if (!(energy > 0.0)) return 0.0;
  return rate / std::numbers::pi * std::asin(std::min(1.0, std::sqrt(diff / energy) / 2.0));
}

}  // namespace ms::io

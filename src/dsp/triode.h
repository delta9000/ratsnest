#pragma once
#include <algorithm>
#include <array>
#include <cmath>

// The static curve of one 12AX7 gain stage, solved once from its circuit:
// supply, plate resistor, cathode resistor and the resistor in series with
// the grid. Tube equations and constants after Norman Koren, "Improved vacuum
// tube models for SPICE simulations", 1996; the soft onset of grid current is
// a local change (Koren uses a plain resistor above 0 V). Circuit values after
// published analyses of the Soldano SLO-100. See docs/attribution.md.

namespace ms::dsp {

struct TriodeCircuit {
  double supply;    // V
  double plate;     // plate resistor, ohm
  double cathode;   // cathode resistor, ohm
  double grid;      // series grid resistor, ohm
  bool bypassed;    // a capacitor holds the cathode still at audio rates
};

class TriodeCurve {
 public:
  struct Point { float out, grid_current; };  // plate swing (V), A

  explicit TriodeCurve(const TriodeCircuit& c) {
    // Every voltage follows from the plate current in closed form, so each
    // entry is one search for the current its drive voltage calls for.
    const double most = c.supply / (c.plate + c.cathode);
    const double rest = solve(0.0, most, [&](double i) { return -grid_for(c, i, i * c.cathode); });
    for (int n = 0; n < kSize; ++n) {
      const double e = kLo + n * static_cast<double>(kStep);
      Drive d{};
      const double ip = solve(0.0, most, [&](double i) {
        d = drive_for(c, i, (c.bypassed ? rest : i) * c.cathode);
        return e - d.volts;
      });
      table_[static_cast<size_t>(n)] = {static_cast<float>(c.plate * (rest - ip)),
                                        static_cast<float>(d.grid_current)};
    }
  }

  // `e`: volts driving the grid resistor. Held at the ends of the table,
  // where the tube has long been cut off or its grid is conducting hard.
  Point at(float e) const {
    const float pos = std::clamp((e - kLo) * (1.0f / kStep), 0.0f, static_cast<float>(kSize - 2));
    const auto i = static_cast<size_t>(pos);
    const float f = pos - static_cast<float>(i);
    const Point &a = table_[i], &b = table_[i + 1];
    return {a.out + f * (b.out - a.out), a.grid_current + f * (b.grid_current - a.grid_current)};
  }

 private:
  static constexpr float kLo = -100.0f, kStep = 0.05f;
  static constexpr int kSize = 4001;  // -100..100 V
  std::array<Point, kSize> table_{};

  // The root of a falling function of x in [lo, hi].
  template <typename F>
  static double solve(double lo, double hi, F&& falling) {
    for (int i = 0; i < 44; ++i) {
      const double mid = 0.5 * (lo + hi);
      (falling(mid) > 0.0 ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
  }

  // Koren's triode equation turned around: the grid voltage (from ground) at
  // which plate current `i` flows, with the cathode at `cathode` volts.
  static double grid_for(const TriodeCircuit& c, double i, double cathode) {
    constexpr double kMu = 100.0, kEx = 1.4, kKg1 = 1060.0, kKp = 600.0, kKvb = 300.0;
    const double plate = std::max(c.supply - c.plate * i - cathode, 1.0);
    const double y = kKp / plate * std::pow(0.5 * kKg1 * std::max(i, 1e-15), 1.0 / kEx);
    const double u = y > 40.0 ? y : std::log(std::expm1(y));
    return cathode + (u / kKp - 1.0 / kMu) * std::sqrt(kKvb + plate * plate);
  }
  struct Drive { double volts, grid_current; };
  // The drive voltage behind that grid: near the cathode's voltage the grid
  // draws current, which the series resistor turns into a lost voltage.
  static Drive drive_for(const TriodeCircuit& c, double i, double cathode) {
    constexpr double kOhms = 2000.0, kKnee = 0.12;
    const double grid = grid_for(c, i, cathode);
    const double x = (grid - cathode) / kKnee;
    const double current = kKnee / kOhms * (x > 40.0 ? x : std::log1p(std::exp(x)));
    return {grid + current * c.grid, current};
  }
};

}  // namespace ms::dsp

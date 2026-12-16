#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numbers>
#include "dsp/modules.h"
#include "dsp/util.h"

namespace ms::dsp {
namespace {
// Fractional Talbot self-imaging, see docs/attribution.md. 48 modes give
// orthogonal positions on both the sixteenth and the triplet grids.
constexpr size_t kModes = 48;
// Strikes reset and turns rotate, so the bank's energy stays sum|c_k|^2 = 48.
// Cauchy-Schwarz then bounds |sum c_k/k| by sqrt(48 * sum 1/k^2); this gain
// is its reciprocal, keeping `tone` inside +-1 for any sequence of edits.
constexpr double kToneGain = 0.11325153263280698;
using Complex = std::complex<double>;
using Bank = std::array<Complex, kModes>;
constexpr InputInfo kIns[] = {
    {"phase", 0.f}, {"spread", 0.f}, {"strike", 0.f, false},
    {"turn", 0.f, false}, {"angle", .5f}, {"freq", 220.f}, {"v_oct", 0.f}};
constexpr OutputInfo kOuts[] = {{"power"}, {"real"}, {"imag"}, {"tone"}};

double wrap(double x) { return x - std::floor(x); }
Complex phasor(double cycles) { return std::polar(1.0, 2 * std::numbers::pi * cycles); }

class Talbot final : public Module {
 public:
  void init(double rate, const Config&) override {
    rate_ = rate;
    modes_ = {};
    phase_ = 0;
    strike_ = turn_ = {};
  }

  void process(const float* in, float* out) override {
    // At position x and spread d, b[k] = exp(2 pi i (kx + k²d)), k=1..48.
    // Successive phase increments differ by 2d. Restart the recurrence
    // each sample so scrubbing d never accumulates propagation error.
    const double x = wrap(sanitize(in[0])), d = wrap(sanitize(in[1]));
    Complex step = phasor(x + d), b = 1;
    const Complex bend = phasor(2 * d);
    const bool strike = strike_(in[2]);
    Bank basis;
    Complex z = 0;
    for (size_t i = 0; i < kModes; ++i) {
      b *= step;
      step *= bend;
      basis[i] = b;
      if (strike) modes_[i] = std::conj(b);
      z += modes_[i] * b;
    }
    z /= kModes;

    // Rotate just the component along conj(b). All perpendicular
    // components survive untouched, so the edit preserves total power.
    if (turn_(in[3])) {
      const Complex delta = z * (phasor(wrap(sanitize(in[4]))) - 1.0);
      std::ranges::transform(modes_, basis, modes_.begin(),
          [delta](Complex c, Complex w) { return c + delta * std::conj(w); });
      z += delta;
    }
    out[0] = static_cast<float>(std::norm(z));
    out[1] = static_cast<float>(z.real());
    out[2] = static_cast<float>(z.imag());

    // Read the same dispersed modes at an independent oscillator phase.
    // A 1/k rolloff turns a fresh, focused strike into a saw-like tone.
    const double hz = sanitize_clamp(in[5], 0, static_cast<float>(rate_)) *
                      std::exp2(static_cast<double>(sanitize_clamp(in[6], -24, 24)));
    const double inc = hz / rate_;
    const Complex offset = phasor(phase_ - x);
    Complex shift = 1;
    double tone = 0;
    for (size_t i = 0; i < kModes; ++i) {
      shift *= offset;
      const double k = static_cast<double>(i + 1);
      const double band = std::clamp((.5 - k * inc) / .05, 0.0, 1.0);
      tone += band * (modes_[i] * basis[i] * shift).imag() / k;
    }
    out[3] = static_cast<float>(tone * kToneGain);
    phase_ = wrap(phase_ + inc);
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Talbot&>(other);
    modes_ = o.modes_;
    phase_ = o.phase_;
    strike_ = o.strike_;
    turn_ = o.turn_;
  }

 private:
  Bank modes_{};
  double rate_ = 48000, phase_ = 0;
  RisingEdge strike_, turn_;
};

std::unique_ptr<Module> make() { return std::make_unique<Talbot>(); }
}  // namespace
const ModuleInfo talbot_info{"talbot", kIns, {}, kOuts, &make};
}  // namespace ms::dsp

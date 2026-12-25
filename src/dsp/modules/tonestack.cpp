#include <algorithm>
#include <cmath>
#include "dsp/input_key.h"
#include "dsp/mastering.h"
#include "dsp/modules.h"
#include "dsp/util.h"

// The passive treble/middle/bass network of a guitar amp, solved from its
// parts: a third-order filter whose three knobs interact. Transfer function
// after David T. Yeh and Julius O. Smith, "Discretization of the '59 Fender
// Bassman Tone Stack", DAFx-06. See docs/attribution.md.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {
    {"in", 0.0f}, {"bass", 0.5f}, {"mid", 0.5f}, {"treble", 0.5f}};
constexpr OutputInfo kOuts[] = {{"out"}};
constexpr const char* kModel[] = {"slo", "marshall", "bassman", "twin", "vox", nullptr};
constexpr ConfigInfo kCfg[] = {{"model", kModel}};

struct Parts { double treble, bass, mid, slope, c1, c2, c3; };  // ohm, farad
constexpr Parts kParts[] = {
    {250e3, 1e6, 25e3, 47e3, 470e-12, 22e-9, 22e-9},
    {220e3, 1e6, 22e3, 33e3, 470e-12, 22e-9, 22e-9},
    {250e3, 1e6, 25e3, 56e3, 250e-12, 20e-9, 20e-9},
    {250e3, 250e3, 10e3, 100e3, 250e-12, 100e-9, 47e-9},
    {1e6, 1e6, 10e3, 100e3, 56e-12, 22e-9, 22e-9},
};

class ToneStack final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    parts_ = kParts[cfg_enum(cfg, "model", kModel)];
    c_ = 2.0 * rate;
    key_ = {};
    for (double& z : z_) z = 0.0;
  }

  void process(const float* ins, float* outs) override {
    const float bass = clamp_nan(ins[1], 0.0f, 1.0f);
    const float mid = clamp_nan(ins[2], 0.0f, 1.0f);
    const float treble = clamp_nan(ins[3], 0.0f, 1.0f);
    // The bass knob is a log pot.
    if (key_.changed({bass, mid, treble})) design(std::exp(3.4 * (bass - 1.0)), mid, treble);
    const double x = sanitize(ins[0]);
    const double y = b_[0] * x + z_[0];
    z_[0] = b_[1] * x - a_[1] * y + z_[1];
    z_[1] = b_[2] * x - a_[2] * y + z_[2];
    z_[2] = b_[3] * x - a_[3] * y;
    for (double& z : z_) if (std::abs(z) < 1e-20) z = 0.0;
    outs[0] = static_cast<float>(y);
  }

  void copy_state_from(const Module& other) override {
    std::copy(std::begin(static_cast<const ToneStack&>(other).z_),
              std::end(static_cast<const ToneStack&>(other).z_), z_);
  }

 private:
  void design(double l, double m, double t) {
    const auto [R1, R2, R3, R4, C1, C2, C3] = parts_;
    const double C12 = C1 * C2, C13 = C1 * C3, C23 = C2 * C3, C123 = C12 * C3;
    const double b1 = t * C1 * R1 + m * C3 * R3 + l * (C1 + C2) * R2 + (C1 + C2) * R3;
    const double b2 = t * (C12 + C13) * R1 * R4 - m * m * (C13 + C23) * R3 * R3 +
                      m * (C13 * R1 * R3 + (C13 + C23) * R3 * R3) +
                      l * (C12 * R1 * R2 + (C12 + C13) * R2 * R4) +
                      l * m * (C13 + C23) * R2 * R3 +
                      C12 * R1 * R3 + (C12 + C13) * R3 * R4;
    const double b3 = C123 * (l * m * R2 * R3 * (R1 + R4) + (m - m * m) * R3 * R3 * (R1 + R4) +
                              t * (1.0 - m) * R1 * R3 * R4 + t * l * R1 * R2 * R4);
    const double a1 = C1 * R1 + (C1 + C2) * R3 + (C2 + C3) * R4 + m * C3 * R3 + l * (C1 + C2) * R2;
    const double a2 = m * (C13 * R1 * R3 - C23 * R3 * R4 + (C13 + C23) * R3 * R3) +
                      l * m * (C13 + C23) * R2 * R3 - m * m * (C13 + C23) * R3 * R3 +
                      l * (C12 * R1 * R2 + (C12 + C13 + C23) * R2 * R4) +
                      (C12 + C13) * R1 * R4 + C12 * R1 * R3 + (C12 + C13 + C23) * R3 * R4;
    const double a3 = C123 * (l * m * R2 * R3 * (R1 + R4) - m * m * R3 * R3 * (R1 + R4) +
                              m * (R3 * R3 * (R1 + R4) - R1 * R3 * R4) +
                              l * R1 * R2 * R4 + R1 * R3 * R4);
    bilinear(0.0, b1, b2, b3, b_);
    bilinear(1.0, a1, a2, a3, a_);
    const double norm = 1.0 / a_[0];
    for (int i = 0; i < 4; ++i) { b_[i] *= norm; a_[i] *= norm; }
  }
  // p0 + p1 s + p2 s^2 + p3 s^3 with s = c (1 - z^-1) / (1 + z^-1).
  void bilinear(double p0, double p1, double p2, double p3, double (&d)[4]) const {
    p1 *= c_; p2 *= c_ * c_; p3 *= c_ * c_ * c_;
    d[0] = p0 + p1 + p2 + p3;
    d[1] = 3.0 * p0 + p1 - p2 - 3.0 * p3;
    d[2] = 3.0 * p0 - p1 - p2 + 3.0 * p3;
    d[3] = p0 - p1 + p2 - p3;
  }

  Parts parts_ = kParts[0];
  double c_ = 96000.0;
  double b_[4]{}, a_[4]{}, z_[3]{};
  InputKey<3> key_;
};

std::unique_ptr<Module> make() { return std::make_unique<ToneStack>(); }
}  // namespace

const ModuleInfo tonestack_info{"tonestack", kIns, kCfg, kOuts, &make};
}  // namespace ms::dsp

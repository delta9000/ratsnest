#include <algorithm>
#include <cmath>
#include "dsp/mastering.h"
#include "dsp/modules.h"

// crush: bit depth and sample-rate reduction, the lo-fi sampler sound. Both
// are deliberate distortion: no dither, no anti-alias filter on the hold.
namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"in", 0.f}, {"bits", 8.f}, in_hz("rate", 12000.f)};
constexpr OutputInfo kOuts[] = {{"out"}};

class Crush final : public Module {
 public:
  void init(double rate, const Config&) override { rate_ = rate; }

  void process(const float* in, float* out) override {
    // Sample-and-hold clocked at `rate`; the hold steps on whole samples.
    phase_ += std::clamp(static_cast<double>(sanitize(in[2], 0.f)), 1.0, rate_) / rate_;
    if (phase_ >= 1.0) {
      phase_ -= std::floor(phase_);
      held_ = sanitize(in[0], 0.f);
    }
    // 2^bits levels across -1..1 (a midtread quantizer); bits may be
    // fractional, so modulating depth sweeps smoothly. Clamped after the
    // rounding: a fractional top level can sit past 1.
    const float steps = std::exp2(sanitize_clamp(in[1], 1.f, 24.f, 8.f) - 1.f);
    out[0] = std::clamp(std::round(held_ * steps) / steps, -1.f, 1.f);
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Crush&>(other);
    phase_ = o.phase_;
    held_ = o.held_;
  }

 private:
  double rate_ = 48000, phase_ = 1;  // 1: the first sample is taken at once
  float held_ = 0;
};

std::unique_ptr<Module> make() { return std::make_unique<Crush>(); }

}  // namespace

const ModuleInfo crush_info{"crush", kIns, {}, kOuts, &make};

}  // namespace ms::dsp

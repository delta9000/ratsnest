#include <algorithm>
#include <cmath>
#include "dsp/modules.h"
#include "dsp/util.h"

// Toussaint's Euclidean-rhythm framing, concept/paper-derived; this uses a
// modular bucket test rather than a Bjorklund code port. See docs/attribution.md.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"clock", 0.f}, {"reset", 0.f},
                              {"steps", 16.f}, {"hits", 4.f},
                              {"rot", 0.f}};
constexpr OutputInfo kOuts[] = {{"trig"}, {"gate"}};

class Euclid final : public Module {
 public:
  void process(const float* ins, float* outs) override {
    const auto now = sync_(ins[0], ins[1]);
    if (now.reset) {
      step_ = -1;
      hit_ = false;
    }

    bool trigger = false;
    if (now.tick) {
      const int steps = round_clamp(ins[2], 1, 64, 16);
      const int hits = round_clamp(ins[3], 0, steps, 4);
      step_ = (step_ + 1) % steps;

      double rot_value = std::isfinite(ins[4]) ? static_cast<double>(ins[4]) : 0.0;
      rot_value = std::fmod(rot_value, static_cast<double>(steps));
      int rotation = static_cast<int>(std::lround(rot_value)) % steps;
      if (rotation < 0) rotation += steps;

      hit_ = hits > 0 && ((step_ + rotation) * hits) % steps < hits;
      trigger = hit_;
    }

    outs[0] = trigger ? 1.0f : 0.0f;
    outs[1] = hit_ && now.high ? 1.0f : 0.0f;
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Euclid&>(other);
    step_ = o.step_;
    hit_ = o.hit_;
    sync_ = o.sync_;
  }

 private:
  int step_ = -1;
  bool hit_ = false;
  ClockReset sync_;
};

std::unique_ptr<Module> make() { return std::make_unique<Euclid>(); }
}  // namespace

const ModuleInfo euclid_info{"euclid", kIns, {}, kOuts, &make};
}  // namespace ms::dsp

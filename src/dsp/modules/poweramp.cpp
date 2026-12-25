#include <algorithm>
#include <cmath>
#include "dsp/biquad.h"
#include "dsp/input_key.h"
#include "dsp/mastering.h"
#include "dsp/modules.h"
#include "dsp/oversample.h"
#include "dsp/util.h"

// A push-pull tube power amp: feedback that opens up at the lows (depth) and
// highs (presence), a limit both tubes share, and a supply that sags under
// load. Written from the textbook behavior; see docs/attribution.md.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"in", 0.0f},
                              {"drive", 0.0f},  // dB
                              {"presence", 0.5f},
                              {"depth", 0.5f},
                              {"sag", 0.3f}};
constexpr OutputInfo kOuts[] = {{"out"}, {"supply"}};

constexpr float kDepthHz = 110.0f, kPresenceHz = 2500.0f, kBoostDb = 9.0f;
constexpr float kMost = 1000.0f;    // far past the limit; keeps a runaway input out of the filters
constexpr float kSagDepth = 0.5f;  // share of the supply lost at full load, sag 1

class PowerAmp final : public Module {
 public:
  void init(double rate, const Config&) override {
    rate_ = static_cast<float>(rate);
    pull_ = 1.0f - std::exp(-1.0f / (0.012f * rate_));
    refill_ = 1.0f - std::exp(-1.0f / (0.120f * rate_));
    key_ = {};
    s_ = {};
  }

  void process(const float* ins, float* outs) override {
    const float drive = sanitize_clamp(ins[1], -40.0f, 60.0f, 0.0f);
    const float presence = clamp_nan(ins[2], 0.0f, 1.0f);
    const float depth = clamp_nan(ins[3], 0.0f, 1.0f);
    const float sag = clamp_nan(ins[4], 0.0f, 1.0f);
    if (key_.changed({drive, presence, depth})) {
      gain_ = db_to_linear(drive);
      low_ = make_peaking_eq(kDepthHz, kBoostDb * depth, 0.8f, rate_);
      high_ = make_high_shelf(kPresenceHz, kBoostDb * presence, rate_, 0.7f);
    }
    // Feedback can only correct a stage with room left, so both boosts come
    // before the limit: they vanish as the amp runs out of supply.
    float x = Biquad::process(std::clamp(sanitize(ins[0]) * gain_, -kMost, kMost), low_, s_.low);
    x = Biquad::process(x, high_, s_.high);
    const float supply = 1.0f - kSagDepth * sag * s_.load;
    const float y = s_.os.process(x, [supply](float v) {
      const float u = v / supply, u2 = u * u;
      return v / std::sqrt(std::sqrt(1.0f + u2 * u2));  // straighter than tanh, then flat
    });
    const float draw = std::min(std::abs(y), 1.0f);
    s_.load += (draw > s_.load ? pull_ : refill_) * (draw - s_.load);
    outs[0] = y;
    outs[1] = supply;
  }

  void copy_state_from(const Module& other) override {
    s_ = static_cast<const PowerAmp&>(other).s_;
  }

 private:
  struct State {
    Oversampler4x os;
    BiquadState low{}, high{};
    float load = 0.0f;
  };
  State s_;
  BiquadCoeffs low_{}, high_{};
  InputKey<3> key_;
  float rate_ = 48000.0f, gain_ = 1.0f, pull_ = 0.0f, refill_ = 0.0f;
};

std::unique_ptr<Module> make() { return std::make_unique<PowerAmp>(); }
}  // namespace

const ModuleInfo poweramp_info{"poweramp", kIns, {}, kOuts, &make};
}  // namespace ms::dsp

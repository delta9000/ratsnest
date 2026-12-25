#include <algorithm>
#include <cmath>
#include <numbers>
#include "dsp/input_key.h"
#include "dsp/mastering.h"
#include "dsp/modules.h"
#include "dsp/oversample.h"
#include "dsp/triode.h"
#include "dsp/util.h"

// One 12AX7 gain stage with the capacitor that feeds it. Chain several for a
// high-gain preamp. See docs/attribution.md.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"in", 0.0f},
                              {"drive", 0.0f},  // dB
                              in_hz("tight", 20.0f),
                              in_hz("top", 12000.0f),
                              {"bias", 0.0f}};  // volts on the grid
constexpr OutputInfo kOuts[] = {{"out"}};
constexpr const char* kStage[] = {"warm", "bright", "cold", nullptr};
constexpr ConfigInfo kCfg[] = {{"stage", kStage}};

// Shared by every tube in the process and solved on first use, off the audio
// thread (init).
const TriodeCurve& curve_for(int stage) {
  static const TriodeCurve curves[] = {
      TriodeCurve({360.0, 220e3, 1800.0, 470e3, true}),
      TriodeCurve({350.0, 100e3, 1800.0, 470e3, true}),
      TriodeCurve({350.0, 100e3, 39e3, 330e3, false}),
  };
  return curves[stage];
}

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kGridLeak = 1e6f;     // ohm, across the grid
constexpr float kMostVolts = 300.0f;  // no plate swings further; keeps a runaway input out of the capacitor
constexpr float kPlateUnit = 0.01f;   // 100 V at the plate is 1.0 at the output

class Tube final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    curve_ = &curve_for(cfg_enum(cfg, "stage", kStage));
    dt_ = 1.0f / (4.0f * static_cast<float>(rate));
    dc_r_ = 1.0f - 2.0f * kPi * 5.0f / static_cast<float>(rate);
    key_ = {};
    s_ = {};
  }

  void process(const float* ins, float* outs) override {
    const float drive = sanitize_clamp(ins[1], -40.0f, 60.0f, 0.0f);
    const float tight = sanitize_clamp(ins[2], 5.0f, 2000.0f, 20.0f);
    const float top = sanitize_clamp(ins[3], 200.0f, 20000.0f, 12000.0f);
    const float bias = sanitize_clamp(ins[4], -5.0f, 5.0f, 0.0f);
    if (key_.changed({drive, tight, top})) {
      volts_ = db_to_linear(drive);
      charge_ = dt_ * 2.0f * kPi * tight;  // dt / (leak * capacitor)
      smooth_ = 1.0f - std::exp(-2.0f * kPi * top * dt_);
    }
    // The feeding capacitor charges through the leak resistor, which is the
    // low cut, and faster through the grid while that conducts. What it holds
    // afterwards pushes the tube toward cutoff until it leaks away.
    const float volts = std::clamp(sanitize(ins[0]) * volts_, -kMostVolts, kMostVolts);
    const float y = s_.os.process(volts, [&](float x) {
      const float e = x - s_.cap;
      const TriodeCurve::Point p = curve_->at(e + bias);
      s_.cap += charge_ * (e + kGridLeak * p.grid_current);
      s_.top += smooth_ * (p.out * kPlateUnit - s_.top);
      return s_.top;
    });
    s_.dc_y = flush_denormal(y - s_.dc_x + dc_r_ * s_.dc_y);
    s_.dc_x = y;
    outs[0] = s_.dc_y;
  }

  void copy_state_from(const Module& other) override {
    s_ = static_cast<const Tube&>(other).s_;
  }

 private:
  struct State {
    Oversampler4x os;
    float cap = 0.0f, top = 0.0f, dc_x = 0.0f, dc_y = 0.0f;
  };
  State s_;
  const TriodeCurve* curve_ = nullptr;
  InputKey<3> key_;
  float dt_ = 0.0f, dc_r_ = 0.0f, volts_ = 1.0f, charge_ = 0.0f, smooth_ = 1.0f;
};

std::unique_ptr<Module> make() { return std::make_unique<Tube>(); }
}  // namespace

const ModuleInfo tube_info{"tube", kIns, kCfg, kOuts, &make};
}  // namespace ms::dsp

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include "dsp/input_key.h"
#include "dsp/modules.h"
#include "dsp/oversample.h"
#include "dsp/mastering.h"
#include "dsp/waveshape.h"

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {
    {"in_l", 0.0f},
    {"in_r", 0.0f},
    {"threshold", -1.0f}, // dBFS
    {"drive", 0.0f},      // dB
    in_full("mix")         // 0..1
};
constexpr const char* kModes[] = {"hard", "soft", nullptr};
constexpr ConfigInfo kCfg[] = {
    {"mode", kModes}
};
constexpr OutputInfo kOuts[] = {
    {"out_l"},
    {"out_r"}
};

class Clipper final : public Module {
 public:
  void init(double, const Config& cfg) override {
    is_soft_ = cfg_str(cfg, "mode", "hard") == "soft";
    for (auto& os : os_) os.reset();
    for (auto& h : hard_) h.configure(waveshape::Curve::Hard, 0.0f), h.reset();
  }

  void process(const float* ins, float* outs) override {
    const float threshold = sanitize_clamp(ins[2], -120.0f, 0.0f, -1.0f);
    const float drive = sanitize_clamp(ins[3], -40.0f, 40.0f, 0.0f);
    const float mix = sanitize_clamp(ins[4], 0.0f, 1.0f, 1.0f);
    if (db_key_.changed({threshold, drive})) {  // skip pow while dB controls hold
      threshold_linear_ = std::pow(10.0f, threshold / 20.0f);
      drive_linear_ = std::pow(10.0f, drive / 20.0f);
    }
    const float t = threshold_linear_, d = drive_linear_;
    const float inv_t = 1.0f / std::max(t, 1e-9f);
    // Clip at 4x. The dry share is blended in at 4x too, so dry and wet
    // leave through the same decimator, in phase: a parallel blend
    // (master-chain's mix 0.32) has no comb. Blending a delayed 1x dry
    // with the old wet notched 10 kHz by 27 dB.
    // Hard mode also takes first-order ADAA (dsp/waveshape.h): a clamp's
    // corners spray partials past the 4x Nyquist.
    for (int c = 0; c < 2; ++c) {
      waveshape::Shaper& hard = hard_[c];
      outs[c] = os_[c].process(sanitize(ins[c], 0.0f), [&](float x) {
        const float u = x * d * inv_t;
        const float y = t * (is_soft_ ? std::tanh(u) : hard.process(u));
        return x + mix * (y - x);
      });
    }
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Clipper&>(other);
    os_ = o.os_;
    hard_ = o.hard_;
  }

 private:
  bool is_soft_ = false;
  InputKey<2> db_key_;  // threshold, drive -> linear gains
  float threshold_linear_ = 1.0f, drive_linear_ = 1.0f;
  std::array<Oversampler4x, 2> os_{};
  std::array<waveshape::Shaper, 2> hard_{};
};

std::unique_ptr<Module> make() { return std::make_unique<Clipper>(); }

}  // namespace

const ModuleInfo clipper_info{"clipper", kIns, kCfg, kOuts, &make};

}  // namespace ms::dsp

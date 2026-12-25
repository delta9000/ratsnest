#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "dsp/modules.h"
#include "dsp/resonate.h"
#include "dsp/util.h"

// The wooden box under a string: a parallel bank of resonances at fixed
// frequencies, all with the same Q, so that high modes die in milliseconds
// while low ones boom, as wood does. (`modal` gives every mode about the same
// decay time instead, which is a bell.) Local; see docs/attribution.md for the
// measurements behind lib/*-body.sub.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"in", 0.f}, {"size", 0.f}, {"width", 0.6f}};
constexpr ConfigInfo kCfgs[] = {{"freqs", nullptr, ConfigKind::Numbers},
                                {"levels", nullptr, ConfigKind::Numbers},
                                {"q", nullptr, ConfigKind::Number, 20.0}};
constexpr OutputInfo kOuts[] = {{"l"}, {"r"}};
constexpr int kBlock = 32;
constexpr std::size_t kMaxModes = 96;

struct Mode {
  resonate::Svf filter;
  float hz = 0.0f, gain = 0.0f;
  float side = 0.0f;  // +1 or -1 where the two sides hear this mode in
                      // opposite phase, 0 where they agree
};

class Body final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    rate_ = static_cast<float>(rate);
    const auto& freqs = cfg_arr(cfg, "freqs");
    const auto& levels = cfg_arr(cfg, "levels");
    q_ = std::max(static_cast<float>(cfg_num(cfg, "q", 20.0)), 0.5f);
    modes_.assign(std::min({freqs.size(), levels.size(), kMaxModes}), Mode{});
    uint32_t dice = 0x5eedu;
    for (std::size_t i = 0; i < modes_.size(); ++i) {
      Mode& m = modes_[i];
      m.hz = static_cast<float>(freqs[i]);
      // Neighbours pull in opposite directions, so the bank has no hole
      // between them; the filter's peak is q, taken out here.
      m.gain = std::pow(10.0f, static_cast<float>(levels[i]) / 20.0f) / q_ * (i % 2 ? -1.0f : 1.0f);
      // Below about 500 Hz the whole box moves as one and both sides agree.
      if (m.hz > 500.0f) m.side = xorshift32(dice) & 0x10000u ? 1.0f : -1.0f;
    }
    countdown_ = 0;
  }

  void process(const float* ins, float* outs) override {
    if (countdown_ == 0) update_block(ins);
    --countdown_;
    float in = ins[0];
    if (!(in > -1e6f && in < 1e6f)) in = 0.0f;  // a NaN would ring for good
    float mid = 0.0f, side = 0.0f;
    for (Mode& m : modes_) {
      const float y = m.filter.process_bp(in) * m.gain;
      mid += y;
      side += y * m.side;
    }
    outs[0] = mid + width_ * side;
    outs[1] = mid - width_ * side;
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Body&>(other);
    const std::size_t n = std::min(modes_.size(), o.modes_.size());
    for (std::size_t i = 0; i < n; ++i) modes_[i].filter = o.modes_[i].filter;
    countdown_ = 0;
  }

 private:
  void update_block(const float* ins) {
    countdown_ = kBlock;
    const float shift = std::exp2(-clamp_nan(ins[1], -4.0f, 4.0f));
    width_ = clamp_nan(ins[2], 0.0f, 1.0f);
    for (Mode& m : modes_) {
      m.filter.set_f_q_accurate(std::clamp(m.hz * shift / rate_, 1e-5f, 0.49f), q_);
      m.filter.flush_denormals();
    }
  }

  float rate_ = 48000.0f, q_ = 20.0f, width_ = 0.6f;
  std::vector<Mode> modes_;
  int countdown_ = 0;
};

std::string validate_cfg(const Config& cfg) {
  const auto& freqs = cfg_arr(cfg, "freqs");
  if (freqs.empty()) return "body needs `freqs: [...]`, its resonances in Hz";
  if (freqs.size() != cfg_arr(cfg, "levels").size())
    return "body needs one level in dB for each of its freqs";
  if (freqs.size() > kMaxModes) return "body takes at most 96 freqs";
  for (double f : freqs)
    if (!(f > 0.0)) return "body freqs must be above 0 Hz";
  return "";
}

std::unique_ptr<Module> make() { return std::make_unique<Body>(); }
}  // namespace

const ModuleInfo body_info{"body", kIns, kCfgs, kOuts, &make, false, false, &validate_cfg};
}  // namespace ms::dsp

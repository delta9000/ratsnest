#include <algorithm>
#include <cmath>
#include "dsp/modules.h"

namespace ms::dsp {
namespace {
constexpr InputInfo kIns[] = {in_voct("in", 0.f), in_voct("root", 0.f)};
constexpr ConfigInfo kCfg[] = {{"cents", nullptr, ConfigKind::Numbers},
                               {"period", nullptr, ConfigKind::Number, 1200.0}};
constexpr OutputInfo kOuts[] = {{"out"}};
constexpr double kMaxCents = 1e5;

std::string validate(const Config& cfg) {
  const auto& cents = cfg_arr(cfg, "cents");
  if (cents.empty() || cents.size() > 128) return "cents needs 1..128 scale steps";
  for (double c : cents)
    if (!std::isfinite(c) || std::abs(c) > kMaxCents)
      return "cents entries must be finite and within +/-100000";
  const double period = cfg_num(cfg, "period", kCfg[1].def);
  if (!(period > 0.0 && period <= kMaxCents)) return "period must be above 0 and at most 100000 cents";
  return {};
}

// Reads a v/oct input as a count of scale steps, one per semitone, and looks
// each step up in a table of cents that repeats every `period`. The pitch
// between two steps is interpolated, so the map is continuous: a glide stays
// a glide, and an input a rounding error off its step is off by no more.
class Retune final : public Module {
 public:
  void init(double, const Config& cfg) override {
    cents_ = cfg_arr(cfg, "cents");
    if (cents_.empty()) cents_ = {0.0};
    period_ = cfg_num(cfg, "period", kCfg[1].def);
  }
  void process(const float* ins, float* outs) override {
    const double step = 12.0 * static_cast<double>(sanitize_clamp(ins[0], -1000.f, 1000.f));
    const double below = std::floor(step);
    const int k = static_cast<int>(below);
    const double lo = pitch(k);
    const double cents = lo + (step - below) * (pitch(k + 1) - lo);
    outs[0] = static_cast<float>(cents / 1200.0 + static_cast<double>(sanitize(ins[1])));
  }

 private:
  // Scale step k in cents from A3; negative steps count down.
  double pitch(int k) const {
    const int n = static_cast<int>(cents_.size());
    const int degree = (k % n + n) % n;
    return cents_[static_cast<size_t>(degree)] + period_ * ((k - degree) / n);
  }
  std::vector<double> cents_;
  double period_ = 1200.0;
};
std::unique_ptr<Module> make() { return std::make_unique<Retune>(); }
}  // namespace
const ModuleInfo retune_info{"retune", kIns, kCfg, kOuts, &make, false, false, &validate};
}  // namespace ms::dsp

#include "dsp/mastering.h"
#include "dsp/modules.h"
#include "dsp/util.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace ms::dsp {
namespace {
constexpr InputInfo kIns[] = {
    {"in", 0.f},           {"clock", 0.f, false},   {"freeze", 0.f, false},
    {"reset", 0.f, false}, {"length", 16.f, false}, {"rotate", 0.f, false},
    {"transpose", 0.f}};
constexpr ConfigInfo kCfg[] = {{"values", nullptr, ConfigKind::Numbers}};
constexpr OutputInfo kOuts[] = {{"out"},  {"tap1"}, {"tap2"},    {"tap3"},
                                {"trig"}, {"eoc"},  {"position"}};
std::string validate(const Config &cfg) {
  const auto &v = cfg_arr(cfg, "values");
  if (v.size() > 256)
    return "values supports at most 256 steps";
  for (double x : v)
    if (!std::isfinite(x) || std::abs(x) > 1e6)
      return "values must be finite and within +/-1000000";
  return {};
}
class Phrase final : public Module {
public:
  void init(double, const Config &cfg) override {
    const auto &v = cfg_arr(cfg, "values");
    for (size_t i = 0; i < std::min(v.size(), memory_.size()); ++i)
      memory_[i] = static_cast<float>(v[i]);
    values_ = memory_;
  }
  void process(const float *in, float *out) override {
    const auto now = sync_(in[1], in[3]);
    if (now.late) // the clock wrote at the position the reset leaves
      memory_[static_cast<size_t>(position_)] = replaced_;
    if (now.reset)
      position_ = -1;
    const int length =
        static_cast<int>(std::round(sanitize_clamp(in[4], 1, 256, 16)));
    bool eoc = false;
    if (now.tick) {
      const int old = position_;
      position_ = (position_ + 1) % length;
      eoc = old >= 0 && position_ == 0;
      float &slot = memory_[static_cast<size_t>(position_)];
      replaced_ = slot;
      if (in[2] <= .5f)
        slot = sanitize(in[0]);
    }
    const int rotate =
        static_cast<int>(std::round(sanitize_clamp(in[5], -256, 256)));
    for (int tap = 0; tap < 4; ++tap) {
      const int index =
          ((std::max(position_, 0) + rotate - tap) % length + length) % length;
      out[tap] = memory_[static_cast<size_t>(index)] + sanitize(in[6]);
    }
    out[4] = as_gate(now.tick);
    out[5] = eoc ? 1.f : 0.f;
    out[6] = static_cast<float>(std::max(position_, 0));
  }
  void copy_state_from(const Module &other) override {
    const auto &o = static_cast<const Phrase &>(other);
    // A slot whose `values:` entry was edited takes the new value; the rest
    // keep what was captured.
    for (size_t i = 0; i < memory_.size(); ++i)
      if (values_[i] == o.values_[i])
        memory_[i] = o.memory_[i];
    position_ = o.position_;
    replaced_ = o.replaced_;
    sync_ = o.sync_;
  }

private:
  std::array<float, 256> memory_{}, values_{};  // values_: as configured
  int position_ = -1;
  float replaced_ = 0; // what the last clock's write displaced
  ClockReset sync_;
};
std::unique_ptr<Module> make() { return std::make_unique<Phrase>(); }
} // namespace
const ModuleInfo phrase_info{"phrase", kIns,  kCfg,  kOuts,
                             &make,    false, false, &validate};
} // namespace ms::dsp

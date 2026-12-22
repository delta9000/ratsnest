#include <algorithm>
#include <cmath>
#include <cstdint>
#include "dsp/modules.h"
#include "dsp/util.h"

// Concept-inspired by the Music Thing Modular Turing Machine; no firmware
// code was copied. See docs/attribution.md.

namespace ms::dsp {
namespace {
constexpr InputInfo kIns[] = {{"clock", 0.f}, {"write", 0.f}, {"clear", 0.f},
                              {"len", 8.f}, {"prob", 0.1f}};
constexpr ConfigInfo kCfg[] = {{"seed", nullptr}};
constexpr OutputInfo kOuts[] = {{"out"}, {"trig"}, {"bit1"}, {"bit2"},
                                {"bit3"}, {"bit4"}, {"bit5"}, {"bit6"},
                                {"bit7"}, {"bit8"}};
class Turing final : public Module {
 public:
  void init(double, const Config& cfg) override {
    const std::uint32_t seed = cfg_seed(cfg);
    rng_.seed(seed);
    reg_ = static_cast<std::uint16_t>(seed ^ (seed >> 16));
  }
  void process(const float* ins, float* outs) override {
    const bool rising = clock_edge_(ins[0]);
    bool pulse = false;
    if (rising) {
      const int len = round_clamp(ins[3], 1, 16, 8);
      if (ins[2] > 0.5f) {
        reg_ = 0;
      } else {
        bool bit = ((reg_ >> (len - 1)) & 1u) != 0;
        const float p = std::clamp(ins[4], 0.0f, 1.0f);
        if (p >= 1.0f || (p > 0.0f && draw() < p)) bit = !bit;
        if (ins[1] > 0.5f) bit = true;
        // Bits past `len` stay, as in the hardware: a loop shorter than the
        // low byte repeats inside it, so `out` spans 0..1 at any length.
        reg_ = static_cast<std::uint16_t>((static_cast<std::uint32_t>(reg_) << 1) |
                                          static_cast<std::uint32_t>(bit));
        pulse = bit;
      }
    }
    outs[0] = static_cast<float>(reg_ & 0xffu) * (1.0f / 255.0f);
    outs[1] = pulse ? 1.0f : 0.0f;
    for (int i = 0; i < 8; ++i) outs[2 + i] = (reg_ >> i) & 1u ? 1.0f : 0.0f;
  }
  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Turing&>(other);
    rng_.carry(o.rng_); reg_ = o.reg_; clock_edge_ = o.clock_edge_;
 }
 private:
  float draw() { return unit_float(xorshift32(rng_.state)); }
  SeededRng rng_;
  std::uint16_t reg_ = 1;
  RisingEdge clock_edge_;
};
std::unique_ptr<Module> make() { return std::make_unique<Turing>(); }
}  // namespace
const ModuleInfo turing_info{"turing", kIns, kCfg, kOuts, &make};
}  // namespace ms::dsp

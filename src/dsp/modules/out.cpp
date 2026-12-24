#include <algorithm>
#include "dsp/modules.h"

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {
    {"in", 0.f}, {"left", 0.f}, {"right", 0.f}, {"level", 1.f},
    {"ch1", 0.f}, {"ch2", 0.f}, {"ch3", 0.f}, {"ch4", 0.f}, {"ch5", 0.f}, {"ch6", 0.f}, {"ch7", 0.f}, {"ch8", 0.f},
    {"ch9", 0.f}, {"ch10", 0.f}, {"ch11", 0.f}, {"ch12", 0.f}, {"ch13", 0.f}, {"ch14", 0.f}, {"ch15", 0.f}, {"ch16", 0.f}};
constexpr OutputInfo kOuts[] = {
    {"l"}, {"r"}, {"ch3"}, {"ch4"}, {"ch5"}, {"ch6"}, {"ch7"}, {"ch8"},
    {"ch9"}, {"ch10"}, {"ch11"}, {"ch12"}, {"ch13"}, {"ch14"}, {"ch15"}, {"ch16"}};
static_assert(std::size(kOuts) == kMaxChannels && std::size(kIns) == kFirstChannel + kMaxChannels);

class OutModule final : public Module {
 public:
  void process(const float* ins, float* outs) override {
    outs[0] = (ins[1] + ins[0] + ins[4]) * ins[3];
    outs[1] = (ins[2] + ins[0] + ins[5]) * ins[3];
    for (size_t c = 2; c < kMaxChannels; ++c) outs[c] = ins[kFirstChannel + c] * ins[3];
  }
};

std::unique_ptr<Module> make() { return std::make_unique<OutModule>(); }
}  // namespace

const ModuleInfo out_info{"out", kIns, {}, kOuts, &make};
}  // namespace ms::dsp

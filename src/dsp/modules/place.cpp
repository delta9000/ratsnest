#include "dsp/input_key.h"
#include "dsp/mastering.h"
#include "dsp/modules.h"
#include "dsp/spatial.h"

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"in", 0.f}, {"az", 0.f}, {"el", 0.f}, {"dist", 1.f}};
constexpr const char* kSwitch[] = {"off", "on", nullptr};
constexpr ConfigInfo kCfg[] = {{"doppler", kSwitch}, {"rolloff", nullptr}, {"approach", nullptr},
                               {"file", nullptr, ConfigKind::Text}, {"head", nullptr}};
constexpr OutputInfo kOuts[] = {{"l"}, {"r"}, {"room"}};

// One source in the space around a pair of headphones.
class Place final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    doppler_ = cfg_enum(cfg, "doppler", kSwitch) == 1;
    law_ = distance_law(cfg);
    head_.init(rate, cfg_str(cfg, "file", ""), static_cast<float>(cfg_num(cfg, "head", 0.0)));
    ears_.init(head_, rate);
    line_.init(doppler_ ? kFarthest / kSoundSpeed + 0.01 : 0.01, rate);
    block_ = spatial_block(rate);
  }

  void process(const float* in, float* out) override {
    if (tick_ == 0) aim(in);
    const float t = static_cast<float>(++tick_) / static_cast<float>(block_);
    if (tick_ == block_) tick_ = 0;
    const float x = sanitize(in[0]);
    line_.write(x);
    out[0] = out[1] = 0.0f;
    ears_.process(line_, t, out[0], out[1]);
    out[2] = x * (room_from_ + (room_ - room_from_) * t);
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Place&>(other);
    line_.copy_from(o.line_);
    ears_.copy_from(o.ears_);
    room_ = room_from_ = o.room_;
  }

 private:
  void aim(const float* in) {
    room_from_ = room_;
    if (!key_.changed({in[1], in[2], in[3]})) return ears_.settle();
    const Pose p = make_pose(in[1], in[2], in[3]);
    const auto gains = law_.at(p.dist, head_.near_rise(p));
    ears_.aim(head_, p, gains.direct, doppler_ ? p.dist / kSoundSpeed : 0.0f);
    room_ = gains.room;
  }

  Head head_;
  Binaural ears_;
  SincLine line_;
  DistanceLaw law_;
  InputKey<3> key_;
  bool doppler_ = false;
  float room_ = 1.0f, room_from_ = 1.0f;
  int block_ = 32, tick_ = 0;
};

std::unique_ptr<Module> make() { return std::make_unique<Place>(); }
}  // namespace

const ModuleInfo place_info{"place", kIns, kCfg, kOuts, &make};
}  // namespace ms::dsp

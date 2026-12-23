#include <algorithm>
#include <cmath>
#include "dsp/input_key.h"
#include "dsp/modules.h"
#include "dsp/util.h"

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {
    {"trig", 0.f}, {"in", 0.f}, in_secs("rise", 0.01f), in_secs("fall", 0.1f)};
constexpr const char* kCurves[] = {"lin", "exp", "log", "quad", nullptr};
constexpr const char* kCycle[] = {"off", "on", nullptr};
constexpr const char* kSlew[] = {"rate", "time", nullptr};
constexpr ConfigInfo kCfg[] = {{"curve", kCurves}, {"cycle", kCycle}, {"slew", kSlew}};
constexpr OutputInfo kOuts[] = {{"out"}, {"eor"}, {"eoc"}};

class FuncModule final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    rate_ = rate;
    curve_ = cfg_enum(cfg, "curve", kCurves);
    cycle_ = cfg_str(cfg, "cycle", "off") == "on";
    timed_ = cfg_str(cfg, "slew", "rate") == "time";
  }

  void process(const float* ins, float* outs) override {
    outs[1] = 0.0f;
    outs[2] = 0.0f;
    const bool triggered = trig_edge_(ins[0]);
    if (triggered) start_rise();
    rise_.set(ins[2], rate_, timed_);
    fall_.set(ins[3], rate_, timed_);

    if (stage_ == Stage::Rise) {
      progress_ = std::min(1.0, progress_ + rise_.inc);
      level_ = rise_start_ + (1.0 - rise_start_) * shape(progress_, true);
      if (progress_ >= 1.0) {
        level_ = 1.0;
        stage_ = Stage::Fall;
        progress_ = 0.0;
        outs[1] = 1.0f;
      }
    } else if (stage_ == Stage::Fall) {
      progress_ = std::min(1.0, progress_ + fall_.inc);
      level_ = 1.0 - shape(progress_, false);
      if (progress_ >= 1.0) {
        level_ = 0.0;
        outs[2] = 1.0f;
        if (cycle_) start_rise();
        else stage_ = Stage::Idle;
      }
    } else if (timed_) {
      approach(static_cast<double>(ins[1]));
    } else {
      level_ = std::clamp(static_cast<double>(ins[1]), level_ - fall_.inc, level_ + rise_.inc);
    }

    started_ = true;
    outs[0] = static_cast<float>(level_);
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const FuncModule&>(other);
    stage_ = o.stage_;
    level_ = o.level_;
    rise_start_ = o.rise_start_;
    progress_ = o.progress_;
    started_ = o.started_;
    trig_edge_ = o.trig_edge_;
  }

 private:
  enum class Stage { Idle, Rise, Fall };

  // A rise or fall time per sample, memoized while its input holds still:
  // the linear increment, and the one-pole coefficient that covers 99% of
  // any distance in the same time. Double: see env_increment.
  struct Time {
    InputKey<1> key;
    double inc = 1.0, pole = 1.0;
    void set(float seconds, double rate, bool timed) {
      if (!key.changed({seconds})) return;
      inc = env_increment(seconds, rate);
      pole = timed && inc < 1.0 ? -std::expm1(-4.605170185988091 * inc) : 1.0;  // ln 100
    }
  };
  double shape(double x, bool rising) const { return env_curve(curve_, x, rising); }

  // slew: time. The first sample's target is taken as it is, since there is
  // nothing to glide from; a non-finite one is ignored.
  void approach(double target) {
    if (!std::isfinite(target)) return;
    if (!started_) level_ = target;
    level_ += (target - level_) * (target > level_ ? rise_ : fall_).pole;
  }

  void start_rise() {
    rise_start_ = level_;
    progress_ = 0.0;
    stage_ = Stage::Rise;
  }

  double rate_ = 48000.0;
  Stage stage_ = Stage::Idle;
  double level_ = 0.0;
  double rise_start_ = 0.0;
  double progress_ = 0.0;
  RisingEdge trig_edge_;
  int curve_ = 0;
  bool cycle_ = false, timed_ = false;
  bool started_ = false;  // has run: the level is a value to glide from
  Time rise_, fall_;
};

std::unique_ptr<Module> make() { return std::make_unique<FuncModule>(); }
}  // namespace

const ModuleInfo func_info{"func", kIns, kCfg, kOuts, &make};
}  // namespace ms::dsp

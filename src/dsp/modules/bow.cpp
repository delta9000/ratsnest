#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <numbers>
#include "dsp/modules.h"
#include "dsp/oversample.h"
#include "dsp/resonate.h"
#include "dsp/util.h"

// A bowed string: two waveguides that meet at the bow, where the string either
// sticks to the hair or slips under it. It runs at twice the sample rate, because
// capture and release land on whole samples and that jitter is noise on a high
// note. Paper-derived from McIntyre,
// Schumacher and Woodhouse, Schelleng, and Smith; see docs/attribution.md.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {in_hz("freq", 220.f),  in_voct("v_oct", 0.f),
                              {"speed", 0.f},        {"pressure", 0.4f},
                              {"position", 0.15f},   {"brightness", 0.6f},
                              in_secs("decay", 1.f), {"noise", 0.1f}};
constexpr ConfigInfo kCfgs[] = {{"seed", nullptr}};
constexpr OutputInfo kOuts[] = {{"out"}};
constexpr int kBlock = 32;  // samples between reads of the slow controls
constexpr float kMaxDelay = 16376.0f;
constexpr float kStatic = 0.8f, kDynamic = 0.3f;  // friction coefficients
constexpr float kFalloff = 0.1f;  // slip speed at which friction is halfway down

// The bow's contact point. Forces are in units of twice the string's wave
// impedance, so a force f moves the string by exactly f.
class Contact {
 public:
  // String velocity under a bow at speed `bow`, pressed with `normal`, when
  // the arriving waves alone would move the string at `arriving`.
  float operator()(float bow, float arriving, float normal) {
    const float gap = bow - arriving;
    const float d = std::abs(gap);
    const float slip = slip_speed(d, normal);
    // Between capture and release both states fit; the string keeps the one
    // it is in, which is what lets a hard bow play flat and then growl.
    const bool can_stick = d <= normal * kStatic;
    slipping_ = !can_stick || (slipping_ && slip > 0.0f);
    return bow - std::copysign(slipping_ ? slip : 0.0f, gap);
  }

 private:
  // Where the load line d - slip meets the hyperbolic friction curve: the
  // larger root of a quadratic, or 0 if they do not meet while slipping.
  static float slip_speed(float d, float normal) {
    const float b = d - kFalloff - normal * kDynamic;
    const float c = kFalloff * (d - normal * kStatic);
    const float disc = b * b + 4.0f * c;
    return disc < 0.0f ? 0.0f : std::max(0.5f * (b + std::sqrt(disc)), 0.0f);
  }
  bool slipping_ = false;
};

struct Ramp {
  float value = 0.0f, step = 0.0f;
  void aim(float target) { step = (target - value) / (2 * kBlock); }
  float next() { return value += step; }
};

class Bow final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    rate_ = 2.0f * static_cast<float>(rate);
    bridge_.init(16384);
    nut_.init(16384);
    out_dc_.init(1.0f - 2.0f * std::numbers::pi_v<float> * 10.0f / rate_);
    rng_.seed(static_cast<uint32_t>(cfg_num(cfg, "seed", 1.0)));
    hair_gain_ = white_gain(2.0 * rate);
    hair_fc_ = coef(4000.0f);
    contact_ = Contact{};
    half_ = {};
    lp_ = hair_ = 0.0f;
    countdown_ = 0;
    fresh_ = true;
  }

  void process(const float* ins, float* outs) override {
    if (countdown_ == 0) update_block(ins);
    --countdown_;
    const float early = step(ins);
    outs[0] = half_.down(early, step(ins));
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Bow&>(other);
    bridge_.copy_from(o.bridge_);
    nut_.copy_from(o.nut_);
    out_dc_ = o.out_dc_;
    half_ = o.half_;
    rng_.carry(o.rng_);
    contact_ = o.contact_;
    bridge_len_ = o.bridge_len_;
    nut_len_ = o.nut_len_;
    position_ = o.position_;
    loop_gain_ = o.loop_gain_;
    lp_gain_ = o.lp_gain_;
    lp_ = o.lp_;
    hair_ = o.hair_;
    fresh_ = o.fresh_;
    countdown_ = 0;
  }

 private:
  // One tick at the doubled rate.
  float step(const float* ins) {
    const float speed = clamp_nan(ins[2], -4.0f, 4.0f);
    const float position = position_.next();

    // Waves arriving at the bow, each reflected once with its sign turned.
    const float to_bridge = bridge_.read_hermite(bridge_len_.next());
    lp_ += lp_gain_ * (to_bridge - lp_);
    const float from_bridge = -loop_gain_.next() * lp_;
    const float from_nut = -nut_.read_hermite(nut_len_.next());

    const float arriving = from_bridge + from_nut;
    const float push = contact_(speed, arriving, normal_force(speed, position, ins)) - arriving;
    bridge_.write(heal(from_nut + push));
    nut_.write(heal(from_bridge + push));

    // The force on the bridge is the wave that arrives there less the one that
    // leaves. It grows as speed / position; undo the position's share.
    return out_dc_.process((to_bridge - from_bridge) * position);
  }

  // One-pole lowpass gain for a cutoff in Hz.
  float coef(float hz) const {
    return 1.0f - std::exp(-2.0f * std::numbers::pi_v<float> * std::min(hz / rate_, 0.45f));
  }

  // A NaN would circulate forever, and a render has no denormal flush.
  static float heal(float x) {
    const float a = std::abs(x);
    return a > 1e-20f && a < 1e4f ? x : 0.0f;
  }

  // The bow's weight. `pressure` is a share of Schelleng's greatest force for
  // a clean note, which grows with the bow's speed and falls with its distance
  // from the bridge, so a note stays clean as those move.
  float normal_force(float speed, float position, const float* ins) {
    const float pressure = clamp_nan(ins[3], 0.0f, 4.0f);
    hair_ += hair_fc_ * (rng_.bipolar() * hair_gain_ - hair_);
    const float grain = std::max(1.0f + 1.2f * clamp_nan(ins[7], 0.0f, 1.0f) * hair_, 0.0f);
    return pressure * grain * std::abs(speed) / ((kStatic - kDynamic) * position);
  }

  void update_block(const float* ins) {
    countdown_ = kBlock;
    const float hz = clamp_nan(ins[0], 0.0f, 24000.0f) * std::exp2(clamp_nan(ins[1], -10.0f, 10.0f));
    const float f = clamp_nan(hz / rate_, 1.0f / kMaxDelay, 0.1f);
    const float period = 1.0f / f;

    lp_gain_ = coef(1500.0f * std::exp2(3.5f * clamp_nan(ins[5], 0.0f, 1.0f)));
    const float w = 2.0f * std::numbers::pi_v<float> * f;
    const std::complex<float> h = lp_gain_ / (1.0f - (1.0f - lp_gain_) * std::polar(1.0f, -w));
    // The gain that takes the fundamental to -60 dB in `decay` seconds, with
    // what the lowpass already takes given back as far as is safe.
    const float decay = clamp_nan(ins[6], 0.01f, 60.0f);
    const float loss = std::pow(10.0f, -3.0f * period / (decay * rate_));
    const float gain = std::min(loss / std::abs(h), 0.9999f);

    // Each line is a sample longer than its read (the read precedes the
    // write); the nut side also gives up the lowpass's phase delay.
    const float lag = -std::arg(h) / w;
    const float bridge = std::clamp(period * clamp_nan(ins[4], 0.02f, 0.5f), 2.5f, 0.5f * period);
    const float nut = std::clamp(period - lag - bridge, 2.5f, kMaxDelay);
    if (fresh_) {  // no glide from nothing
      bridge_len_.value = bridge - 1.0f;
      nut_len_.value = nut - 1.0f;
      position_.value = bridge * f;
      loop_gain_.value = gain;
      fresh_ = false;
    }
    bridge_len_.aim(bridge - 1.0f);
    nut_len_.aim(nut - 1.0f);
    position_.aim(bridge * f);
    loop_gain_.aim(gain);
  }

  float rate_ = 96000.0f;  // the doubled rate
  resonate::DelayLine bridge_, nut_;  // bow to bridge and back, bow to nut and back
  resonate::DcBlocker out_dc_;
  halfband::Stage<halfband::kStage1> half_;
  resonate::Rng rng_{1u};
  Contact contact_;
  Ramp bridge_len_, nut_len_, position_, loop_gain_;
  float lp_gain_ = 0.5f, lp_ = 0.0f;
  float hair_ = 0.0f, hair_fc_ = 0.4f, hair_gain_ = 1.0f;
  int countdown_ = 0;
  bool fresh_ = true;
};

std::unique_ptr<Module> make() { return std::make_unique<Bow>(); }
}  // namespace

const ModuleInfo bow_info{"bow", kIns, kCfgs, kOuts, &make};
}  // namespace ms::dsp

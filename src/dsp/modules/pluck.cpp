#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include "dsp/modules.h"
#include "dsp/resonate.h"
#include "dsp/util.h"

// A plucked string that decays the way a guitar's does. The pluck is a string
// pulled aside and let go, and the loss is fitted to recorded notes. Paper- and
// data-derived; see docs/attribution.md.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {
    {"in", 0.f},          in_hz("freq", 220.f),  in_voct("v_oct", 0.f), {"strike", 0.f},
    {"vel", 0.8f},        {"position", 0.18f},   {"hardness", 0.5f},    in_secs("decay", 8.f),
    {"highs", 1.f},       {"mute", 0.f},         {"stiffness", 1.f},    {"noise", 0.3f},
    {"pickup", 0.f}};
constexpr ConfigInfo kCfgs[] = {{"seed", nullptr}};
constexpr OutputInfo kOuts[] = {{"out"}};
constexpr int kBlock = 32;
constexpr int kStages = 4;
constexpr float kMaxDelay = 8180.0f;
constexpr double kTau = 2.0 * std::numbers::pi;

// Phase delays in samples at w radians per sample: a one-pole lowpass with
// pole p, and a first-order allpass (a + 1/z) / (1 + a/z).
double lowpass_lag(double p, double w) {
  return std::atan2(p * std::sin(w), 1.0 - p * std::cos(w)) / w;
}
double allpass_lag(double a, double w) {
  return 1.0 - 2.0 / w * std::atan2(a * std::sin(w), 1.0 + a * std::cos(w));
}

// What one trip round the loop does to the string.
struct Trip {
  double pole = 0.0, gain = 0.0, bend = 0.0, delay = 100.0;

  // 1/T60 = a + c f^2, met exactly at the fundamental and at `top`.
  void lose(double f, double top, double rate, double a, double c) {
    const auto per_trip = [&](double hz) { return std::exp(-6.9078 * (a + c * hz * hz) / f); };
    const double low = per_trip(f), ratio = per_trip(top) / low;
    const double c1 = std::cos(kTau * f / rate), c2 = std::cos(kTau * top / rate), t = ratio * ratio;
    // |H|^2 = (1-p)^2 / (1 - 2 p cos w + p^2) at the two points: a quadratic in p.
    const double q = 1.0 - t, b = c1 - t * c2;
    pole = q < 1e-9 ? 0.0 : std::clamp((b - std::sqrt(std::max(b * b - q * q, 0.0))) / q, 0.0, 0.98);
    if (q < 0.0) pole = 0.0;
    gain = std::min(low * std::sqrt(1.0 - 2.0 * pole * c1 + pole * pole) / (1.0 - pole), 0.99999);
  }

  // Allpasses that sharpen partial h to h sqrt(1 + b h^2), then the plain
  // delay that puts the fundamental in tune.
  void tune(double f, double rate, double b) {
    const double period = rate / f, w = kTau / period;
    const double h = std::clamp(std::floor(4500.0 / f), 2.0, 14.0);
    const double wh = std::min(w * h, 2.8);
    const double want = period * (1.0 - std::sqrt((1.0 + b) / (1.0 + b * h * h))) -
                        (lowpass_lag(pole, w) - lowpass_lag(pole, wh));
    double lo = -0.95, hi = 0.0;
    for (int i = 0; i < 14; ++i) {
      const double a = 0.5 * (lo + hi);
      const bool enough = kStages * (allpass_lag(a, w) - allpass_lag(a, wh)) > want;
      const bool fits = kStages * allpass_lag(a, w) < 0.6 * period;
      (enough || !fits ? lo : hi) = a;
    }
    bend = hi;
    delay = std::clamp(period - lowpass_lag(pole, w) - kStages * allpass_lag(bend, w), 2.0,
                       double(kMaxDelay));
  }
};

// The string moving in one plane.
class Plane {
 public:
  void init() { line_.init(8192); reset(); }
  void reset() {
    line_.clear();
    lp_ = 0.0f;
    std::fill(std::begin(ap_), std::end(ap_), 0.0f);
    fresh_ = true;
  }
  void aim(const Trip& t) {
    const auto len = static_cast<float>(t.delay) - 1.0f;  // read precedes write
    if (fresh_) len_ = len;
    fresh_ = false;
    step_ = (len - len_) / kBlock;
    pole_ = static_cast<float>(t.pole);
    gain_ = static_cast<float>(t.gain);
    bend_ = static_cast<float>(t.bend);
  }
  float step(float push, float hold) {
    len_ += step_;
    lp_ += (1.0f - pole_) * (line_.read_hermite(len_) - lp_);
    float y = gain_ * lp_;
    for (float& s : ap_) {
      const float o = bend_ * y + s;
      s = y - bend_ * o;
      y = o;
    }
    y = y * hold + push;
    const float size = std::abs(y);
    if (!(size > 1e-20f && size < 1e4f)) y = 0.0f;  // NaN, runaway or denormal
    line_.write(y);
    return y;
  }
  // The wave on its way back from the far end, `share` of a period ago.
  float echo(float share) const { return line_.read_linear(std::max(share * len_, 1.0f)); }
  void copy_from(const Plane& o) {
    line_.copy_from(o.line_);
    lp_ = o.lp_;
    std::copy(std::begin(o.ap_), std::end(o.ap_), std::begin(ap_));
    len_ = o.len_;
    fresh_ = o.fresh_;
  }

 private:
  resonate::DelayLine line_;
  float lp_ = 0.0f, ap_[kStages] = {}, pole_ = 0.0f, gain_ = 0.0f, bend_ = 0.0f;
  float len_ = 100.0f, step_ = 0.0f;
  bool fresh_ = true;
};

// A string pulled into a corner and let go sends the bridge a pulse each
// period, as wide as the corner's share of the string. This makes the first.
struct Release {
  float left = 0.0f, period = 1.0f, corner = 0.2f, level = 0.0f, soft = 0.5f, scrape = 0.0f;
  float s1 = 0.0f, s2 = 0.0f;

  float next(float noise, float scrape_fade) {
    float x = 0.0f;
    if (left > 0.0f) {
      // Partial last sample: the pulse has no DC at any pitch.
      const float t = period - left, share = std::min(left, 1.0f);
      const float in = std::clamp(corner * period - t, 0.0f, 1.0f);
      x = level * (in - corner) * share;
      left -= 1.0f;
    }
    x += noise * scrape;
    scrape = scrape > 1e-6f ? scrape * scrape_fade : 0.0f;
    s1 += soft * (x - s1);
    s2 += soft * (s1 - s2);
    if (std::abs(s2) < 1e-20f) s1 = s2 = 0.0f;
    return s2;
  }
};

class Pluck final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    rate_ = static_cast<float>(rate);
    scrape_fade_ = std::exp(-1.0f / (0.004f * rate_));
    noise_gain_ = white_gain(rate);
    rng_.seed(static_cast<uint32_t>(cfg_num(cfg, "seed", 1.0)));
    across_.init();
    along_.init();
    dc_.init(1.0f - static_cast<float>(kTau) * 20.0f / rate_);
    release_ = Release{};
    strike_ = RisingEdge{};
    countdown_ = 0;
    struck_ = false;
  }

  void process(const float* ins, float* outs) override {
    // A strike starts a new block, so it takes the pitch that came with it; at
    // most once per block, which bounds the cost.
    const bool strike = strike_(ins[3]);
    const bool early = strike && !struck_ && countdown_ > 0;
    if (countdown_ == 0 || early) {
      update_block(ins);
      struck_ = early;
    }
    --countdown_;
    if (strike) pluck(ins);

    // The finger or pick stops the string for the period in which it plucks.
    const float hold = release_.left > 0.0f ? 0.1f : 1.0f;
    const float push = release_.next(rng_.bipolar() * noise_gain_, scrape_fade_) + clamp_nan(ins[0], -1e3f, 1e3f);
    // Across the top the bridge gives, so that plane is loud and dies first;
    // along it the string rings on, quieter.
    float y = 0.8f * across_.step(push, hold) + 0.4f * along_.step(push, hold);
    // A magnet senses the string moving above it: what is there now less what
    // comes back, so partials with a still point there go missing.
    if (pickup_ > 0.0f) y -= 0.8f * across_.echo(pickup_) + 0.4f * along_.echo(pickup_);
    outs[0] = dc_.process(y);
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Pluck&>(other);
    across_.copy_from(o.across_);
    along_.copy_from(o.along_);
    release_ = o.release_;
    dc_ = o.dc_;
    rng_.carry(o.rng_);
    strike_ = o.strike_;
    period_ = o.period_;
    countdown_ = 0;
    struck_ = false;
  }

 private:
  void pluck(const float* ins) {
    const float vel = clamp_nan(ins[4], 0.0f, 2.0f);
    // No two plucks land in the same place.
    const float corner = clamp_nan(ins[5], 0.02f, 0.5f) * (1.0f + 0.12f * rng_.bipolar());
    release_.period = release_.left = period_;
    release_.corner = corner;
    release_.level = vel * (1.0f + 0.05f * rng_.bipolar());
    release_.scrape = 0.5f * vel * clamp_nan(ins[11], 0.0f, 1.0f);
    // A harder pluck is a brighter one.
    const float hz = 700.0f * std::exp2(4.5f * clamp_nan(ins[6], 0.0f, 1.0f) + 1.5f * (vel - 0.8f));
    release_.soft = 1.0f - std::exp(-static_cast<float>(kTau) * std::min(hz / rate_, 0.45f));
  }

  void update_block(const float* ins) {
    countdown_ = kBlock;
    const double hz = clamp_nan(ins[1], 0.0f, 24000.0f) * std::exp2(clamp_nan(ins[2], -10.0f, 10.0f));
    const double f = clamp_nan(hz, double(rate_) / 8000.0, 0.1 * double(rate_));
    period_ = static_cast<float>(rate_ / f);
    pickup_ = clamp_nan(ins[12], 0.0f, 0.5f);
    const double mute = clamp_nan(ins[9], 0.0f, 1.0f);
    // Fitted to 37 recorded classical-guitar notes: thicker, lower strings hold
    // their fundamental longer and lose their top sooner.
    const double slow = std::sqrt(f / 220.0) / clamp_nan(ins[7], 0.02f, 100.0f) + 16.0 * mute * mute;
    const double fast = 3.1e-5 / f / clamp_nan(ins[8], 0.05f, 20.0f) + 3e-6 * mute;
    const double top = std::min(std::max(4000.0, 6.0 * f), 0.4 * double(rate_));
    const double bend = 1e-4 * clamp_nan(ins[10], 0.0f, 50.0f);
    Trip t;
    t.lose(f, top, rate_, 2.5 * slow, fast);
    t.tune(f, rate_, bend);
    across_.aim(t);
    t.lose(f, top, rate_, slow, fast);
    t.tune(f * 1.0003, rate_, bend);
    along_.aim(t);
  }

  float rate_ = 48000.0f, scrape_fade_ = 0.99f, noise_gain_ = 1.0f, period_ = 200.0f, pickup_ = 0.0f;
  Plane across_, along_;
  Release release_;
  resonate::DcBlocker dc_;
  resonate::Rng rng_{1u};
  RisingEdge strike_;
  int countdown_ = 0;
  bool struck_ = false;  // this block was started by a strike
};

std::unique_ptr<Module> make() { return std::make_unique<Pluck>(); }
}  // namespace

const ModuleInfo pluck_info{"pluck", kIns, kCfgs, kOuts, &make};
}  // namespace ms::dsp

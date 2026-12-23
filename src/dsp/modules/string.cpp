#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <numbers>
#include "dsp/modules.h"
#include "dsp/resonate.h"
#include "dsp/util.h"

// Code-derived from Mutable Instruments Rings (MIT), substantially adapted.
// See docs/attribution.md and THIRD_PARTY_NOTICES.md.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"in", 0.f},          in_hz("freq", 220.f),
                              in_voct("v_oct", 0.f),       {"strike", 0.f},
                              {"structure", 0.25f}, {"brightness", 0.5f},
                              {"damping", 0.5f},    {"position", 0.25f}};
constexpr ConfigInfo kCfgs[] = {{"seed", nullptr}};
constexpr OutputInfo kOuts[] = {{"out"}, {"aux"}};
constexpr int kBlock = 32;
// 8192-sample line: reaches ~5.9 Hz at 48 kHz, so Rings' sub-11.7 Hz
// linear upsampler is not needed. 4 guard samples for the Hermite read.
constexpr float kMaxDelay = 8188.0f;

class StringModule final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    rate_ = static_cast<float>(rate);
    fir_scale_ = static_cast<float>((rate / 48000.0) * (rate / 48000.0));
    line_.init(8192);
    stretch_.init(4096);  // holds up to 0.475 * kMaxDelay allpass samples
    fir_.reset();
    iir_.reset();
    exciter_.reset();
    const auto seed = static_cast<uint32_t>(cfg_num(cfg, "seed", 1.0));
    plucker_.init(seed, white_gain(rate), samples_per_48k(rate));
    noise_rng_.seed(seed ^ 0x9e3779b9u);
    exc_dc_.init(1.0f - 10.0f / rate_);
    bridge_dc_.init(1.0f - 20.0f / rate_);
    delay_ = -1.0f;  // sentinel: snap interpolators on the first block
    delay_step_ = 0.0f;
    delay_target_ = 218.0f;
    position_ = 0.25f;
    position_step_ = 0.0f;
    dispersion_ = 0.0f;
    dispersion_step_ = 0.0f;
    lag_ = 3.0f;
    lag_step_ = 0.0f;
    f_ = 220.0f / rate_;
    exc_fc_ = 0.05f;
    noise_filter_ = 0.0f;
    pos_raw_ = 0.25f;
    dispersion_noise_ = 0.0f;
    curved_bridge_ = 0.0f;
    strike_edge_ = RisingEdge{};
    countdown_ = 0;
    struck_ = false;
  }

  void process(const float* ins, float* outs) override {
    // A strike starts a new block, so it plucks at the pitch and tone that
    // came with it; at most once per block, which bounds the cost.
    const bool strike = strike_edge_(ins[3]);
    const bool early = strike && !struck_ && countdown_ > 0;
    if (countdown_ == 0 || early) {
      update_block(ins);
      struck_ = early;
    }
    --countdown_;

    if (strike) {
      // Effective f0 from the clamped delay: hostile freq cannot request a
      // multi-minute noise burst.
      plucker_.trigger(1.0f / delay_target_, 8.0f * exc_fc_, pos_raw_);
    }

    // Per-sample interpolation of block-rate targets (zipper control).
    delay_ += delay_step_;
    position_ += position_step_;
    dispersion_ += dispersion_step_;
    lag_ += lag_step_;

    // The pickup tap is a share of the whole period, so of delay_, not of the
    // line's part of the loop.
    const float comb_delay =
        std::clamp(delay_ * position_, 0.0f, kMaxDelay);
    float s = read_string(delay_);
    s += excite(ins[0]);
    s = fir_.process(s);
    s = iir_.process_lp(s);
    // Heal the loop: a NaN/inf write would otherwise circulate forever.
    if (!(s > -1e6f && s < 1e6f)) s = 0.0f;
    if (std::abs(s) < 1e-20f) s = 0.0f;  // denormal flush (render has no FTZ)
    line_.write(s);

    const float tap = line_.read_linear(comb_delay);
    outs[0] = s - tap;  // pluck-position comb (Rings' poly voice output)
    outs[1] = tap;
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const StringModule&>(other);
    line_.copy_from(o.line_);
    stretch_.copy_from(o.stretch_);
    fir_ = o.fir_;
    iir_ = o.iir_;
    exciter_ = o.exciter_;
    plucker_.copy_from(o.plucker_);
    noise_rng_.carry(o.noise_rng_);
    exc_dc_ = o.exc_dc_;
    bridge_dc_ = o.bridge_dc_;
    delay_ = o.delay_;
    delay_step_ = o.delay_step_;
    delay_target_ = o.delay_target_;
    position_ = o.position_;
    position_step_ = o.position_step_;
    dispersion_ = o.dispersion_;
    dispersion_step_ = o.dispersion_step_;
    lag_ = o.lag_;
    lag_step_ = o.lag_step_;
    f_ = o.f_;
    exc_fc_ = o.exc_fc_;
    noise_filter_ = o.noise_filter_;
    pos_raw_ = o.pos_raw_;
    dispersion_noise_ = o.dispersion_noise_;
    curved_bridge_ = o.curved_bridge_;
    strike_edge_ = o.strike_edge_;
    countdown_ = 0;
    struck_ = o.struck_;
  }

 private:
  // Length of the dispersion allpass's tap, as a share of the period.
  static float stretch_point(float d) {
    return d <= 0.0f ? 0.0f : d * (2.0f - d) * 0.475f;
  }
  static float allpass_gain(float d) {
    return d <= 0.0f ? 0.0f : -0.618f * d / (0.15f + d);
  }

  // Reads the loop, `delay` samples round, through the dispersion path. It
  // runs unconditionally; at dispersion == 0 the allpass is a one-sample delay
  // and the rest a plain Hermite read (the RNG still advances, keeping seeds
  // comparable across structure values).
  float read_string(float delay) {
    const float d = dispersion_;
    float noise = noise_rng_.bipolar();
    noise *= 1.0f / (0.2f + noise_filter_);
    dispersion_noise_ += noise_filter_ * (noise - dispersion_noise_);

    float noise_amount = d > 0.75f ? 4.0f * (d - 0.75f) : 0.0f;
    noise_amount = noise_amount * noise_amount * 0.025f;
    const float ac_amount = d < 0.0f ? -d : 0.0f;
    const float bridge_curving = ac_amount * ac_amount * 0.01f;

    float delay_fm = 1.0f;
    delay_fm += dispersion_noise_ * noise_amount;
    delay_fm -= curved_bridge_ * bridge_curving;
    delay *= delay_fm;
    if (!(delay >= 4.0f)) delay = 4.0f;
    if (delay > kMaxDelay) delay = kMaxDelay;

    // The allpass tap is whole samples; the main read takes up the rest.
    const auto ap_delay = static_cast<std::size_t>(delay * stretch_point(d));
    float s = line_.read_hermite(
        std::max(delay - static_cast<float>(ap_delay) - lag_, 1.0f));
    s = stretch_.allpass(s, ap_delay, allpass_gain(d));
    const float s_ac = bridge_dc_.process(s);
    s += ac_amount * (s_ac - s);
    // Curved-bridge nonlinearity: dead-zoned asymmetric rectifier whose
    // output FMs the delay on the next sample (gong/sitar behavior).
    const float value = std::abs(s) - 0.025f;
    const float sign = s > 0.0f ? 1.0f : -1.5f;
    curved_bridge_ = (std::abs(value) + value) * sign;
    return s;
  }

  // Excitation: external audio (headroom-scaled, brightness lowpass) plus
  // the pluck burst, DC-blocked, summed into the loop.
  float excite(float in) {
    float exc = in;
    if (!(exc > -1e6f && exc < 1e6f)) exc = 0.0f;
    exc = exciter_.process_lp(exc * 0.70710678f);
    exc += plucker_.process();
    return exc_dc_.process(exc);
  }

  // Samples the loop takes round at pitch f beyond its two delay settings (the
  // Hermite read and the allpass tap): one each for reading the line before
  // writing it, for the allpass's own line and for the FIR, plus the phase
  // delay of the loop's filters. Those are evaluated at the ringing partial,
  // z = e^(decay + iw), since a fast decay bends their phase.
  float loop_lag(float f, float g_loop, float b, float d) const {
    constexpr float tau = 2.0f * std::numbers::pi_v<float>;
    const float tap = std::floor(stretch_point(d) / f) + 1.0f;
    const float gain = allpass_gain(d);
    const float w = tau * f;
    float decay = 0.0f;
    std::complex<float> h;
    for (int i = 0; i < 2; ++i) {
      const auto z = std::polar(std::exp(decay), w);
      h = resonate::DampingFir::response(g_loop, b, z) * iir_.lp_response(z);
      if (d < 0.0f) h *= 1.0f + d - d * bridge_dc_.response(z);
      if (d > 0.0f) {
        const auto a = std::polar(std::exp(decay * tap), w * tap);
        h *= (1.0f - gain * a) / (1.0f - gain / a);
      }
      // No pitch is left to place past a neper per period.
      decay = f * std::max(std::log(std::abs(h)), -1.0f);
    }
    return 3.0f - std::arg(h) / w;
  }

  void update_block(const float* ins) {
    countdown_ = kBlock;
    const float freq = clamp_nan(ins[1], 0.0f, 24000.0f);
    const float voct = clamp_nan(ins[2], -10.0f, 10.0f);
    float f = freq * std::exp2(voct) / rate_;
    // Clamp through the delay line's reach: [4, kMaxDelay] samples.
    f = clamp_nan(f, 1.0f / kMaxDelay, 0.25f);
    f_ = f;
    delay_target_ = 1.0f / f;

    const float structure = clamp_nan(ins[4], 0.0f, 0.9995f);
    const float b_knob = clamp_nan(ins[5], 0.0f, 1.0f);
    const float damping = clamp_nan(ins[6], 0.0f, 1.0f);
    pos_raw_ = clamp_nan(ins[7], 0.0f, 1.0f);
    const float folded = 0.5f - 0.98f * std::abs(pos_raw_ - 0.5f);

    // Loop gain from target RT60 (string.cc): decay time exponential in
    // the damping knob, 0.07 s .. ~18 s.
    const float lf = damping * (2.0f - damping);
    const float rt60 = 0.07f * resonate::semitones_to_ratio(lf * 96.0f) * rate_;
    float g_loop = resonate::semitones_to_ratio(
        std::max(-120.0f * delay_target_ / rt60, -127.0f));
    float b = b_knob * b_knob;
    noise_filter_ = resonate::semitones_to_ratio((b_knob - 1.0f) * 48.0f);
    const float damping_cutoff = std::min(
        24.0f + damping * damping * 48.0f + b_knob * b_knob * 24.0f, 84.0f);
    float damping_f =
        std::min(f * resonate::semitones_to_ratio(damping_cutoff), 0.499f);

    // Crossfade to a lossless loop at the top of the damping range.
    if (damping >= 0.95f) {
      const float to_inf = 20.0f * (damping - 0.95f);
      g_loop += to_inf * (1.0f - g_loop);
      b += to_inf * (1.0f - b);
      damping_f += to_inf * (0.4999f - damping_f);
    }

    // The loop FIR's rolloff, 1 - (1-b)*w^2/4 near DC, is in cycles per
    // sample; widening (1-b) by (rate/48k)^2 puts it at the same Hz at every
    // rate (Rings runs at 48 kHz; unchanged there). b >= -1 keeps |H| <= 1.
    b = std::max(-1.0f, b - (1.0f - b) * (fir_scale_ - 1.0f));
    fir_.configure(g_loop, b, kBlock);
    iir_.set_f_q_accurate(damping_f, 0.5f);
    iir_.flush_denormals();
    exciter_.flush_denormals();
    if (std::abs(dispersion_noise_) < 1e-20f) dispersion_noise_ = 0.0f;
    if (std::abs(curved_bridge_) < 1e-20f) curved_bridge_ = 0.0f;

    const float disp_target = resonate::dispersion_from_structure(structure);
    const float lag_target = loop_lag(f, g_loop, b, disp_target);

    // Exciter lowpass: same f-tracking brightness mapping as modal.
    const float c = b_knob * (2.0f - b_knob);
    exc_fc_ = std::clamp(f * resonate::semitones_to_ratio((c - 0.5f) * 96.0f),
                         1e-5f, 0.499f);
    exciter_.set_f_q_fast(exc_fc_, 1.5f);

    if (delay_ < 0.0f) {  // first block: snap, no glide from the sentinel
      delay_ = delay_target_;
      position_ = folded;
      dispersion_ = disp_target;
      lag_ = lag_target;
    }
    constexpr float inv = 1.0f / kBlock;
    delay_step_ = (delay_target_ - delay_) * inv;
    position_step_ = (folded - position_) * inv;
    dispersion_step_ = (disp_target - dispersion_) * inv;
    lag_step_ = (lag_target - lag_) * inv;
  }

  float rate_ = 48000.0f;
  float fir_scale_ = 1.0f;
  resonate::DelayLine line_;
  resonate::DelayLine stretch_;
  resonate::DampingFir fir_;
  resonate::Svf iir_;
  resonate::Svf exciter_;
  resonate::Plucker plucker_;
  resonate::Rng noise_rng_{1u};
  resonate::DcBlocker exc_dc_;
  resonate::DcBlocker bridge_dc_;
  float delay_ = -1.0f;
  float delay_step_ = 0.0f;
  float delay_target_ = 218.0f;
  float position_ = 0.25f;
  float position_step_ = 0.0f;
  float dispersion_ = 0.0f;
  float dispersion_step_ = 0.0f;
  float lag_ = 3.0f;
  float lag_step_ = 0.0f;
  float f_ = 0.0f;
  float exc_fc_ = 0.05f;
  float noise_filter_ = 0.0f;
  float pos_raw_ = 0.25f;
  float dispersion_noise_ = 0.0f;
  float curved_bridge_ = 0.0f;
  RisingEdge strike_edge_;
  int countdown_ = 0;
  bool struck_ = false;  // this block was started by a strike
};

std::unique_ptr<Module> make() { return std::make_unique<StringModule>(); }
}  // namespace

const ModuleInfo string_info{"string", kIns, kCfgs, kOuts, &make};
}  // namespace ms::dsp

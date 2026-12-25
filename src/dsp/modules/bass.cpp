#include <algorithm>
#include <array>
#include <cmath>
#include "dsp/modules.h"
#include "dsp/plucked.h"

// The electric bass: its own weights for the plucked-string engine. See
// docs/attribution.md ("bass") for the recordings.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"gate", 0.f, false}, in_voct("voct", 0.f), {"vel", 0.f},
                              {"string", 0.f, false}, {"decay", 1.f},     {"body", 1.f},
                              {"noise", 1.f},       in_secs("release", 0.12f), {"mute", 0.f},
                              {"bend", 0.f},        {"vibrato", 0.f},         in_secs("glide", 0.45f),
                              {"pick", 0.f},        {"tone", 1.f}};
constexpr ConfigInfo kCfgs[] = {{"seed", nullptr, ConfigKind::Number, 1.0, /*per_voice=*/false}};
constexpr OutputInfo kOuts[] = {{"out"}};

using namespace plucked;
constexpr int kStrings = 4, kTouches = 2;
constexpr int kViews = 4;  // learned curves over log frequency that the network reads
constexpr int kMore = 1 + kViews;
constexpr int kKnots = 14, kThumps = 2, kThumpFeats = 1 + kStrings + 2 * kTouches;

// Everything learned from one bass; tools/train_guitar.py writes the values.
struct BassNet {
  float stiff[kStrings];  // of each open string; it doubles every six frets
  float pluck[1];         // where the open string is plucked, share of its length
  float embed[kStrings * kEmbed];
  float w0[kHidden * (kFeats + kMore)], b0[kHidden];
  float w1[kHidden * kHidden], b1[kHidden];
  float w2[kOutputs * kHidden], b2[kOutputs];
  float body[kTable], damp[kTable];  // level and decay against log frequency
  float pickup[1];                   // where a pickup hears the open string, share of its length
  float views[kViews][kTable];
  // Where finger, pick and pickup are on the open string, from the bridge; the
  // starting phases' curve over log frequency; and in seconds, the instant
  // those phases are for, and how long a finger and a pick take to let go.
  float attack_spots[3], attack_curve[kKnots], attack_swell[3];
  // Two dead thumps. Their kicks, all real parts and then all imaginary ones,
  // are linear in the place and the touches.
  float attack_hz[kThumps], attack_decay[kThumps];
  float attack_w[2 * kThumps * kThumpFeats], attack_b[2 * kThumps];
  // What a pick and a closed tone knob add.
  float touch[kTouches * kHidden];
};
#include "dsp/bass.inc"

struct BassStrings {
  using Weights = BassNet;
  static constexpr int kStrings = 4, kFrets = 12, kPartials = 80, kTouches = 2, kMore = 1 + kViews;
  static constexpr float kOpen[kStrings] = {28, 33, 38, 43};        // MIDI, E A D G
  static constexpr float kLogLo = 3.4011974f, kLogHi = 9.6803440f;  // ln 30, ln 16000
  static constexpr float kOutGain = 0.85f, kHiss = 0.0f;  // a hard low E peaks near -10 dBFS
  static constexpr float kVelPower = 0.332f;  // of the lowest partials: 2 dB a doubling
  static std::array<float, kMore> more(const BassNet& net, const Note& n, float k, float log_hz) {
    const float comb = std::sin(kPi * k * net.pickup[0] * std::exp2(n.fret / 12.0f));
    std::array<float, kMore> x{std::log(comb * comb + 0.02f) / 3.0f};
    for (std::size_t v = 0; v < kViews; ++v) x[1 + v] = curve(net.views[v], kLogLo, kLogHi, log_hz);
    return x;
  }
  static float swell(float u) { return 0.5f - 0.5f * std::cos(kPi * u); }
  static float sharp(const Note& n) { return 10.0f * std::pow(n.vel, 4.0f) * std::pow(n.f0 / 41.203f, -1.2f); }
  // Repeated plucks of a recorded bass differ less than two of its frets do.
  static constexpr float kPlace = 0.83f, kChance = 0.55f;
  static float scatter(float k) { return std::min(1.2f * std::sqrt(k), 6.2f); }  // measured
  static std::array<float, kTouches> touch(const float* ins) {
    return {clamp_nan(ins[kOwn], 0.0f, 1.0f), 1.0f - clamp_nan(ins[kOwn + 1], 0.0f, 1.0f)};
  }
};

// The rules for `vel`, `mute` and `sharp` come from other basses, as the change
// between two notes of one bass at one place; tools/fit_touch.py fits them.
class Bass final : public Plucked<BassStrings> {
  void init(double rate, const Config& cfg) override { begin(rate, cfg, kBass); }

  void attack(const Note& n, const Touch& touch, const float* ins, float gain) override {
    const float pick = touch[0], palm = clamp_nan(ins[kMute], 0.0f, 1.0f), octave = n.fret / 12.0f;
    // No two plucks land on the same spot; 5 percent is a guess.
    spot_ = kPi * std::exp2(octave) * std::lerp(net_->attack_spots[0], net_->attack_spots[1], pick) * (1.0f + 0.05f * bipolar());
    pickup_ = kPi * std::exp2(octave) * net_->attack_spots[2];
    shelf_ = 36.0f * (n.vel - 0.7f);
    palm_ = 0.058f * palm * palm;
    set_swell(std::lerp(net_->attack_swell[1], net_->attack_swell[2], pick));

    std::array<float, kThumpFeats> x{};
    x[0] = octave;
    x[static_cast<std::size_t>(1 + n.string)] = 1.0f;
    for (std::size_t t = 0; t < kTouches; ++t) {
      x[1 + kStrings + t] = touch[t];
      x[1 + kStrings + kTouches + t] = octave * touch[t];
    }
    std::array<float, 2 * kThumps> kick;
    for (std::size_t o = 0; o < kick.size(); ++o) {
      kick[o] = net_->attack_b[o];
      for (std::size_t i = 0; i < x.size(); ++i) kick[o] += net_->attack_w[o * x.size() + i] * x[i];
    }
    // `body` is the low thump, `noise` the knock above it.
    for (std::size_t m = 0; m < kThumps; ++m) {
      const float re = kick[m], im = kick[m + kThumps], hz = net_->attack_hz[m];
      const float level = gain * db_gain(harder(hz)) * clamp_nan(ins[m == 0 ? kBody : kNoise], 0.0f, 4.0f);
      set_pole(static_cast<int>(m), level * std::hypot(re, im), std::atan2(im, re), hz, net_->attack_decay[m] + palm_ * hz);
    }
  }

  // A solid body scrambles nothing: a partial starts up or down as the places
  // of the pluck and the pickup fall on its wave, plus one curve for all.
  void start(Partial& p) override {
    constexpr float lo = 3.5553481f, hi = 8.2940496f;  // ln 35, ln 4000
    const bool down = std::sin(p.k * spot_) * std::sin(p.k * pickup_) < 0.0f;
    // The angle the two modes make together, which is what was measured.
    const float ahead = std::atan2(p.share * std::sin(p.twist), 1.0f - p.share + p.share * std::cos(p.twist));
    p.phase = (down ? kPi : 0.0f) + curve(net_->attack_curve, lo, hi, std::log(p.hz)) - 2.0f * kPi * p.hz * net_->attack_swell[0] - ahead;
    p.db += harder(p.hz);
    p.slow += palm_ * p.hz;
    p.fast += palm_ * p.hz;
  }

  // The dB a harder pluck adds here beyond what it adds to the lowest partials.
  float harder(float hz) const { return shelf_ / (1.0f + std::pow(500.0f / hz, 2.5f)); }

  float spot_ = 0.0f, pickup_ = 0.0f, shelf_ = 0.0f, palm_ = 0.0f;  // of the pluck being written
};

std::unique_ptr<Module> make() { return std::make_unique<Bass>(); }
}  // namespace

const ModuleInfo bass_info{"bass", kIns, kCfgs, kOuts, &make};
}  // namespace ms::dsp

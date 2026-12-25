#include <array>
#include "dsp/modules.h"
#include "dsp/plucked.h"

// The guitars: three sets of weights for the plucked-string engine. See
// docs/attribution.md ("guitar") for the recordings.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"gate", 0.f, false}, in_voct("voct", 0.f), {"vel", 0.f},
                              {"string", 0.f, false}, {"decay", 1.f},     {"body", 1.f},
                              {"noise", 1.f},       in_secs("release", 0.12f), {"mute", 0.f},
                              {"bend", 0.f},        {"vibrato", 0.f},         in_secs("glide", 0.45f)};
// The seed is the instrument, so every voice of a group shares it.
constexpr const char* kGuitars[] = {"nylon", "steel", "electric", nullptr};
constexpr ConfigInfo kCfgs[] = {{"strings", kGuitars},
                                {"seed", nullptr, ConfigKind::Number, 1.0, /*per_voice=*/false}};
constexpr OutputInfo kOuts[] = {{"out"}};
constexpr int kStrings = 6, kTouches = 1;
constexpr float kNoiseTrim = 0.7f;  // matches the pluck of notes kept out of training
constexpr int kModes = 6, kBands = 10, kAttackHidden = 16;
using namespace plucked;
static_assert(kModes <= kLanes && kBands <= kBandLanes);

// Everything learned from one guitar; tools/train_guitar.py writes the values.
struct GuitarNet {
  float stiff[kStrings];  // of each open string; it doubles every six frets
  float pluck[1];         // where the open string is plucked, share of its length
  float embed[kStrings * kEmbed];
  float w0[kHidden * kFeats], b0[kHidden];
  float w1[kHidden * kHidden], b1[kHidden];
  float w2[kOutputs * kHidden], b2[kOutputs];
  float body[kTable], damp[kTable];  // level and decay against log frequency
  float attack_w0[kAttackHidden * (2 + kStrings)], attack_b0[kAttackHidden];
  float attack_w1[(kModes + 2 * kBands) * kAttackHidden], attack_b1[kModes + 2 * kBands];
  float attack_hz[kModes], attack_decay[kModes], attack_phase[kModes];
  float attack_noise_hz[kBands], attack_noise_width[kBands];
  // What a palm on the strings adds; only the electric was recorded with one.
  float touch[kHidden] = {}, attack_mute[kAttackHidden] = {};
  // How far the partials' starting phases stray, share of a full turn. A body
  // scrambles them; a pickup hears the pluck's own edge.
  float stray[1] = {1.0f};
};
#include "dsp/guitar_nylon.inc"
#include "dsp/guitar_steel.inc"
#include "dsp/guitar_electric.inc"
constexpr const GuitarNet* kNets[] = {&kNylon, &kSteel, &kElectric};

struct GuitarStrings {
  using Weights = GuitarNet;
  static constexpr int kStrings = 6, kFrets = 19, kPartials = 80, kTouches = 1, kMore = 0;
  static constexpr float kOpen[kStrings] = {40, 45, 50, 55, 59, 64};  // MIDI, E A D G B E
  static constexpr float kLogLo = 4.0943446f, kLogHi = 9.6803440f;    // ln 60, ln 16000
  static constexpr float kOutGain = 0.7f;    // a hard low E peaks near -10 dBFS
  static constexpr float kVelPower = 1.25f;  // fitted to pp, mf, ff
  static constexpr float kHiss = 0.3f;
  static std::array<float, 0> more(const GuitarNet&, const Note&, float, float) { return {}; }
  static float swell(float u) { return u; }
  static float sharp(const Note& n) { return 3.5f * n.vel * n.vel; }
  static constexpr float kPlace = 0.55f, kChance = 0.83f;
  static float scatter(float k) { return 0.6f * std::min(2.9f + 2.7f * std::log2(k), 10.5f); }
  static std::array<float, kTouches> touch(const float* ins) { return {clamp_nan(ins[kMute], 0.0f, 1.0f)}; }
};

class Guitar final : public Plucked<GuitarStrings> {
  void init(double rate, const Config& cfg) override {
    const GuitarNet* net = kNets[cfg_enum(cfg, "strings", kGuitars)];
    // Only the electric was recorded with a palm on it.
    begin(rate, cfg, *net, net == &kElectric ? nullptr : &kElectric);
  }

  void start(Partial& p) override { p.phase = kPi * net_->stray[0] * bipolar(); }

  // Kicks to the body's own modes, and bands of noise.
  void attack(const Note& n, const Touch& touch, const float* ins, float gain) override {
    const float body = gain * clamp_nan(ins[kBody], 0.0f, 4.0f), noise = kNoiseTrim * gain * clamp_nan(ins[kNoise], 0.0f, 4.0f);
    constexpr int kIn = 2 + kStrings, kOut = kModes + 2 * kBands;
    const GuitarNet& net = *net_;
    std::array<float, kIn> x{};
    x[0] = n.fret / 12.0f;
    x[1] = n.vel;
    x[static_cast<std::size_t>(2 + n.string)] = 1.0f;
    std::array<float, kAttackHidden> h;
    std::array<float, kOut> y;
    const auto layer = [](const float* w, const float* b, const auto& in, auto& out) {
      for (std::size_t o = 0; o < out.size(); ++o) {
        out[o] = b[o];
        for (std::size_t i = 0; i < in.size(); ++i) out[o] += w[o * in.size() + i] * in[i];
      }
    };
    layer(net.attack_w0, net.attack_b0, x, h);
    for (std::size_t i = 0; i < h.size(); ++i) h[i] = soft(h[i] + lean(touch, net.attack_mute, i, kAttackHidden));
    layer(net.attack_w1, net.attack_b1, h, y);
    for (int m = 0; m < kModes; ++m)
      set_pole(m, body * db_gain(y[static_cast<std::size_t>(m)]), net.attack_phase[m], net.attack_hz[m],
               net.attack_decay[m]);
    for (std::size_t b = 0; b < kBands; ++b)
      set_band(b, net.attack_noise_hz[b], net.attack_noise_width[b], noise * db_gain(y[kModes + b]),
               std::exp(y[kModes + kBands + b]));
    set_swell(0.001f);
  }
};

std::unique_ptr<Module> make() { return std::make_unique<Guitar>(); }
}  // namespace

const ModuleInfo guitar_info{"guitar", kIns, kCfgs, kOuts, &make};
}  // namespace ms::dsp

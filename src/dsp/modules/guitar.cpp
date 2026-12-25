#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include "dsp/modules.h"
#include "dsp/util.h"

// A guitar note played by a network that runs once. At the strike, two small
// networks trained on recorded notes write the level, decay and beating of
// every partial, the kick each body mode takes and the pluck's noise; from
// there on the note is a bank of decaying rotations. See docs/attribution.md
// ("guitar") for the recordings and the methods this builds on.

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

constexpr int kStrings = 6, kPartials = 80, kHidden = 32, kFeats = 10;
constexpr int kLanes = 8, kBlock = 32, kRetune = 4;  // blocks between pitch updates
constexpr int kModes = 6, kBands = 10, kBandLanes = 12, kAttackHidden = 16;
constexpr int kPoles = kLanes + 2 * kPartials;  // one group of body modes, then pairs
constexpr int kTable = 160, kEmbed = 3, kOutputs = 6;
constexpr float kOpen[kStrings] = {40, 45, 50, 55, 59, 64};  // MIDI, E A D G B E
constexpr float kOutGain = 0.7f;      // a hard low E peaks near -10 dBFS
constexpr float kNoiseTrim = 0.7f;    // matches the pluck of notes kept out of training
constexpr float kVibratoHz = 4.1f;    // measured, like its shape
constexpr float kPi = std::numbers::pi_v<float>;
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
  float mute[kHidden] = {}, attack_mute[kAttackHidden] = {};
  // How far the partials' starting phases stray, share of a full turn. A body
  // scrambles them; a pickup hears the pluck's own edge.
  float stray[1] = {1.0f};
};
#include "dsp/guitar_nylon.inc"
#include "dsp/guitar_steel.inc"
#include "dsp/guitar_electric.inc"
constexpr const GuitarNet* kNets[] = {&kNylon, &kSteel, &kElectric};

float db_gain(float db) { return std::exp(db * 0.115129255f); }
float soft(float x) { return x / (1.0f + std::abs(x)); }
// A learned curve over log frequency.
float table(const float* t, float log_hz) {
  constexpr float lo = 4.0943446f, hi = 9.6803440f;  // ln 60, ln 16000
  const float u = std::clamp((log_hz - lo) / (hi - lo), 0.0f, 1.0f) * (kTable - 1.001f);
  const int i = static_cast<int>(u);
  return t[i] + (u - static_cast<float>(i)) * (t[i + 1] - t[i]);
}

using Row = std::array<float, kPartials>;
// One dense layer over every partial at once.
template <std::size_t In, std::size_t Out>
void dense(const float* w, const float* b, const std::array<Row, In>& x, std::array<Row, Out>& y) {
  for (std::size_t o = 0; o < Out; ++o) {
    y[o].fill(b[o]);
    for (std::size_t i = 0; i < In; ++i) {
      const float g = w[o * In + i];
      for (std::size_t k = 0; k < kPartials; ++k) y[o][k] += g * x[i][k];
    }
  }
}
template <std::size_t N>
void squash(std::array<Row, N>& x) {
  for (auto& r : x)
    for (float& v : r) v = soft(v);
}

struct Note {
  int string = 0;
  float fret = 0.0f, f0 = 110.0f, vel = 0.5f;
};

Note place_note(float voct, float vel, float string) {
  Note n;
  const float midi = 57.0f + 12.0f * voct;
  const int asked = round_clamp(string, 0, kStrings, 0);  // 1 = high E, 6 = low E
  n.string = kStrings - asked;
  if (asked == 0)  // unasked, the string that plays it lowest on the neck
    for (n.string = kStrings - 1; n.string > 0 && kOpen[n.string] > midi + 0.5f;) --n.string;
  n.fret = std::clamp(midi - kOpen[n.string], 0.0f, 19.0f);
  n.f0 = 220.0f * std::exp2(voct);
  n.vel = vel;
  return n;
}

class Guitar final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    fs_ = static_cast<float>(rate);
    net_ = kNets[cfg_enum(cfg, "strings", kGuitars)];
    seed_ = cfg_seed(cfg);
    rng_.seed(seed_);
    s_ = {};
  }

  void process(const float* ins, float* outs) override {
    const bool held = ins[0] > 0.5f;
    const float voct = clamp_nan(ins[1], -5.0f, 5.0f);
    // A slur (the pitch jumps under a held gate) plucks; bends move in
    // smaller steps and carry the ringing string along.
    const bool slur = held && s_.held && std::abs(voct - s_.voct) > 0.5f / 12.0f;
    s_.voct = voct;
    if (edge_(ins[0]) || slur) strike(ins);
    if (s_.held && !held) damp(clamp_nan(ins[7], 0.005f, 60.0f));
    s_.held = held;
    if (s_.at == kBlock) render(ins);
    s_.last = s_.declick(s_.buf[static_cast<std::size_t>(s_.at++)]);
    outs[0] = s_.last;
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Guitar&>(other);
    s_ = o.s_;
    edge_ = o.edge_;
    rng_.carry(o.rng_);
  }

 private:
  float bipolar() { return 2.0f * unit_float(xorshift32(rng_.state)) - 1.0f; }
  static float normal(std::uint32_t& r) {
    return 2.0f * (unit_float(xorshift32(r)) + unit_float(xorshift32(r)) + unit_float(xorshift32(r)) - 1.5f);
  }

  void strike(const float* ins) {
    s_.declick.jump(s_.last, 0.0f, 0.004f * fs_);
    s_.note = place_note(s_.voct, clamp_nan(ins[2], 0.0f, 1.0f), ins[3]);
    s_.struck = s_.voct;
    s_.bend = 1.0f;
    s_.age = 0;
    s_.at = kBlock;
    s_.re.fill(0.0f);
    s_.im.fill(0.0f);
    s_.hz.fill(0.0f);
    s_.mag.fill(0.0f);
    s_.nre.fill(0.0f);
    s_.nim.fill(0.0f);
    s_.active = kPoles;
    const float gain = kOutGain * std::pow(s_.note.vel, 1.25f);  // fitted to pp, mf, ff
    const float mute = clamp_nan(ins[8], 0.0f, 1.0f);
    strings(gain, 1.0f / clamp_nan(ins[4], 0.05f, 8.0f), mute);
    attack(gain * clamp_nan(ins[5], 0.0f, 4.0f), kNoiseTrim * gain * clamp_nan(ins[6], 0.0f, 4.0f), mute);
    rotate();
  }

  void set_pole(int i, float amp, float phase, float hz, float decay) {
    const auto p = static_cast<std::size_t>(i);
    s_.re[p] = amp * std::cos(phase);
    s_.im[p] = amp * std::sin(phase);
    s_.hz[p] = hz;
    s_.mag[p] = std::exp(-decay / fs_);
  }

  // Level, two decays, their balance and their beating, for every partial.
  static void predict(const GuitarNet& net, const Note& n, float mute, std::array<Row, kOutputs>& y) {
    const float pluck = net.pluck[0] * std::exp2(n.fret / 12.0f);
    std::array<Row, kFeats> x;
    for (std::size_t i = 0; i < kPartials; ++i) {
      const float k = static_cast<float>(i + 1), lk = std::log(k);
      const float comb = std::sin(kPi * k * pluck);
      for (std::size_t e = 0; e < kEmbed; ++e) x[e][i] = net.embed[static_cast<std::size_t>(n.string) * kEmbed + e];
      x[3][i] = n.fret / 12.0f;
      x[4][i] = lk / 3.0f;
      x[5][i] = k / 30.0f;
      x[6][i] = std::log(comb * comb + 0.02f) / 3.0f;
      x[7][i] = std::sin(kPi * lk * 0.5f);
      x[8][i] = std::cos(kPi * lk * 0.5f);
      x[9][i] = n.vel;
    }
    std::array<Row, kHidden> h1, h2;
    std::array<float, kHidden> b0;
    for (std::size_t o = 0; o < kHidden; ++o) b0[o] = net.b0[o] + mute * net.mute[o];
    dense(net.w0, b0.data(), x, h1);
    squash(h1);
    dense(net.w1, net.b1, h1, h2);
    squash(h2);
    dense(net.w2, net.b2, h2, y);
  }

  void strings(float gain, float hurry, float mute) {
    const Note& n = s_.note;
    const GuitarNet& net = *net_;
    const float stiff = net.stiff[n.string] * std::exp2(n.fret / 6.0f);
    Row hz;
    for (std::size_t i = 0; i < kPartials; ++i) {
      const float k = static_cast<float>(i + 1);
      hz[i] = k * n.f0 * std::sqrt(1.0f + stiff * k * k);
    }
    std::array<Row, kOutputs> y;
    predict(net, n, mute, y);
    if (mute > 0.0f && &net != &kElectric) {
      // Borrow the palm from the electric: its muted string less its open one.
      std::array<Row, kOutputs> palm, open;
      predict(kElectric, n, mute, palm);
      predict(kElectric, n, 0.0f, open);
      for (std::size_t o = 0; o < 3; ++o)
        for (std::size_t i = 0; i < kPartials; ++i) y[o][i] += palm[o][i] - open[o][i];
    }

    // Real partials scatter round any smooth curve: part belongs to the fret,
    // part to the pluck. Shares and widths are measured.
    const std::uint32_t place = static_cast<std::uint32_t>(n.string * 32 + std::lround(n.fret) + 1) * 2654435761u;
    std::uint32_t own = seed_ ^ place;
    own = own ? own : 1u;
    // The strings of one chord share a seed, so stir in the place: otherwise
    // every string of a strum would draw the same scatter and the same noise.
    if (rng_.state != place) rng_.state ^= place;
    for (std::size_t i = 0; i < kPartials; ++i) {
      const float width = 0.6f * std::min(2.9f + 2.7f * std::log2(static_cast<float>(i + 1)), 10.5f);
      const float fret = normal(own), pluck_draw = normal(rng_.state), phase = kPi * net.stray[0] * bipolar();
      const int p = kLanes + 2 * static_cast<int>(i);
      if (hz[i] > std::min(14000.0f, 0.45f * fs_)) continue;
      const float lf = std::log(hz[i]);
      const float db = -30.0f + 10.0f * (y[0][i] + table(net_->body, lf)) +
                       width * std::clamp(0.55f * fret + 0.83f * pluck_draw, -1.6f, 1.6f);
      const float slow = hurry * std::exp(0.7f * y[1][i] + table(net_->damp, lf));
      const float fast = slow * (1.0f + std::exp(y[2][i] + 1.0f));
      const float share = 1.0f / (1.0f + db_gain(6.0f * y[3][i]));  // of the fast mode
      const float amp = gain * db_gain(db);
      set_pole(p, amp * (1.0f - share), phase, hz[i], slow);
      set_pole(p + 1, amp * share, phase + y[5][i], hz[i] + 3.0f * std::tanh(y[4][i]), fast);
    }
  }

  // The pluck itself: kicks to the body's own modes, and bands of noise.
  void attack(float body, float noise, float mute) {
    constexpr int kIn = 2 + kStrings, kOut = kModes + 2 * kBands;
    const GuitarNet& net = *net_;
    std::array<float, kIn> x{};
    x[0] = s_.note.fret / 12.0f;
    x[1] = s_.note.vel;
    x[static_cast<std::size_t>(2 + s_.note.string)] = 1.0f;
    std::array<float, kAttackHidden> h;
    std::array<float, kOut> y;
    const auto layer = [](const float* w, const float* b, const auto& in, auto& out) {
      for (std::size_t o = 0; o < out.size(); ++o) {
        out[o] = b[o];
        for (std::size_t i = 0; i < in.size(); ++i) out[o] += w[o * in.size() + i] * in[i];
      }
    };
    layer(net.attack_w0, net.attack_b0, x, h);
    for (std::size_t i = 0; i < h.size(); ++i) h[i] = soft(h[i] + mute * net.attack_mute[i]);
    layer(net.attack_w1, net.attack_b1, h, y);
    for (int m = 0; m < kModes; ++m)
      set_pole(m, body * db_gain(y[static_cast<std::size_t>(m)]), net.attack_phase[m], net.attack_hz[m],
               net.attack_decay[m]);
    for (std::size_t b = 0; b < kBands; ++b) {
      const float hz = net.attack_noise_hz[b], w = 2.0f * kPi * hz / fs_;
      const float r = std::exp(-kPi * net.attack_noise_width[b] / fs_);
      const bool in_range = hz < 0.45f * fs_;
      s_.ncr[b] = r * std::cos(w);
      s_.nci[b] = r * std::sin(w);
      // sqrt(6 (1 - r^2)): a unit-level band from uniform noise at any rate.
      s_.drive[b] = in_range ? noise * db_gain(y[kModes + b]) * std::sqrt(6.0f * (1.0f - r * r)) : 0.0f;
      s_.fall[b] = std::exp(-std::exp(y[kModes + kBands + b]) / fs_);
    }
  }

  // Turns each pole's pitch and decay into its step. Only strings bend.
  void rotate() {
    for (std::size_t p = 0; p < static_cast<std::size_t>(s_.active); ++p) {
      const float ratio = p < kLanes ? 1.0f : s_.ratio;
      const float w = std::min(2.0f * kPi * s_.hz[p] * ratio / fs_, 3.1f);
      s_.cr[p] = s_.mag[p] * std::cos(w);
      s_.ci[p] = s_.mag[p] * std::sin(w);
    }
  }

  void damp(float seconds) {
    const float g = std::exp(-6.9077553f / (seconds * fs_));
    for (std::size_t p = kLanes; p < kPoles; ++p) {
      s_.mag[p] *= g;
      s_.cr[p] *= g;
      s_.ci[p] *= g;
    }
  }

  // The fretting hand, in octaves. A bend set with the note is already there;
  // a later change eases in and out, as recorded bends do (10 to 90 percent in
  // `glide`). Vibrato pulls the string up from its fret and back about four
  // times a second, and lets a bent string down instead.
  float voct_of_hand(float bend, float vibrato, float hurry, float dt) {
    if (s_.age == 0) {
      s_.pull = s_.bent = bend;
      s_.shake = 0.0f;
    }
    const float step = 1.0f - std::exp(-3.36f * hurry);
    s_.pull += step * (bend - s_.pull);
    s_.bent += step * (s_.pull - s_.bent);
    if (vibrato <= 0.0f) return s_.bent / 12.0f;
    s_.shake += s_.pace * dt;
    if (s_.shake >= 1.0f) {
      s_.shake -= 1.0f;
      s_.pace = kVibratoHz * (1.0f + 0.08f * bipolar());  // no two shakes alike
      s_.reach = 1.0f + 0.2f * bipolar();
    }
    const float up = 0.5f - 0.5f * std::cos(2.0f * kPi * s_.shake);
    return (s_.bent + (s_.bent > 0.5f ? -0.01f : 0.01f) * vibrato * s_.reach * up) / 12.0f;
  }

  // Bends, and the few cents a hard pluck starts sharp. A bent partial slides
  // along the body's curve, so its level moves with its pitch.
  void retune(float hand) {
    const float t = static_cast<float>(s_.age) * kBlock / fs_;
    const float sharp = 3.5f * s_.note.vel * s_.note.vel * std::exp(-4.0f * t);  // cents
    const float bend = std::exp2(s_.voct - s_.struck + hand);
    const float ratio = bend * (1.0f + sharp * 5.7762e-4f);
    if (std::abs(ratio - s_.ratio) < 1e-5f) return;
    s_.ratio = ratio;
    if (bend != s_.bend) {
      for (std::size_t p = kLanes; p < static_cast<std::size_t>(s_.active); ++p) {
        if (s_.hz[p] <= 0.0f) continue;
        const float lf = std::log(s_.hz[p]);
        const float g = db_gain(10.0f * (table(net_->body, lf + std::log(bend)) - table(net_->body, lf + std::log(s_.bend))));
        s_.re[p] *= g;
        s_.im[p] *= g;
      }
      s_.bend = bend;
    }
    rotate();
  }

  void render(const float* ins) {
    s_.at = 0;
    s_.buf.fill(0.0f);
    if (s_.active == 0) return;
    if (s_.age % kRetune == 0) {
      const float dt = kRetune * kBlock / fs_;
      retune(voct_of_hand(clamp_nan(ins[9], -12.0f, 24.0f), clamp_nan(ins[10], 0.0f, 400.0f), dt / clamp_nan(ins[11], 0.005f, 10.0f), dt));
    }
    std::array<std::array<float, kLanes>, kBlock> sum{};
    for (int g = 0; g < s_.active; g += kLanes) ring(static_cast<std::size_t>(g), sum);
    for (std::size_t n = 0; n < kBlock; ++n)
      for (float v : sum[n]) s_.buf[n] += v;
    if (static_cast<float>(s_.age * kBlock) < 0.3f * fs_) hiss();
    const float ramp = 1.0f / (0.001f * fs_);  // the string leaves the finger over 1 ms
    for (std::size_t n = 0; n < kBlock && s_.age < 8; ++n)
      s_.buf[n] *= std::min(1.0f, (static_cast<float>(s_.age) * kBlock + static_cast<float>(n)) * ramp);
    ++s_.age;
    retire();
  }

  void ring(std::size_t g, std::array<std::array<float, kLanes>, kBlock>& sum) {
    std::array<float, kLanes> re, im, cr, ci;
    std::copy_n(&s_.re[g], kLanes, re.begin());
    std::copy_n(&s_.im[g], kLanes, im.begin());
    std::copy_n(&s_.cr[g], kLanes, cr.begin());
    std::copy_n(&s_.ci[g], kLanes, ci.begin());
    for (auto& out : sum)
      for (std::size_t l = 0; l < kLanes; ++l) {
        out[l] += re[l];
        const float r = re[l] * cr[l] - im[l] * ci[l];
        im[l] = re[l] * ci[l] + im[l] * cr[l];
        re[l] = r;
      }
    std::copy_n(re.begin(), kLanes, &s_.re[g]);
    std::copy_n(im.begin(), kLanes, &s_.im[g]);
  }

  void hiss() {
    for (float& y : s_.buf) {
      const float w = bipolar();
      std::array<float, kBandLanes> out;
      for (std::size_t b = 0; b < kBandLanes; ++b) {
        const float r = s_.nre[b] * s_.ncr[b] - s_.nim[b] * s_.nci[b] + w * s_.drive[b];
        s_.nim[b] = s_.nre[b] * s_.nci[b] + s_.nim[b] * s_.ncr[b];
        s_.nre[b] = out[b] = r;
        s_.drive[b] *= s_.fall[b];
      }
      for (float v : out) y += v;
    }
  }

  // Drops the highest partials once they are silent, so a note costs less as
  // it fades and nothing once it is over.
  void retire() {
    while (s_.active > 0) {
      float level = 0.0f;
      for (int p = s_.active - kLanes; p < s_.active; ++p) {
        const auto i = static_cast<std::size_t>(p);
        level = std::max(level, std::abs(s_.re[i]) + std::abs(s_.im[i]));
      }
      if (level > 1e-6f) return;
      s_.active -= kLanes;
    }
  }

  using Bank = std::array<float, kPoles>;
  using Bands = std::array<float, kBandLanes>;
  struct State {
    alignas(32) Bank re{}, im{}, cr{}, ci{};
    Bank hz{}, mag{};
    alignas(32) Bands nre{}, nim{}, ncr{}, nci{}, drive{}, fall{};
    std::array<float, kBlock> buf{};
    Note note;
    Declick declick;
    float voct = 0.0f, struck = 0.0f, bend = 1.0f, ratio = 1.0f, last = 0.0f;
    float pull = 0.0f, bent = 0.0f, shake = 0.0f, pace = kVibratoHz, reach = 1.0f;
    int active = 0, at = kBlock, age = 0;
    bool held = false;
  };
  State s_;
  const GuitarNet* net_ = &kNylon;
  RisingEdge edge_;
  SeededRng rng_;
  std::uint32_t seed_ = 1u;
  float fs_ = 48000.0f;
};

std::unique_ptr<Module> make() { return std::make_unique<Guitar>(); }
}  // namespace

const ModuleInfo guitar_info{"guitar", kIns, kCfgs, kOuts, &make};
}  // namespace ms::dsp

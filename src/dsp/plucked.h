#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include "dsp/module.h"
#include "dsp/util.h"

// A plucked string played by a network that runs once; `guitar` and `bass` are
// both built on it. At the strike, a small network trained on recorded notes
// writes the level, decay and beating of every partial, and the instrument adds
// its own attack; from there on the note is a bank of decaying rotations. See
// docs/attribution.md ("guitar") for the methods.

namespace ms::dsp::plucked {

// What an instrument says about itself:
//   kStrings, kOpen (MIDI, lowest first), kFrets (where the recordings stop),
//   kPartials, kLogLo and kLogHi (the ends of the learned curves, ln Hz),
//   kOutGain, kVelPower, kHiss (seconds of pluck noise);
//   kTouches and touch(ins): how the hands lie on the string, each 0..1, read
//   at the pluck; swell(u), 0 to 1: how the string leaves the finger;
//   sharp(note): the cents a pluck starts sharp by; scatter(k): the dB partial k
//   strays from the network's smooth guess, kPlace of it the fret's own and
//   kChance new at each pluck; kMore and more(): inputs of
//   the network's beyond the kFeats that all share;
//   Weights: the learned numbers. The engine reads stiff (of each open string),
//   pluck (where the open string is plucked, share of its length), embed, w0 to
//   b2 (the network), body and damp (level and decay against log frequency),
//   touch (what each touch adds to the first layer).
// Its module derives from Plucked and writes the attack and each partial's start.

constexpr int kHidden = 32, kFeats = 10;
constexpr int kLanes = 8, kBlock = 32, kRetune = 4;  // blocks between pitch updates
constexpr int kBandLanes = 12;  // of pluck noise, for the instruments that have it
constexpr int kTable = 160, kEmbed = 3, kOutputs = 6;
constexpr float kVibratoHz = 4.1f;    // measured, like its shape
constexpr float kPi = std::numbers::pi_v<float>;

// The inputs every instrument has, in order; its own touches follow.
enum In { kGate, kVoct, kVel, kString, kDecay, kBody, kNoise, kRelease, kMute, kBend, kVibrato, kGlide, kOwn };

inline float db_gain(float db) { return std::exp(db * 0.115129255f); }
inline float soft(float x) { return x / (1.0f + std::abs(x)); }
// A learned curve over log frequency, its ends at lo and hi.
template <std::size_t N>
float curve(const float (&t)[N], float lo, float hi, float log_hz) {
  const float u = std::clamp((log_hz - lo) / (hi - lo), 0.0f, 1.0f) * (static_cast<float>(N) - 1.001f);
  const int i = static_cast<int>(u);
  return t[i] + (u - static_cast<float>(i)) * (t[i + 1] - t[i]);
}

// One dense layer over every partial at once.
template <std::size_t K, std::size_t In, std::size_t Out>
void dense(const float* w, const float* b, const std::array<std::array<float, K>, In>& x, std::array<std::array<float, K>, Out>& y) {
  for (std::size_t o = 0; o < Out; ++o) {
    y[o].fill(b[o]);
    for (std::size_t i = 0; i < In; ++i) {
      const float g = w[o * In + i];
      for (std::size_t k = 0; k < K; ++k) y[o][k] += g * x[i][k];
    }
  }
}
template <std::size_t K, std::size_t N>
void squash(std::array<std::array<float, K>, N>& x) {
  for (auto& r : x)
    for (float& v : r) v = soft(v);
}

struct Note {
  int string = 0;
  float fret = 0.0f, f0 = 110.0f, vel = 0.5f;
};

// One partial as the network leaves it: two modes, the slow one and the fast.
struct Partial {
  float k = 1.0f, hz = 0.0f, db = 0.0f, slow = 0.0f, fast = 0.0f;
  float share = 0.0f, twist = 0.0f;  // of the fast mode in the level; how far it starts ahead
  float phase = 0.0f;                // where the slow mode starts
};

template <class Instrument>
Note place_note(float voct, float vel, float string) {
  constexpr int kStrings = Instrument::kStrings;
  Note n;
  const float midi = 57.0f + 12.0f * voct;
  const int asked = round_clamp(string, 0, kStrings, 0);  // 1 = the highest
  n.string = kStrings - asked;
  if (asked == 0)  // unasked, the string that plays it lowest on the neck
    for (n.string = kStrings - 1; n.string > 0 && Instrument::kOpen[n.string] > midi + 0.5f;) --n.string;
  n.fret = std::clamp(midi - Instrument::kOpen[n.string], 0.0f, static_cast<float>(Instrument::kFrets));
  n.f0 = 220.0f * std::exp2(voct);
  n.vel = vel;
  return n;
}

template <class Instrument>
class Plucked : public Module {
 protected:
  static constexpr int kStrings = Instrument::kStrings, kPartials = Instrument::kPartials;
  static constexpr int kTouches = Instrument::kTouches;
  using Weights = typename Instrument::Weights;
  static constexpr int kPoles = kLanes + 2 * kPartials;  // one group of body modes, then pairs
  static_assert(kPoles % kLanes == 0);
  using Touch = std::array<float, kTouches>;
  using Row = std::array<float, kPartials>;

 public:
  void process(const float* ins, float* outs) override {
    const bool held = ins[kGate] > 0.5f;
    const float voct = clamp_nan(ins[kVoct], -5.0f, 5.0f);
    // A slur (the pitch jumps under a held gate) plucks; bends move in
    // smaller steps and carry the ringing string along.
    const bool slur = held && s_.held && std::abs(voct - s_.voct) > 0.5f / 12.0f;
    s_.voct = voct;
    if (edge_(ins[kGate]) || slur) strike(ins);
    if (s_.held && !held) damp(clamp_nan(ins[kRelease], 0.005f, 60.0f));
    s_.held = held;
    if (s_.at == kBlock) render(ins);
    s_.last = s_.declick(s_.buf[static_cast<std::size_t>(s_.at++)]);
    outs[0] = s_.last;
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Plucked&>(other);
    s_ = o.s_;
    edge_ = o.edge_;
    rng_.carry(o.rng_);
  }

 protected:
  // The pluck itself: the thump, the noise, and how fast the string leaves the
  // finger. It comes first; then `start` settles each partial's phase, and may
  // change the rest of it. `gain` is the velocity's.
  virtual void attack(const Note& n, const Touch& touch, const float* ins, float gain) = 0;
  virtual void start(Partial& p) = 0;

  // `palm` lends its mute to a net that was never recorded with one.
  void begin(double rate, const Config& cfg, const Weights& net, const Weights* palm = nullptr) {
    fs_ = static_cast<float>(rate);
    net_ = &net;
    palm_ = palm;
    seed_ = cfg_seed(cfg);
    rng_.seed(seed_);
    s_ = {};
  }

  // A fresh draw, -1..1, in the order the seed gives them.
  float bipolar() { return 2.0f * unit_float(xorshift32(rng_.state)) - 1.0f; }
  float rate() const { return fs_; }
  void set_pole(int i, float amp, float phase, float hz, float decay) {
    const auto p = static_cast<std::size_t>(i);
    s_.re[p] = amp * std::cos(phase);
    s_.im[p] = amp * std::sin(phase);
    s_.hz[p] = hz;
    s_.mag[p] = std::exp(-decay / fs_);
  }
  // One band of noise: a level that falls at `fall` per second.
  void set_band(std::size_t b, float hz, float width, float level, float fall) {
    const float w = 2.0f * kPi * hz / fs_, r = std::exp(-kPi * width / fs_);
    s_.ncr[b] = r * std::cos(w);
    s_.nci[b] = r * std::sin(w);
    // sqrt(6 (1 - r^2)): a unit-level band from uniform noise at any rate.
    s_.drive[b] = hz < 0.45f * fs_ ? level * std::sqrt(6.0f * (1.0f - r * r)) : 0.0f;
    s_.fall[b] = std::exp(-fall / fs_);
  }
  // The string leaves the finger over this long.
  void set_swell(float seconds) { s_.swell = 1.0f / (seconds * fs_); }
  // What the hands add to unit `i` of a first layer.
  static float lean(const Touch& touch, const float* weights, std::size_t i, std::size_t units) {
    float sum = 0.0f;
    for (std::size_t t = 0; t < touch.size(); ++t) sum += touch[t] * weights[t * units + i];
    return sum;
  }

  const Weights* net_ = nullptr;

 private:
  static float table(const float (&t)[kTable], float log_hz) { return curve(t, Instrument::kLogLo, Instrument::kLogHi, log_hz); }
  static float normal(std::uint32_t& r) {
    return 2.0f * (unit_float(xorshift32(r)) + unit_float(xorshift32(r)) + unit_float(xorshift32(r)) - 1.5f);
  }

  void strike(const float* ins) {
    s_.declick.jump(s_.last, 0.0f, 0.004f * fs_);
    s_.note = place_note<Instrument>(s_.voct, clamp_nan(ins[kVel], 0.0f, 1.0f), ins[kString]);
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
    const float gain = Instrument::kOutGain * std::pow(s_.note.vel, Instrument::kVelPower);
    const Touch touch = Instrument::touch(ins);
    attack(s_.note, touch, ins, gain);
    strings(gain, 1.0f / clamp_nan(ins[kDecay], 0.05f, 8.0f), touch);
    rotate();
  }

  // Level, two decays, their balance and their beating, for every partial.
  static void predict(const Weights& net, const Note& n, const Row& log_hz, const Touch& touch, std::array<Row, kOutputs>& y) {
    const float pluck = net.pluck[0] * std::exp2(n.fret / 12.0f);
    std::array<Row, kFeats + Instrument::kMore> x;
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
      const auto more = Instrument::more(net, n, k, log_hz[i]);
      for (std::size_t m = 0; m < more.size(); ++m) x[kFeats + m][i] = more[m];
    }
    std::array<Row, kHidden> h1, h2;
    std::array<float, kHidden> b0;
    for (std::size_t o = 0; o < kHidden; ++o) b0[o] = net.b0[o] + lean(touch, net.touch, o, kHidden);
    dense(net.w0, b0.data(), x, h1);
    squash(h1);
    dense(net.w1, net.b1, h1, h2);
    squash(h2);
    dense(net.w2, net.b2, h2, y);
  }

  void strings(float gain, float hurry, const Touch& touch) {
    const Note& n = s_.note;
    const Weights& net = *net_;
    const float stiff = net.stiff[n.string] * std::exp2(n.fret / 6.0f);
    Row hz, log_hz;
    for (std::size_t i = 0; i < kPartials; ++i) {
      const float k = static_cast<float>(i + 1);
      hz[i] = k * n.f0 * std::sqrt(1.0f + stiff * k * k);
      log_hz[i] = std::log(hz[i]);
    }
    std::array<Row, kOutputs> y;
    predict(net, n, log_hz, touch, y);
    if (palm_ && touch != Touch{}) {
      // Borrow the palm: the lender's muted string less its open one.
      std::array<Row, kOutputs> palm, open;
      predict(*palm_, n, log_hz, touch, palm);
      predict(*palm_, n, log_hz, Touch{}, open);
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
      const float fret = normal(own), pluck_draw = normal(rng_.state);
      Partial p;
      p.k = static_cast<float>(i + 1);
      p.hz = hz[i];
      p.twist = y[5][i];
      p.db = -30.0f + 10.0f * (y[0][i] + table(net_->body, log_hz[i])) + Instrument::scatter(p.k) * std::clamp(Instrument::kPlace * fret + Instrument::kChance * pluck_draw, -1.6f, 1.6f);
      p.slow = hurry * std::exp(0.7f * y[1][i] + table(net_->damp, log_hz[i]));
      p.fast = p.slow * (1.0f + std::exp(y[2][i] + 1.0f));
      p.share = 1.0f / (1.0f + db_gain(6.0f * y[3][i]));
      start(p);
      if (p.hz > std::min(14000.0f, 0.45f * fs_)) continue;
      const int pole = kLanes + 2 * static_cast<int>(i);
      const float amp = gain * db_gain(p.db);
      set_pole(pole, amp * (1.0f - p.share), p.phase, p.hz, p.slow);
      set_pole(pole + 1, amp * p.share, p.phase + p.twist, p.hz + 3.0f * std::tanh(y[4][i]), p.fast);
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
    const float sharp = Instrument::sharp(s_.note) * std::exp(-4.0f * t);  // cents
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
      retune(voct_of_hand(clamp_nan(ins[kBend], -12.0f, 24.0f), clamp_nan(ins[kVibrato], 0.0f, 400.0f), dt / clamp_nan(ins[kGlide], 0.005f, 10.0f), dt));
    }
    std::array<std::array<float, kLanes>, kBlock> sum{};
    for (int g = 0; g < s_.active; g += kLanes) ring(static_cast<std::size_t>(g), sum);
    for (std::size_t n = 0; n < kBlock; ++n)
      for (float v : sum[n]) s_.buf[n] += v;
    if (static_cast<float>(s_.age * kBlock) < Instrument::kHiss * fs_) hiss();
    const float t = static_cast<float>(s_.age) * kBlock;
    for (std::size_t n = 0; n < kBlock && t * s_.swell < 1.0f; ++n)
      s_.buf[n] *= Instrument::swell(std::min(1.0f, (t + static_cast<float>(n)) * s_.swell));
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
    float voct = 0.0f, struck = 0.0f, bend = 1.0f, ratio = 1.0f, last = 0.0f, swell = 1.0f;
    float pull = 0.0f, bent = 0.0f, shake = 0.0f, pace = kVibratoHz, reach = 1.0f;
    int active = 0, at = kBlock, age = 0;
    bool held = false;
  };
  State s_;
  const Weights* palm_ = nullptr;
  RisingEdge edge_;
  SeededRng rng_;
  std::uint32_t seed_ = 1u;
  float fs_ = 48000.0f;
};
}  // namespace ms::dsp::plucked

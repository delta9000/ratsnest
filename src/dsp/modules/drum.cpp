#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>
#include "dsp/fft.h"
#include "dsp/modules.h"
#include "dsp/util.h"

// A drum or cymbal learned from recordings, one body however often it is hit.
// A small network runs once per stroke and says how much energy goes into each
// tone and each band of noise; the body then rings by itself, so a roll adds
// up as it does on a real drum. The first milliseconds are a real stroke's
// own, since every learned version of those came out blurred. See
// docs/attribution.md ("drum") for the recordings and the methods.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"gate", 0.f, false}, {"vel", 0.f, false}, {"open", 0.f}, {"stroke", 0.f, false},
                              in_voct("voct", 0.f), {"decay", 1.f},      {"damp", 0.f}, {"attack", 1.f}};
enum In { kGate, kVel, kOpen, kStroke, kVoct, kDecay, kDamp, kAttack };
constexpr const char* kKinds[] = {"kick", "snare", "tom", "floor", "hat", "ride", "crash", nullptr};
constexpr ConfigInfo kCfgs[] = {{"kind", kKinds}, {"seed", nullptr, ConfigKind::Number, 1.0}};
constexpr OutputInfo kOuts[] = {{"out"}};

constexpr int kBands = 32, kHidden = 24, kLines = 192, kLanes = 8;
constexpr int kBlock = 32, kLoop = 8192;
constexpr int kStrikes = 4, kPlayers = 6;  // strokes waiting for their body, clicks sounding
constexpr float kRise = 3e-4f;             // s, how fast a stroke's energy enters a mode
constexpr float kGrab = 20.0f;             // per second, how fast a hand on the body stops it
constexpr float kShut = 3.5f;              // nepers that closing a hat takes out of its ring
constexpr float kSnap = 2000.0f;           // Hz: above it a click is the stick, below it completes the modes
constexpr float kPi = std::numbers::pi_v<float>;

// Everything learned from one drum; tools/train_drum.py writes the values.
struct DrumNet {
  int lines, anchors, strokes, takes, take_len;
  float floor_db;         // the softest stroke recorded, against the loudest
  float loops, spread;    // metal: noise's share of the sound, and its grain in dB
  float swap;             // seconds between fresh stretches of noise
  float drop, drop_db, last;  // how far a tight skin starts sharp, per dB, for how long
  const float *hz, *fall;     // per tone; for metal `fall` is against its band's
  const float* phase;         // drums only: the phase each mode starts in
  const float* share;         // metal only: each line's part of its band's level,
  const unsigned char* band;  // and that band, plus kBands if it rings with the quick part
  const float *w0, *b0, *w1, *b1;
  const float* times;  // [openness][quick, slow, swell][band], seconds
  const float* take_info;  // [take][dB, openness, stroke, scale]
  const signed char* take;
};
#include "dsp/drum_crash.inc"
#include "dsp/drum_floor.inc"
#include "dsp/drum_hat.inc"
#include "dsp/drum_kick.inc"
#include "dsp/drum_ride.inc"
#include "dsp/drum_snare.inc"
#include "dsp/drum_tom.inc"
constexpr const DrumNet* kNets[] = {&kKick, &kSnare, &kTom, &kFloor, &kHat, &kRide, &kCrash};

using Bands = std::array<float, kBands>;
using Lines = std::array<float, kLines>;

float db_gain(float db) { return std::exp(db * 0.115129255f); }
float db_power(float db) { return std::exp(db * 0.23025851f); }
std::size_t at(int i) { return static_cast<std::size_t>(i); }
float band_edge(int i) {  // equal steps on the ear's scale, 50 Hz to 18 kHz
  const auto erb = [](float f) { return 21.4f * std::log10(1.0f + 0.00437f * f); };
  const float e = erb(50.0f) + (erb(18000.0f) - erb(50.0f)) * static_cast<float>(i) / kBands;
  return (std::pow(10.0f, e / 21.4f) - 1.0f) / 0.00437f;
}

class Drum final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    fs_ = static_cast<float>(rate);
    const auto kind = cfg_enum(cfg, "kind", kKinds);
    net_ = kNets[kind];
    rng_.seed(cfg_seed(cfg) ^ static_cast<std::uint32_t>(kind) * 40503u);  // a kit struck at once shares no noise
    s_ = {};
    s_.here = somewhere();
    s_.there = somewhere();
    make_loops();
    unpack_takes();
    knobs_ = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f};
    set_times();
    set_steps();
  }

  void process(const float* ins, float* outs) override {
    if (edge_(ins[kGate]) && ins[kVel] > 0.0f && s_.waiting < kStrikes) {
      Stroke& k = s_.strokes[at(s_.waiting++)];
      k = {s_.at, clamp_nan(ins[kVel], 0.0f, 1.0f), clamp_nan(ins[kOpen], 0.0f, 1.0f),
           clamp_nan(ins[kStroke], 0.0f, static_cast<float>(net_->strokes - 1)), clamp_nan(ins[kAttack], 0.0f, 4.0f)};
    }
    // One block late, always: every stroke keeps its place to the sample.
    outs[0] = s_.buf[at(s_.at)];
    if (++s_.at == kBlock) {
      std::copy_n(ins, knobs_.size(), knobs_.begin());
      render();
    }
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Drum&>(other);
    edge_ = o.edge_;
    rng_.carry(o.rng_);
    if (net_ == o.net_) s_ = o.s_;
  }

 private:
  struct Stroke { int at; float vel, open, stroke, attack; };
  struct Click { int take = 0; float pos = -1.0f, gain = 0.0f, attack = 1.0f, low = 0.0f; };  // pos < 0: free
  struct Pending { int age = -1; Bands quick{}, slow{}; };         // age < 0: free
  using Block = std::array<std::array<float, kLanes>, kBlock>;

  float normal() {
    std::uint32_t& r = rng_.state;
    return 2.0f * (unit_float(xorshift32(r)) + unit_float(xorshift32(r)) + unit_float(xorshift32(r)) - 1.5f);
  }

  int somewhere() { return static_cast<int>(xorshift32(rng_.state) % kLoop); }  // in the loops

  // Noise whose bands can each be turned up by themselves: 32 loops, one per
  // band, that repeat only against each other. Metal gets an uneven spectrum,
  // since even noise sounds like hiss and not like metal.
  void make_loops() {
    loops_.assign(at(kLoop * kBands), 0.0f);
    std::vector<std::complex<double>> x(at(kLoop));
    std::uint32_t r = 2463534242u;
    for (int b = 0; b < kBands; ++b) {
      std::fill(x.begin(), x.end(), std::complex<double>{});
      const float grid = fs_ / kLoop, top = std::min(band_edge(b + 1), 0.45f * fs_);
      double power = 1e-30;
      for (int i = static_cast<int>(std::ceil(band_edge(b) / grid)); static_cast<float>(i) * grid < top; ++i) {
        const float bump = unit_float(xorshift32(r)) + unit_float(xorshift32(r)) + unit_float(xorshift32(r)) - 1.5f;
        const double a = db_gain(2.0f * net_->spread * bump);
        x[at(i)] = std::polar(a, 2.0 * std::numbers::pi * static_cast<double>(unit_float(xorshift32(r))));
        power += 0.5 * a * a;
      }
      fft(x, true);
      const double g = 1.0 / std::sqrt(power);
      for (int n = 0; n < kLoop; ++n) loops_[at(n * kBands + b)] = static_cast<float>(x[at(n)].real() * g);
    }
  }

  // The clicks are stored as differences, which keeps eight bits quiet.
  void unpack_takes() {
    takes_.resize(at(net_->takes * net_->take_len));
    float x = 0.0f;
    for (int i = 0; i < net_->takes * net_->take_len; ++i) {
      if (i % net_->take_len == 0) x = 0.0f;
      takes_[at(i)] = x = 0.9f * x + static_cast<float>(net_->take[i]);
    }
  }

  // How long each band rings, from how open the hat is, the knobs and a hand.
  void set_times() {
    const float u = s_.open * static_cast<float>(net_->anchors - 1);
    const int i = std::min(static_cast<int>(u), std::max(0, net_->anchors - 2));
    const float part = net_->anchors > 1 ? u - static_cast<float>(i) : 0.0f;
    const float* a = net_->times + i * 3 * kBands;
    const float* z = net_->anchors > 1 ? a + 3 * kBands : a;
    const auto mixed = [&](int k) { return a[k] * std::pow(z[k] / a[k], part); };
    const float decay = clamp_nan(knobs_[kDecay], 0.05f, 8.0f);
    s_.grab = kGrab * clamp_nan(knobs_[kDamp], 0.0f, 1.0f) + s_.shut;
    for (int b = 0; b < kBands; ++b) {
      s_.quick[at(b)] = 1.0f / (mixed(b) * std::min(decay, 1.0f)) + s_.grab;
      s_.slow[at(b)] = 1.0f / (mixed(kBands + b) * decay) + s_.grab;
      s_.swell[at(b)] = 1.0f / mixed(2 * kBands + b);
    }
    s_.decay = decay;
  }

  float fall_of(std::size_t b) const { return b < kBands ? s_.slow[b] : s_.quick[b - kBands]; }

  // Each tone's step per sample, from its pitch and its decay.
  void set_steps() {
    const float tuned = std::exp2(clamp_nan(knobs_[kVoct], -4.0f, 4.0f)) * (1.0f + s_.drop);
    for (int k = 0; k < net_->lines; ++k) {
      const float hz = net_->hz[k] * tuned;
      const float fall = net_->band ? (fall_of(net_->band[k]) - s_.grab) / net_->fall[k] : net_->fall[k] / s_.decay;
      const float mag = hz < 0.45f * fs_ ? std::exp(-(fall + s_.grab) / fs_) : 0.0f;
      s_.cr[at(k)] = mag * std::cos(2.0f * kPi * hz / fs_);
      s_.ci[at(k)] = mag * std::sin(2.0f * kPi * hz / fs_);
    }
  }

  // The network: loudness, openness and stroke in, levels in dB out.
  std::array<float, 2 * kBands + kLines> predict(float db, float open, float stroke) const {
    const DrumNet& n = *net_;
    std::array<float, 16> x{};
    x[0] = 0.1f * db + 1.0f;
    const auto place = [&x](int from, int count, float u) {  // between two neighbours
      const int i = std::min(static_cast<int>(u), std::max(0, count - 2));
      x[at(from + i)] = 1.0f - (u - static_cast<float>(i));
      if (count > 1) x[at(from + i + 1)] = u - static_cast<float>(i);
    };
    place(1, n.anchors, open * static_cast<float>(n.anchors - 1));
    place(1 + n.anchors, n.strokes, stroke);
    const int in = 1 + n.anchors + n.strokes, out = 2 * kBands + (n.band ? 0 : n.lines);
    std::array<float, kHidden> h;
    for (int o = 0; o < kHidden; ++o) {
      float v = n.b0[o];
      for (int i = 0; i < in; ++i) v += n.w0[o * in + i] * x[at(i)];
      h[at(o)] = v / (1.0f + std::abs(v));
    }
    std::array<float, 2 * kBands + kLines> y{};
    for (int o = 0; o < out; ++o) {
      y[at(o)] = n.b1[o];
      for (int i = 0; i < kHidden; ++i) y[at(o)] += n.w1[o * kHidden + i] * h[at(i)];
    }
    return y;
  }

  void strike(const Stroke& k) {
    const float asked = 30.0f * std::log10(std::max(k.vel, 1e-3f)), db = std::max(asked, net_->floor_db);
    const float soft = asked - db;  // softer than anything recorded: the softest, turned down
    const auto y = predict(db, k.open, k.stroke);
    click(k, db, db_gain(soft + 0.5f * normal()));

    // No two strokes are alike: neighbouring bands move together.
    Pending& p = *std::max_element(s_.pending.begin(), s_.pending.end(), [](const Pending& a, const Pending& b) {
      return (a.age < 0 ? 1 << 30 : a.age) < (b.age < 0 ? 1 << 30 : b.age);
    });
    p.age = 0;
    float quick = normal(), slow = normal();
    const float whole = 0.5f * normal();
    for (int b = 0; b < kBands; ++b) {
      quick = 0.85f * quick + 0.53f * normal();
      slow = 0.85f * slow + 0.53f * normal();
      p.quick[at(b)] = db_power(y[at(b)] + soft + whole + 0.7f * quick);
      p.slow[at(b)] = db_power(y[at(kBands + b)] + soft + whole + 0.7f * slow);
    }
    s_.ringing = true;
    if (net_->band) return;  // a cymbal's lines wait for the click to pass
    const float top = *std::max_element(&y[2 * kBands], &y[2 * kBands] + net_->lines);
    for (int m = 0; m < net_->lines; ++m) {
      const float level = y[at(2 * kBands + m)];
      const float a = db_gain(level + soft + normal() * (level > top - 12.0f ? 0.7f : 2.0f));
      feed(m, a, net_->phase[m], kRise);
    }
    s_.drop = std::max(s_.drop, net_->drop * std::exp(net_->drop_db * db));
    set_steps();
  }

  // Energy on its way into a tone, turning with it so that it arrives in step.
  void feed(int line, float amp, float phase, float seconds) {
    s_.ire[at(line)] += amp * std::cos(phase);
    s_.iim[at(line)] += amp * std::sin(phase);
    s_.enter[at(line)] = std::min(1.0f, 1.0f / (seconds * fs_));
    s_.feeding = std::max(s_.feeding, static_cast<int>(10.0f * seconds * fs_));
  }

  // Starts the recorded stroke nearest in loudness, or the next nearest when
  // that one has just been heard.
  void click(const Stroke& k, float db, float gain) {
    int best = 0, next = 0;
    float near = 1e9f, second = 1e9f;
    for (int t = 0; t < net_->takes; ++t) {
      const float* i = net_->take_info + 4 * t;
      const float far = std::abs(db - i[0]) + 20.0f * std::abs(k.open - i[1]) + 100.0f * std::abs(k.stroke - i[2]);
      if (far < near) {
        second = std::exchange(near, far);
        next = std::exchange(best, t);
      } else if (far < second) {
        second = far;
        next = t;
      }
    }
    if (second < near + 5.0f && (best == s_.heard || (next != s_.heard && xorshift32(rng_.state) & 1u))) best = next;
    s_.heard = best;
    Click& c = *std::max_element(s_.clicks.begin(), s_.clicks.end(), [](const Click& a, const Click& b) {
      return (a.pos < 0 ? 1e9f : a.pos) < (b.pos < 0 ? 1e9f : b.pos);
    });
    const float* info = net_->take_info + 4 * best;
    c = {best, 0.0f, gain * info[3] * db_gain(db - info[0]), k.attack, 0.0f};
  }

  void play_clicks(int from, int to) {
    const float step = std::exp2(clamp_nan(knobs_[kVoct], -4.0f, 4.0f)) * 48000.0f / fs_;
    const float follow = 1.0f - std::exp(-2.0f * kPi * kSnap / fs_);
    for (Click& c : s_.clicks) {
      if (c.pos < 0.0f) continue;
      const float* x = &takes_[at(c.take * net_->take_len)];
      for (int n = from; n < to && c.pos >= 0.0f; ++n) {
        const int i = static_cast<int>(c.pos);
        const float part = c.pos - static_cast<float>(i), v = x[i] + part * (x[i + 1] - x[i]);
        c.low += follow * (v - c.low);
        s_.buf[at(n)] += c.gain * (c.low + c.attack * (v - c.low));
        c.pos += step;
        if (c.pos >= static_cast<float>(net_->take_len - 1)) c.pos = -1.0f;
      }
    }
  }

  // Hands a stroke over to the body while its click fades: the noise bands
  // over the last quarter, a cymbal's lines at the start of it.
  void hand_over(int samples) {
    const float len = static_cast<float>(net_->take_len) / 48000.0f, quarter = 0.25f * len;
    for (Pending& p : s_.pending) {
      if (p.age < 0) continue;
      const float before = static_cast<float>(p.age) / fs_;
      p.age += samples;
      const float now = static_cast<float>(p.age) / fs_;
      if (now <= len - quarter) continue;
      const float part = (std::min(now, len) - std::max(before, len - quarter)) / quarter;
      if (net_->band && before <= len - quarter) ring_lines(p, now, quarter);
      for (std::size_t b = 0; b < kBands; ++b) {
        const float held = part * p.slow[b] * std::exp(-2.0f * now * s_.slow[b]), rise = std::exp(-now * s_.swell[b]);
        s_.power[0][b] += part * p.quick[b] * std::exp(-2.0f * now * s_.quick[b]);
        s_.power[1][b] += held;
        s_.power[2][b] += held * rise;
        s_.power[3][b] += held * rise * rise;
      }
      if (now >= len) p.age = -1;
    }
  }

  void ring_lines(const Pending& p, float now, float quarter) {
    for (int k = 0; k < net_->lines; ++k) {
      const std::size_t b = net_->band[k];
      const bool slow = b < kBands;
      const float luck = -std::log(1.0f - 0.95f * unit_float(xorshift32(rng_.state))) * 1.19f;  // levels scatter as recorded
      const float power = 2.0f * (1.0f - net_->loops) * (slow ? p.slow[b] : p.quick[b - kBands]) * std::exp(-2.0f * now * fall_of(b)) * luck;
      feed(k, net_->share[k] * std::sqrt(power), 2.0f * kPi * unit_float(xorshift32(rng_.state)),
           std::max(slow ? 1.0f / s_.swell[b] : 0.0f, 0.5f * quarter));
    }
  }

  void render() {
    s_.at = 0;
    s_.buf.fill(0.0f);
    const float dt = kBlock / fs_;
    const float before = std::exchange(s_.open, s_.open + (clamp_nan(knobs_[kOpen], 0.0f, 1.0f) - s_.open) * std::min(1.0f, dt / 0.004f));
    s_.shut = net_->anchors > 1 ? kShut * std::max(0.0f, before - s_.open) / dt : 0.0f;
    s_.drop *= std::exp(-dt / net_->last);
    if (s_.drop < 1e-5f) s_.drop = 0.0f;
    const std::array<float, 6> now{s_.open, s_.shut, knobs_[kVoct], knobs_[kDecay], knobs_[kDamp], s_.drop};
    if (now != set_for_ && (s_.ringing || s_.waiting > 0)) {
      set_for_ = now;
      set_times();
      set_steps();
    }
    int done = 0;
    for (int i = 0; i < s_.waiting; ++i) {
      const Stroke k = s_.strokes[at(i)];
      segment(done, k.at);
      strike(k);
      done = k.at;
    }
    s_.waiting = 0;
    segment(done, kBlock);
  }

  void segment(int from, int to) {
    if (from == to || !s_.ringing) return;
    play_clicks(from, to);
    hand_over(to - from);
    tones(from, to);
    noise(from, to);
  }

  void tones(int from, int to) {
    Block sum{};
    float level = 0.0f;
    const bool feeding = s_.feeding > 0;
    for (int g = 0; g < net_->lines; g += kLanes) {
      if (feeding) turn<true>(at(g), from, to, sum);
      else turn<false>(at(g), from, to, sum);
    }
    for (int k = 0; k < net_->lines; ++k) level = std::max(level, std::abs(s_.re[at(k)]) + std::abs(s_.im[at(k)]));
    if (feeding && (s_.feeding -= to - from) <= 0) {
      s_.ire.fill(0.0f);
      s_.iim.fill(0.0f);
    }
    for (int n = from; n < to; ++n)
      for (float v : sum[at(n)]) s_.buf[at(n)] += v;
    s_.level = level;
  }

  template <bool kFeeding>
  void turn(std::size_t g, int from, int to, Block& sum) {
    using Lane = std::array<float, kLanes>;
    const auto load = [g](const Lines& x) { Lane l; std::copy_n(&x[g], kLanes, l.begin()); return l; };
    Lane re = load(s_.re), im = load(s_.im), ire = load(s_.ire), iim = load(s_.iim);
    const Lane cr = load(s_.cr), ci = load(s_.ci), enter = load(s_.enter);
    for (int n = from; n < to; ++n) {
      auto& out = sum[at(n)];
      for (std::size_t l = 0; l < kLanes; ++l) {
        out[l] += re[l];
        if constexpr (kFeeding) {
          re[l] += enter[l] * ire[l];
          im[l] += enter[l] * iim[l];
          const float left = 1.0f - enter[l], r = ire[l] * cr[l] - iim[l] * ci[l];
          iim[l] = left * (ire[l] * ci[l] + iim[l] * cr[l]);
          ire[l] = left * r;
        }
        const float r = re[l] * cr[l] - im[l] * ci[l];
        im[l] = re[l] * ci[l] + im[l] * cr[l];
        re[l] = r;
      }
    }
    std::copy_n(re.begin(), kLanes, &s_.re[g]);
    std::copy_n(im.begin(), kLanes, &s_.im[g]);
    if constexpr (kFeeding) {
      std::copy_n(ire.begin(), kLanes, &s_.ire[g]);
      std::copy_n(iim.begin(), kLanes, &s_.iim[g]);
    }
  }

  void noise(int from, int to) {
    const float dt = static_cast<float>(to - from) / fs_, per = 1.0f / static_cast<float>(to - from);
    Bands step;
    float loud = 0.0f;
    for (std::size_t b = 0; b < kBands; ++b) {
      const float slow = std::exp(-2.0f * dt * s_.slow[b]), rise = std::exp(-dt * s_.swell[b]);
      s_.power[0][b] *= std::exp(-2.0f * dt * s_.quick[b]);
      s_.power[1][b] *= slow;
      s_.power[2][b] *= slow * rise;
      s_.power[3][b] *= slow * rise * rise;
      const float ring = s_.power[1][b] - 2.0f * s_.power[2][b] + s_.power[3][b];
      const float goal = std::sqrt(std::max(0.0f, net_->loops * (s_.power[0][b] + ring)));
      step[b] = (goal - s_.gain[b]) * per;
      loud = std::max({loud, goal, s_.gain[b], std::sqrt(s_.power[1][b])});
    }
    const bool busy = std::any_of(s_.pending.begin(), s_.pending.end(), [](const Pending& p) { return p.age >= 0; });
    if (loud < 1e-6f && s_.level < 1e-6f && s_.feeding <= 0 && !busy) return rest();
    // Two readings of the loops trade places, so no stretch is heard twice.
    s_.fade += dt / net_->swap;
    if (s_.fade >= 1.0f) {
      s_.fade -= std::floor(s_.fade);
      s_.here = s_.there;
      s_.there = somewhere();
    }
    const float a = std::cos(0.5f * kPi * s_.fade), z = std::sin(0.5f * kPi * s_.fade);
    for (int n = from; n < to; ++n) {
      const float* x = &loops_[at(s_.here * kBands)];
      const float* y = &loops_[at(s_.there * kBands)];
      std::array<float, kLanes> sum{};
      for (std::size_t b = 0; b < kBands; b += kLanes)
        for (std::size_t l = 0; l < kLanes; ++l) {
          s_.gain[b + l] += step[b + l];
          sum[l] += s_.gain[b + l] * (a * x[b + l] + z * y[b + l]);
        }
      for (float v : sum) s_.buf[at(n)] += v;
      s_.here = (s_.here + 1) % kLoop;
      s_.there = (s_.there + 1) % kLoop;
    }
  }

  // Silent: stop computing until the next stroke.
  void rest() {
    s_.re.fill(0.0f);
    s_.im.fill(0.0f);
    s_.gain.fill(0.0f);
    s_.power = {};
    s_.ringing = false;
  }

  struct State {
    alignas(32) Lines re{}, im{}, cr{}, ci{}, ire{}, iim{}, enter{};
    alignas(32) Bands gain{}, quick{}, slow{}, swell{};
    std::array<Bands, 4> power{};
    std::array<float, kBlock> buf{};
    std::array<Stroke, kStrikes> strokes{};
    std::array<Pending, kStrikes> pending{};
    std::array<Click, kPlayers> clicks{};
    float open = 0.0f, drop = 0.0f, fade = 0.0f, level = 0.0f, shut = 0.0f, grab = 0.0f, decay = 1.0f;
    int at = 0, waiting = 0, feeding = 0, heard = -1, here = 0, there = 0;
    bool ringing = false;
  };
  State s_;
  const DrumNet* net_ = &kKick;
  std::vector<float> loops_;  // [sample][band]
  std::vector<float> takes_;  // [take][sample]
  std::array<float, 8> knobs_{};
  std::array<float, 6> set_for_{};
  RisingEdge edge_;
  SeededRng rng_;
  float fs_ = 48000.0f;
};

std::unique_ptr<Module> make() { return std::make_unique<Drum>(); }
}  // namespace

const ModuleInfo drum_info{"drum", kIns, kCfgs, kOuts, &make};
}  // namespace ms::dsp

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include "dsp/modules.h"
#include "dsp/util.h"

// A bowed cello steered by a small network for as long as the note lasts. A few
// hundred times a second it turns pitch, string and loudness into the level of
// every harmonic and of the bow's noise; a handful of slow random streams keep
// the held note from standing still. The harmonics are one polynomial in a
// single rotating phasor. See docs/attribution.md ("cello") for the recordings,
// what was measured on them, and the methods this builds on.

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {{"gate", 0.f, false}, in_voct("voct", 0.f), {"vel", 0.f},
                              {"string", 0.f, false}, {"vibrato", 0.f},   {"pressure", 0.f},
                              {"noise", 1.f},       in_secs("attack", 0.12f), {"release", 1.f}};
constexpr ConfigInfo kCfgs[] = {{"seed", nullptr}};
constexpr OutputInfo kOuts[] = {{"out"}};

constexpr int kStrings = 4, kHarm = 160, kBands = 20, kBlock = 192;  // 4 ms at 48 kHz
constexpr int kEmbed = 3, kFeats = kEmbed + 3, kHidden = 8, kNoiseHidden = 12;
constexpr int kMix = 4, kCols = kMix + 1;  // learned curves the network mixes, and a fixed one
constexpr int kBodyRows = 64, kFineRows = 256, kOrderRows = 24;
constexpr int kStreams = 6;  // slow streams that every harmonic hears its own blend of
constexpr float kOpenMidi[kStrings] = {36, 43, 50, 57};  // C G D A
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kLogLo = 4.0943446f, kLogHi = 9.6803440f;  // ln 60, ln 16000
constexpr float kDb = 0.115129255f;                        // dB to nepers

// Everything learned from the recordings; tools/train_cello.py writes the values.
struct CelloNet {
  float embed[kStrings * kEmbed];
  float w0[kFeats * kHidden], b0[kHidden];
  float w1[kHidden * 2 * kMix], b1[2 * kMix];
  float body[kBodyRows * kCols];    // level curves over log frequency
  float fine[kFineRows];            // the body's narrow peaks
  float order[kOrderRows * kCols];  // level curves over log harmonic number
  float noise_w0[kFeats * kNoiseHidden], noise_b0[kNoiseHidden];
  float noise_w1[kNoiseHidden * kBands], noise_b1[kBands];
};
#include "dsp/cello.inc"

float db_gain(float db) { return std::exp(db * kDb); }

constexpr float kOwn = 0.85f, kStroke = 0.4f;  // shares of the scatter: the note's, the stroke's
constexpr float kFlutter = 1.7f;               // how far each harmonic wanders by itself
constexpr float kOverlap = 0.9f;               // the noise bands' skirts add up

constexpr auto kRamp = [] {  // 1, 2, 3 .. kBlock
  std::array<float, kBlock> r{};
  for (std::size_t n = 0; n < kBlock; ++n) r[n] = static_cast<float>(n + 1);
  return r;
}();

struct Spot {  // a place between two rows of a table
  int row;
  float share;
};
Spot spot(float log_hz, int rows) {
  const float u = std::clamp((log_hz - kLogLo) / (kLogHi - kLogLo), 0.0f, 1.0f) * (static_cast<float>(rows) - 1.001f);
  const int row = static_cast<int>(u);
  return {row, u - static_cast<float>(row)};
}

// One hidden layer, soft-signed. Weights are stored input by input.
template <std::size_t In, std::size_t Hid, std::size_t Out>
void run_net(const float (&w0)[In * Hid], const float (&b0)[Hid], const float (&w1)[Hid * Out], const float (&b1)[Out],
             const std::array<float, In>& x, std::array<float, Out>& y) {
  std::copy_n(b1, Out, y.begin());
  for (std::size_t h = 0; h < Hid; ++h) {
    float v = b0[h];
    for (std::size_t i = 0; i < In; ++i) v += x[i] * w0[i * Hid + h];
    v /= 1.0f + std::abs(v);
    for (std::size_t o = 0; o < Out; ++o) y[o] += v * w1[h * Out + o];
  }
}

// Unit-variance noise through two one-pole low-passes, at unit level again.
struct Drift {
  float a = 1.0f, b = 1.0f, gain = 1.0f, x = 0.0f, y = 0.0f;
  void set(float hz, float hz2, float rate) {
    a = 1.0f - std::exp(-2.0f * kPi * hz / rate);
    b = 1.0f - std::exp(-2.0f * kPi * hz2 / rate);
    const float p = 1.0f - a, q = 1.0f - b;
    gain = std::sqrt((1.0f - p * q) * (1.0f - p * p) * (1.0f - q * q) / (1.0f + p * q)) / (a * b);
  }
  float operator()(float w) {
    x += a * (w - x);
    y += b * (x - y);
    return y * gain;
  }
};

class Cello final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    fs_ = static_cast<float>(rate);
    seed_ = cfg_seed(cfg);
    rng_.seed(seed_);
    s_ = {};
    const float frames = fs_ / kBlock;
    dt_ = 1.0f / frames;
    s_.bow.set(0.45f, 3.0f, frames);
    s_.tremble.set(3.0f, 9.0f, frames);
    s_.drift.set(0.25f, 40.0f, frames);
    s_.wander.set(1.5f, 8.0f, frames);
    s_.jitter.set(9.0f, 60.0f, frames);
    s_.sway.set(0.4f, 1.0f, frames);
    for (Drift& d : s_.streams) d.set(0.8f, 8.0f, frames);
    for (int i = 0; i < static_cast<int>(frames); ++i) move();  // start them mid-flow
    tabulate();
    tune_bands();
  }

  void process(const float* ins, float* outs) override {
    const bool held = ins[0] > 0.5f;
    const float voct = clamp_nan(ins[1], -4.0f, 4.0f);
    const bool rose = edge_(ins[0]);
    // A jump under a held gate is a slur: the same bow stroke on a new note.
    const bool slur = held && !rose && std::abs(voct - s_.asked) > 0.5f / 12.0f;
    s_.asked = voct;
    if (rose || slur) place(ins, rose);
    s_.held = held;
    if (s_.at == kBlock) render(ins);
    outs[0] = s_.buf[static_cast<std::size_t>(s_.at++)];
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Cello&>(other);
    s_ = o.s_;
    edge_ = o.edge_;
    rng_.carry(o.rng_);
  }

 private:
  using Row = std::array<float, kHarm>;

  float bipolar() { return 2.0f * unit_float(xorshift32(rng_.state)) - 1.0f; }
  float normal() { return bipolar() + bipolar() + bipolar(); }  // unit variance
  static float hashed(std::uint32_t key) {                      // unit variance, the same every time
    std::uint32_t h = key * 2654435761u;
    h ^= h >> 15;
    h = h * 2246822519u + 1u;
    return 2.0f * unit_float(xorshift32(h)) + 2.0f * unit_float(xorshift32(h)) + 2.0f * unit_float(xorshift32(h)) - 3.0f;
  }

  // What depends on the harmonic's number alone.
  void tabulate() {
    for (std::size_t k = 0; k < kHarm; ++k) {
      const float n = static_cast<float>(k + 1), octave = std::log2(n);
      log_n_[k] = std::log(n);
      const float u = log_n_[k] / std::log(static_cast<float>(kHarm)) * (kOrderRows - 1.001f);
      const auto row = static_cast<std::size_t>(u);
      const float t = u - static_cast<float>(row);
      for (std::size_t c = 0; c < kCols; ++c)
        order_[c][k] = std::lerp(kNet.order[row * kCols + c], kNet.order[(row + 1) * kCols + c], t);
      scatter_[k] = std::min(2.9f + 0.8f * octave, 4.7f);  // dB, measured round the network's curve
      // Fixed phases, as unrelated as a real string's: its wave peaks no higher.
      const float turn = 2.0f * kPi * unit_float(static_cast<std::uint32_t>(k + 7) * 2654435761u);
      cos0_[k] = std::cos(turn);
      sin0_[k] = std::sin(turn);
    }
  }

  // Twenty bands of noise from 100 Hz to 16 kHz, each a pole used twice.
  void tune_bands() {
    const float ratio = std::pow(160.0f, 1.0f / kBands);
    for (std::size_t b = 0; b < kBands; ++b) {
      const float lo = 100.0f * std::pow(ratio, static_cast<float>(b)), mid = lo * std::sqrt(ratio);
      const float r = std::exp(-kPi * 1.3f * lo * (ratio - 1.0f) / fs_), w = 2.0f * kPi * mid / fs_, r2 = r * r;
      cr_[b] = r * std::cos(w);
      ci_[b] = r * std::sin(w);
      // Unit level from uniform noise. Neighbours meet out of phase, so every
      // other one is turned over; together they then read kOverlap too high.
      const float gain = kOverlap * std::sqrt(6.0f * std::pow(1.0f - r2, 3.0f) / (1.0f + r2));
      unit_[b] = mid * ratio > 0.45f * fs_ ? 0.0f : (b % 2 ? -gain : gain);
    }
  }

  // Puts the finger down: at a new stroke the bow bites again, in a slur the
  // stroke goes on.
  void place(const float* ins, bool stroke) {
    const float midi = 57.0f + 12.0f * s_.asked;
    const int asked = round_clamp(ins[3], 0, kStrings, 0);  // 1 = A, 4 = C
    s_.string = kStrings - asked;
    if (asked == 0)  // unasked, the string that plays it nearest the nut
      for (s_.string = kStrings - 1; s_.string > 0 && kOpenMidi[s_.string] > midi + 0.5f;) --s_.string;
    if (!stroke) {
      for (float& e : s_.env) e *= 0.75f;
      return;
    }
    const bool fresh = s_.env[0] < 0.01f;
    const float vel = clamp_nan(ins[2], 0.0f, 1.0f);
    if (fresh) s_.pitch = s_.asked;
    s_.at = kBlock;
    s_.age = 0.0f;
    s_.scoop = fresh ? -50.0f + 15.0f * vel + 15.0f * normal() : 0.0f;
    s_.scratch = 22.0f * std::pow(vel, 5.0f) * std::exp(0.4f * normal());
    s_.settled = false;
    blend(clamp_nan(ins[7], 0.005f, 5.0f) * (1.5f - vel) * std::exp(0.2f * normal()), vel, fresh);
  }

  // Draws how this stroke's harmonics rise, fall, scatter and flutter.
  void blend(float rise, float vel, bool fresh) {
    constexpr float kLet[kStrings] = {0.7f, 0.9f, 1.1f, 1.3f};  // thin strings stop sooner
    const float fall = std::lerp(40.0f, 300.0f, vel) * kLet[s_.string];
    for (std::size_t k = 0; k < kHarm; ++k) {
      s_.env[k] *= fresh ? 0.0f : 0.35f;
      s_.rise[k] = 1.0f - std::exp(-dt_ / (rise * std::exp(0.2f * normal())));
      s_.fall[k] = fall * (1.0f - 0.72f * std::exp(-static_cast<float>(k) / 1.1f)) * std::exp(0.2f * normal());
      s_.draw[k] = normal();
      s_.swing[k] = std::exp2(0.7f * normal());
      float level = 1e-9f, phase = 1e-9f;
      for (std::size_t j = 0; j < kStreams; ++j) {
        s_.to_level[j][k] = normal();
        s_.to_phase[j][k] = normal();
        level += s_.to_level[j][k] * s_.to_level[j][k];
        phase += s_.to_phase[j][k] * s_.to_phase[j][k];
      }
      for (std::size_t j = 0; j < kStreams; ++j) {
        s_.to_level[j][k] /= std::sqrt(level);
        s_.to_phase[j][k] /= std::sqrt(phase);
      }
    }
  }

  // Steps every slow stream.
  void move() {
    s_.wobble = s_.bow(normal());
    s_.quiver = s_.tremble(normal());
    s_.cents[0] = s_.drift(normal());
    s_.cents[1] = s_.wander(normal());
    s_.cents[2] = s_.jitter(normal());
    s_.lilt = s_.sway(normal());
    for (std::size_t j = 0; j < kStreams; ++j) s_.now[j] = s_.streams[j](normal());
  }

  // This frame's pitch in Hz: glide, vibrato, the flat start and the drift.
  float steer(const float* ins, float vel) {
    s_.pitch += (s_.asked - s_.pitch) * (1.0f - std::exp(-dt_ / 0.008f));
    s_.sweep += (5.4f + 0.3f * s_.lilt) * dt_;
    s_.sweep -= std::floor(s_.sweep);
    const float in = s_.age / 0.35f, depth = 30.0f * s_.shake * (1.0f - std::exp(-in * in));
    s_.shake += (clamp_nan(ins[4], 0.0f, 4.0f) - s_.shake) * (1.0f - std::exp(-dt_ / 0.08f));
    const float cents = depth * (1.0f + 0.15f * s_.quiver) * std::sin(2.0f * kPi * s_.sweep) + s_.scoop * std::exp(-s_.age / 0.045f) +
                        (1.0f + 2.6f * vel * vel) * s_.cents[0] + (0.25f + 0.8f * vel * vel * vel) * (s_.cents[1] + s_.wobble) +
                        0.55f * s_.cents[2];
    return std::min(220.0f * std::exp2(s_.pitch + cents / 1200.0f), 0.4f * fs_);
  }

  // The network's level for each harmonic, dB, before it is set to a loudness.
  // The body is read where each harmonic is now, so vibrato makes it flicker.
  void levels(const std::array<float, kFeats>& x, float log_f0, float pressure, Row& db) {
    std::array<float, 2 * kMix> mix;
    run_net<kFeats, kHidden, 2 * kMix>(kNet.w0, kNet.b0, kNet.w1, kNet.b1, x, mix);
    // Beyond what any smooth curve holds, each harmonic has peaks a fifth of a
    // semitone wide that belong to the note, and a share new every stroke.
    const float knot = (log_f0 / 0.69314718f) * 64.0f, base = std::floor(knot);
    const float t = knot - base, ease = t * t * (3.0f - 2.0f * t);
    const auto key = static_cast<std::uint32_t>(static_cast<int>(base)) * 1024u + static_cast<std::uint32_t>(s_.string) * 256u;
    for (std::size_t k = 0; k < static_cast<std::size_t>(s_.count); ++k) {
      const float lf = log_f0 + log_n_[k];
      const Spot b = spot(lf, kBodyRows), f = spot(lf, kFineRows);
      const float* row = &kNet.body[b.row * kCols];
      float sum = std::lerp(row[0], row[kCols], b.share) + order_[0][k] +
                  std::lerp(kNet.fine[f.row], kNet.fine[f.row + 1], f.share);
      for (std::size_t c = 1; c < kCols; ++c)
        sum += 3.0f * (mix[c - 1] * std::lerp(row[c], row[c + kCols], b.share) + mix[kMix + c - 1] * order_[c][k]);
      const auto id = key + static_cast<std::uint32_t>(k);
      const float own = std::lerp(hashed(id), hashed(id + 1024u), ease);
      db[k] = -30.0f + 10.0f * sum + scatter_[k] * std::clamp(kOwn * own + kStroke * s_.draw[k], -1.8f, 1.5f);
    }
    if (pressure != 0.0f) press(pressure, db);
  }

  // A harder bow keeps the string's corner sharper: a law measured on a string
  // bowed by a robot. 0 is the bow the recordings had.
  void press(float pressure, Row& db) const {
    constexpr float kCorner = 32.6f;
    const float corner = kCorner * std::exp2(1.23f * pressure);
    for (std::size_t k = 0; k < static_cast<std::size_t>(s_.count); ++k) {
      const float n = static_cast<float>(k + 1), a = n / corner, b = n / kCorner;
      db[k] -= 8.62f * std::log10((1.0f + a * a) / (1.0f + b * b));
    }
  }

  // Scales the harmonics to `loud`, moves them, and writes this frame's targets.
  void bow_harmonics(const Row& db, float vel, float loud, float f0) {
    Row power;
    float total = 1e-9f;
    for (std::size_t k = 0; k < static_cast<std::size_t>(s_.count); ++k) total += power[k] = db_gain(2.0f * db[k]);
    // Follow the total slowly, so vibrato still moves the note's own level.
    s_.level += (std::log(total) * 0.5f - s_.level) * (s_.settled ? 1.0f - std::exp(-dt_ / 0.15f) : 1.0f);
    s_.settled = true;
    const float scale = 1.41421356f * loud * std::exp(-s_.level);
    const float shared = kDb * ((0.95f + 0.2f * vel * vel * vel) * s_.wobble + 0.15f * s_.quiver);
    const float grip = std::lerp(0.0f, 0.125f, vel * vel * vel), depth = kFlutter * 0.23f * std::pow(f0 / 130.0f, 0.35f);
    for (std::size_t k = 0; k < static_cast<std::size_t>(s_.count); ++k) {
      float level = 0.0f, phase = 0.0f;
      for (std::size_t j = 0; j < kStreams; ++j) {
        level += s_.now[j] * s_.to_level[j][k];
        phase += s_.now[j] * s_.to_phase[j][k];
      }
      // Weak harmonics move more: 0.42 octaves of swing for every 6 dB.
      const float faint = std::clamp(total / (power[k] + 1e-12f), 1.0f, 3e4f);
      const float swing = std::min(depth * s_.swing[k] * std::exp(0.19f * log_n_[k] + 0.21f * std::log(faint)), 5.0f);
      const float a = scale * std::sqrt(power[k]) * s_.env[k] *
                      std::exp(shared / (1.0f + static_cast<float>(k) * grip) + kDb * swing * level);
      const float p = std::min(0.23f * swing, 0.8f) * std::clamp(phase, -2.5f, 2.5f);
      const float c = std::cos(p), s = std::sin(p);
      s_.re1[k] = a * (cos0_[k] * c - sin0_[k] * s);
      s_.im1[k] = a * (cos0_[k] * s + sin0_[k] * c);
    }
    for (std::size_t k = static_cast<std::size_t>(s_.count); k < kHarm; ++k) s_.re1[k] = s_.im1[k] = 0.0f;
    // The top ones are often far below hearing: leave them out of the sum.
    const float faintest = 1e-5f * std::max(loud, 0.01f);
    while (s_.count > 1 && std::abs(s_.re1[s_.count - 1]) + std::abs(s_.im1[s_.count - 1]) < faintest)
      --s_.count;
  }

  // The bow leaves or bites: every harmonic climbs to 1 or falls in dB.
  void envelopes(float release) {
    const float slow = -kDb * dt_ / clamp_nan(release, 0.02f, 50.0f);
    for (std::size_t k = 0; k < kHarm; ++k) {
      float& e = s_.env[k];
      if (s_.held) e += (1.0f - e) * s_.rise[k];
      else e *= std::exp(slow * (e > 0.056f ? s_.fall[k] : std::min(s_.fall[k], 100.0f)));
    }
    if (s_.held) s_.hiss += (1.0f - s_.hiss) * (1.0f - std::exp(-dt_ / 0.02f));
    else s_.hiss *= std::exp(slow * 140.0f);
  }

  void bow_noise(const std::array<float, kFeats>& x, float amount, float pressure, float f0) {
    std::array<float, kBands> db;
    run_net<kFeats, kNoiseHidden, kBands>(kNet.noise_w0, kNet.noise_b0, kNet.noise_w1, kNet.noise_b1, x, db);
    // Measuring noise between harmonics loses some of it; this gives it back.
    const float lift = std::clamp(5.0f - 1.26f * std::log2(f0 / 100.0f), 2.0f, 3.8f) + 5.0f * pressure + 4.0f * s_.vel * s_.vel * s_.vel;
    const float bite = s_.scratch * std::exp(-s_.age / 0.045f) * (1.0f - std::exp(-s_.age / 0.012f));
    const float gain = amount * s_.hiss * (1.0f + bite);
    for (std::size_t b = 0; b < kBands; ++b) s_.drive1[b] = gain * db_gain(10.0f * db[b] + lift) * unit_[b];
  }

  void render(const float* ins) {
    s_.at = 0;
    if (!s_.held && s_.env[0] < 1e-5f) {
      if (s_.quiet) return;
      s_.env.fill(0.0f);
      s_.quiet = true;
    } else {
      s_.quiet = false;
    }
    const float vel = clamp_nan(ins[2], 0.0f, 1.0f), pressure = clamp_nan(ins[5], -2.0f, 1.0f);
    s_.vel += (vel - s_.vel) * (s_.settled ? 1.0f - std::exp(-dt_ / 0.02f) : 1.0f);
    move();
    const float f0 = steer(ins, s_.vel), lf2 = std::log2(f0);
    s_.count = std::clamp(static_cast<int>(std::min(15000.0f, 0.42f * fs_) / f0), 1, kHarm);
    envelopes(ins[8]);
    // The recordings' pp, mf and ff sit at 0.25, 0.6 and 1; below that the bow
    // hardly touches and the note fades to nothing.
    const float loud = 0.42f + 0.51f * s_.vel;
    const float gain = db_gain(-52.0f + 40.0f * loud) * std::min(1.0f, 8.0f * s_.vel);
    const auto str = static_cast<std::size_t>(s_.string);
    const std::array<float, kFeats> x{kNet.embed[str * kEmbed], kNet.embed[str * kEmbed + 1], kNet.embed[str * kEmbed + 2],
                                      lf2 - std::log2(440.0f) - (kOpenMidi[str] - 69.0f) / 12.0f - 0.6f, lf2 - 7.6f, 3.0f * loud - 1.5f};
    Row db;
    levels(x, std::log(f0), pressure, db);
    bow_harmonics(db, s_.vel, gain, f0);
    bow_noise(x, gain * clamp_nan(ins[6], 0.0f, 8.0f), pressure, f0);
    s_.age += dt_;
    sound(f0);
  }

  using Buffer = std::array<float, kBlock>;

  // Sums the harmonics by Horner's rule: every one is a power of one phasor.
  void sound(float f0) {
    const float step0 = s_.step, step1 = f0 / fs_;
    alignas(32) Buffer zr, zi, yr{}, yi{};
    // The phasor turns a little faster or slower at each sample: a chirp,
    // started exactly each block so rounding never builds up.
    const float bend = (step1 - step0) / kBlock;
    const double turn = 2.0 * std::numbers::pi;
    double r = std::cos(turn * s_.phase), i = std::sin(turn * s_.phase);
    double sr = std::cos(turn * (step0 + 0.5 * bend)), si = std::sin(turn * (step0 + 0.5 * bend));
    const double br = std::cos(turn * bend), bi = std::sin(turn * bend);
    for (std::size_t n = 0; n < kBlock; ++n) {
      const double nr = r * sr - i * si, ns = sr * br - si * bi;
      i = r * si + i * sr;
      r = nr;
      si = sr * bi + si * br;
      sr = ns;
      zr[n] = static_cast<float>(r);
      zi[n] = static_cast<float>(i);
    }
    s_.phase += kBlock * 0.5 * (static_cast<double>(step0) + step1);
    s_.phase -= std::floor(s_.phase);
    s_.step = step1;
    for (auto k = static_cast<std::size_t>(std::max(s_.count, s_.last_count)); k-- > 0;) harmonic(k, zr, zi, yr, yi);
    s_.last_count = s_.count;
    std::copy(yr.begin(), yr.end(), s_.buf.begin());
    hiss(zr);
  }

  void harmonic(std::size_t k, const Buffer& zr, const Buffer& zi, Buffer& yr, Buffer& yi) {
    const float cr = s_.re[k], ci = s_.im[k];
    const float dr = (s_.re1[k] - cr) / kBlock, di = (s_.im1[k] - ci) / kBlock;
    for (std::size_t n = 0; n < kBlock; ++n) {
      const float t = kRamp[n];
      const float ar = yr[n] + cr + dr * t, ai = yi[n] + ci + di * t;
      yr[n] = ar * zr[n] - ai * zi[n];
      yi[n] = ar * zi[n] + ai * zr[n];
    }
    s_.re[k] = s_.re1[k];
    s_.im[k] = s_.im1[k];
  }

  // Bow noise comes in puffs, one for each time the string slips.
  void hiss(const Buffer& zr) {
    constexpr float kPuff[kStrings] = {0.66f, 0.45f, 0.38f, 0.25f};
    const float m = kPuff[s_.string];
    std::array<float, kBands> step;
    for (std::size_t b = 0; b < kBands; ++b) step[b] = (s_.drive1[b] - s_.drive[b]) / kBlock;
    for (std::size_t n = 0; n < kBlock; ++n) {
      const float c = zr[n], puff = std::max(1.0f + m * (c * (0.4f + c * (0.9f + 0.8f * c)) - 0.45f), 0.05f);
      const float w = bipolar() * std::sqrt(puff);
      std::array<float, kBands> out;
      for (std::size_t b = 0; b < kBands; ++b) {
        const float pr = s_.ar[b] * cr_[b] - s_.ai[b] * ci_[b] + w * (s_.drive[b] += step[b]);
        s_.ai[b] = s_.ar[b] * ci_[b] + s_.ai[b] * cr_[b];
        s_.ar[b] = pr;
        const float qr = s_.br[b] * cr_[b] - s_.bi[b] * ci_[b] + pr;
        s_.bi[b] = s_.br[b] * ci_[b] + s_.bi[b] * cr_[b] + s_.ai[b];
        s_.br[b] = out[b] = qr;
      }
      for (float v : out) s_.buf[n] += v;
    }
  }

  struct State {
    alignas(32) Row re{}, im{}, re1{}, im1{};  // each harmonic now, and at the block's end
    Row env{}, rise{}, fall{}, draw{}, swing{};
    std::array<Row, kStreams> to_level{}, to_phase{};
    std::array<Drift, kStreams> streams;
    std::array<float, kStreams> now{};
    Drift bow, tremble, drift, wander, jitter, sway;
    alignas(32) std::array<float, kBands> ar{}, ai{}, br{}, bi{}, drive{}, drive1{};
    std::array<float, kBlock> buf{};
    std::array<float, 3> cents{};
    double phase = 0.0;
    float asked = 0.0f, pitch = 0.0f, vel = 0.0f, step = 0.0f, level = 0.0f, sweep = 0.0f, shake = 0.0f, age = 0.0f;
    float scoop = 0.0f, scratch = 0.0f, hiss = 0.0f, wobble = 0.0f, quiver = 0.0f, lilt = 0.0f;
    int string = 0, count = 1, last_count = 1, at = kBlock;
    bool held = false, settled = false, quiet = true;
  };
  State s_;
  Row log_n_{}, scatter_{}, cos0_{}, sin0_{};
  std::array<Row, kCols> order_{};
  std::array<float, kBands> cr_{}, ci_{}, unit_{};
  RisingEdge edge_;
  SeededRng rng_;
  std::uint32_t seed_ = 1u;
  float fs_ = 48000.0f, dt_ = 0.004f;
};

std::unique_ptr<Module> make() { return std::make_unique<Cello>(); }
}  // namespace

const ModuleInfo cello_info{"cello", kIns, kCfgs, kOuts, &make};
}  // namespace ms::dsp

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>
#include "dsp/input_key.h"
#include "dsp/modules.h"
#include "dsp/util.h"
#include "io/wav.h"

namespace ms::dsp {
namespace {

constexpr InputInfo kIns[] = {
    {"trig", 0.0f},
    {"pitch", 0.0f},
    {"level", 1.0f},
    {"start", 0.0f, false},
    {"reverse", 0.0f, false},
};
constexpr const char* kLoop[] = {"off", "on", nullptr};
constexpr const char* kPlay[] = {"trig", "gate", nullptr};
constexpr ConfigInfo kCfg[] = {
    {"file", nullptr, ConfigKind::Text},   // arbitrary path string (quoted in the patch)
    {"loop", kLoop},
    {"slices", nullptr},
    {"play", kPlay},
};
std::string validate(const Config& cfg) {
  const double n = cfg_num(cfg, "slices", 1.0);
  return n >= 1.0 && n <= 1024.0 && n == std::floor(n) ? "" : "slices must be an integer in 1..1024";
}
// Retrigger crossfade, gate release and loop-seam / end-of-file slew, seconds.
constexpr float kFade = 0.005f;
constexpr OutputInfo kOuts[] = {
    {"out"},
    {"eos"},
    {"out_l"},
    {"out_r"},
};

class Sampler final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    engine_rate_ = static_cast<float>(rate);
    pitch_key_ = {};
    loop_ = (cfg_str(cfg, "loop", "off") == "on");
    gate_ = cfg_enum(cfg, "play", kPlay) == 1;
    slices_ = std::clamp(std::floor(cfg_num(cfg, "slices", 1.0)), 1.0, 1024.0);
    for (Bus& b : bus_) b = Bus{};
    len_ = 0;
    file_rate_ = engine_rate_;

    const std::string file = cfg_str(cfg, "file", "");
    if (!file.empty()) {
      io::WavData w;
      if (io::load_sample(file, w)) {
        // Bus 0 is any channel count mixed down to mono, all that `out` needs.
        // A stereo file adds bus 1, half the difference: l and r are their
        // sum and difference.
        std::vector<float> mono(w.frames);
        const size_t ch = static_cast<size_t>(w.channels);
        for (size_t fr = 0; fr < w.frames; ++fr) {
          float acc = 0.0f;
          for (size_t c = 0; c < ch; ++c) acc += w.samples[fr * ch + c];
          mono[fr] = acc / static_cast<float>(w.channels);
        }
        len_ = mono.size();
        file_rate_ = static_cast<float>(w.sample_rate);
        bus_[0].mips = build_mips(std::move(mono));
        if (ch == 2) {
          std::vector<float> side(w.frames);
          for (size_t fr = 0; fr < w.frames; ++fr)
            side[fr] = 0.5f * (w.samples[2 * fr] - w.samples[2 * fr + 1]);
          bus_[1].mips = build_mips(std::move(side));
        }
      }
    }
    lo_ = 0.0;
    end_ = static_cast<double>(len_);
    pos_ = 0.0;
    // Plays once at load, from `start`; trig can restart. A chopped or
    // gated file waits.
    playing_ = len_ > 0 && slices_ == 1.0 && !gate_;
    unread_ = playing_;
    trig_edge_ = RisingEdge{};
    fade_ = kFade * engine_rate_;
    left_ = fade_;
    old_left_ = 0.0f;
    rev_ = old_rev_ = seam_ = false;
  }

  void process(const float* ins, float* outs) override {
    const float trig = ins[0];
    const float level = ins[2];
    if (pitch_key_.changed({ins[1]})) {  // skip pow at a held pitch
      // Clamped like svf/ladder v_oct: a non-finite or absurd pitch would make
      // pos_ non-finite, and casting that to an index is undefined.
      const float pitch = sanitize_clamp(ins[1], -24.0f, 24.0f);
      step_ = static_cast<double>(file_rate_ / engine_rate_) *
              std::pow(2.0, static_cast<double>(pitch));
      mip_ = pick(step_);
    }

    // Rising edge on trig restarts playback from `start` at full level.
    const bool hit = trig_edge_(trig);
    if ((hit || unread_) && len_ > 0) begin(ins[3], ins[4] > 0.5f, playing_ && !unread_);
    unread_ = false;
    if (gate_ && playing_ && !(trig > 0.5f)) playing_ = --left_ > 0.0f;  // released

    float y[2] = {0.0f, 0.0f};
    for (size_t c = 0; c < 2 && !bus_[c].mips.empty(); ++c) y[c] = sound(bus_[c]);

    float eos = 0.0f;
    const double before = pos_;
    if (playing_) {
      pos_ += step_;
      playing_ = loop_ || pos_ < end_;  // one-shot ends
      eos = static_cast<float>(!playing_);
      if (pos_ >= end_) pos_ = lo_ + std::fmod(pos_ - lo_, end_ - lo_);
    }
    seam_ = pos_ < before;
    if (old_left_ > 0.0f) {  // the fade head holds the last frame at the end
      old_left_ -= 1.0f;
      old_pos_ = std::min(old_pos_ + step_, static_cast<double>(len_ - 1));
    }

    outs[0] = y[0] * level;
    outs[1] = eos;
    outs[2] = (y[0] + y[1]) * level;
    outs[3] = (y[0] - y[1]) * level;
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Sampler&>(other);
    pos_ = o.pos_;
    playing_ = o.playing_;
    unread_ = o.unread_ && playing_;
    trig_edge_ = o.trig_edge_;
    old_pos_ = std::min(o.old_pos_, static_cast<double>(len_) - 1.0);
    old_left_ = o.old_left_;
    rev_ = o.rev_;
    old_rev_ = o.old_rev_;
    if (gate_) left_ = o.left_;
    seam_ = o.seam_;
    for (size_t c = 0; c < 2; ++c) {
      bus_[c].last = o.bus_[c].last;
      bus_[c].seam_dc = o.bus_[c].seam_dc;
    }
    // A reload may have loaded a shorter buffer; keep the read positions valid.
    if (pos_ >= static_cast<double>(len_)) {
      pos_ = 0.0;
      playing_ = playing_ && loop_ && len_ > 0;
      old_left_ = 0.0f;
    }
    // Nothing would ever start these without a trig: a file that was missing
    // before the edit, and a finished one-shot that now loops.
    // A gated one starts only under a high gate.
    if (!playing_ && len_ > 0 && (!gate_ || trig_edge_.prev > 0.5f) && (o.len_ == 0 || (loop_ && !o.loop_))) {
      pos_ = 0.0;
      left_ = fade_;
      playing_ = true;
    }
    if (len_ > 0) enter(pos_ / static_cast<double>(len_) * slices_);
  }

 private:
  static constexpr int kMaxMips = 6;  // levels 0..5: clean up to +5 octaves
  static constexpr double kLevelRate[kMaxMips] = {1.0, 0.5, 0.25, 0.125, 0.0625, 0.03125};
  // Which mip levels to read: `mix` of the way from level k to k + 1.
  struct Mip { int k = 0; float mix = 0.0f; };
  // One signal read from the file, with what its main head needs to slew.
  struct Bus {
    std::vector<std::vector<float>> mips;  // level 0 = the file, len_ frames + guard
    float last = 0.0f;                     // main head's last raw output
    Declick seam_dc;

    // The sample at file position pos in (-1, len_).
    float read(double pos, const Mip& m) const {
      const float a = read_level(m.k, pos);
      return m.mix > 0.0f ? a + m.mix * (read_level(m.k + 1, pos) - a) : a;
    }
    // 4-point, 3rd-order Hermite: exact on whole frames, and its images sit
    // far lower than linear interpolation's once a level plays sped up.
    float read_level(int k, double pos) const {
      const std::vector<float>& b = mips[static_cast<size_t>(k)];
      const double p = pos * kLevelRate[k];
      const size_t before = p < 0.0;  // between the guard frame and frame 0
      const size_t i = std::min(static_cast<size_t>(p + static_cast<double>(before)), b.size() - 5);
      const float t = static_cast<float>(p - static_cast<double>(i)) + static_cast<float>(before);
      const float* f = &b[i + 1 - before];  // f[1] = frame i
      const float xm = f[0], x0 = f[1], x1 = f[2], x2 = f[3];
      const float c1 = 0.5f * (x1 - xm);
      const float c2 = xm - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
      const float c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
      return ((c3 * t + c2) * t + c1) * t + x0;
    }
  };

  // The bounds of the slice that position `at`, counted in slices, falls in.
  // The margin keeps a slice number a shade under its integer in its slice.
  void enter(double at) {
    const double slice = static_cast<double>(len_) / slices_;
    const double n = std::min(std::floor(at + 1e-4), slices_ - 1.0);
    lo_ = n * slice;
    end_ = (n + 1.0) * slice;
  }
  // Starts a voice at `start`, counted in slices. At the top of a whole file
  // the voice still sounding moves to the fade head and dies out under it.
  // Anywhere else the step from the old voice to the new is slewed out, so a
  // break played back slice by slice in order is the break.
  void begin(float start, bool reverse, bool sounding) {
    const double at = static_cast<double>(sanitize_clamp(start, 0.0f, static_cast<float>(slices_)));
    const double from = pos_;
    const float from_left = std::exchange(left_, fade_);
    const bool from_rev = std::exchange(rev_, reverse);
    enter(at);
    const double slice = end_ - lo_, n = std::round(at);
    pos_ = std::min((std::abs(at - n) < 1e-4 ? n : at) * slice, static_cast<double>(len_) - 1.0);
    seam_ = slices_ > 1.0 || pos_ > 0.0;
    playing_ = true;
    for (Bus& b : bus_) b.last += b.seam_dc.offset;  // with what is left of the last slew
    if (seam_ || !sounding) return;
    old_pos_ = from;
    old_rev_ = from_rev;
    old_left_ = from_left;
  }
  // This sample of one bus: the main head, and what is left of the old one.
  float sound(Bus& b) {
    float v = playing_ ? b.read(file_pos(pos_, rev_), mip_) : 0.0f;
    if (left_ < fade_) v *= left_ / fade_;
    // A loop wrap or the end of the file is a seam: slew its step out.
    if (seam_) b.seam_dc.jump(b.last, v, fade_);
    b.last = v;
    v = b.seam_dc(v);
    if (old_left_ > 0.0f) v += b.read(file_pos(old_pos_, old_rev_), mip_) * (old_left_ / fade_);
    return v;
  }
  // Where in the file a head stands: a reversed head counts its frames from
  // the end of the slice, so everything else treats both directions alike.
  double file_pos(double pos, bool rev) const { return rev ? lo_ + end_ - 1.0 - pos : pos; }
  // Mip levels: level k is the file low-passed and decimated k times by
  // two, so reading it at step / 2^k keeps partials below Nyquist. Built
  // once at load (init may allocate); level 0 is the file itself. Each level
  // carries two guard frames at each end for the 4-point read: the
  // other end's frames when looping, else the edge frame repeated.
  static void guard(std::vector<float>& v, bool loop) {
    const size_t n = v.size();
    const float pre1 = loop ? v[n - 1] : v[0], pre2 = loop ? v[n > 1 ? n - 2 : 0] : v[0];
    const float post1 = loop ? v[0] : v[n - 1], post2 = loop ? v[n > 1 ? 1 : 0] : v[n - 1];
    v.insert(v.begin(), {pre2, pre1});
    v.push_back(post1);
    v.push_back(post2);
  }
  std::vector<std::vector<float>> build_mips(std::vector<float> file) const {
    // Half-band low-pass: 63-tap Blackman-windowed sinc, cutoff 0.21 of the
    // level's rate, so the stopband begins near the decimated Nyquist.
    constexpr int kTaps = 63, kHalf = kTaps / 2;
    constexpr double kCut = 0.21, kPi = 3.14159265358979323846;
    double h[kTaps], sum = 0.0;
    for (int i = 0; i < kTaps; ++i) {
      const double t = i - kHalf;
      const double sinc = t == 0 ? 2.0 * kCut : std::sin(2.0 * kPi * kCut * t) / (kPi * t);
      const double w = 0.42 - 0.5 * std::cos(2.0 * kPi * i / (kTaps - 1)) +
                       0.08 * std::cos(4.0 * kPi * i / (kTaps - 1));
      sum += h[i] = sinc * w;
    }
    std::vector<std::vector<float>> mips;
    std::vector<float> src = std::move(file);
    for (int k = 0;; ++k) {
      const auto n = static_cast<std::ptrdiff_t>(src.size());
      std::vector<float> next;
      if (k + 1 < kMaxMips && n > 2 * kTaps) {
        next.resize(static_cast<size_t>((n + 1) / 2));
        for (std::ptrdiff_t j = 0; j < static_cast<std::ptrdiff_t>(next.size()); ++j) {
          double acc = 0.0;
          for (int i = 0; i < kTaps; ++i) {
            std::ptrdiff_t at = 2 * j + i - kHalf;  // wrap when looping, else hold
            at = loop_ ? ((at % n) + n) % n : std::clamp<std::ptrdiff_t>(at, 0, n - 1);
            acc += h[i] * static_cast<double>(src[static_cast<size_t>(at)]);
          }
          next[static_cast<size_t>(j)] = static_cast<float>(acc / sum);
        }
      }
      guard(src, loop_);
      mips.push_back(std::move(src));
      if (next.empty()) return mips;
      src = std::move(next);
    }
  }
  // Which levels a step reads: up to unity, level 0 alone (the file
  // itself); above, an octave's crossfade from level k (step/2^k in [1, 2))
  // toward k + 1 as that step nears 2, so no level switch is audible.
  Mip pick(double step) const {
    const auto& mips = bus_[0].mips;
    if (!(step > 1.0) || mips.size() < 2) return {};
    const double oct = std::log2(step);
    const int top = static_cast<int>(mips.size()) - 1;
    const int k = std::min(static_cast<int>(oct), top);
    return {k, k < top ? static_cast<float>(oct - k) : 0.0f};
  }

  float engine_rate_ = 48000.0f;
  float file_rate_ = 48000.0f;
  bool loop_ = false;
  bool gate_ = false;  // sounds only while trig is high
  Bus bus_[2];         // mono sum; half the stereo difference, if any
  size_t len_ = 0;
  double slices_ = 1.0;
  InputKey<1> pitch_key_;  // pitch -> step_ (file frames per sample), mip_
  double step_ = 0.0;
  Mip mip_;
  double pos_ = 0.0, lo_ = 0.0, end_ = 0.0;  // the head, and its slice's bounds
  bool playing_ = false;
  bool unread_ = false;  // playing since load, `start` not yet read
  RisingEdge trig_edge_;
  float fade_ = 0.0f;      // kFade in samples
  double old_pos_ = 0.0;   // fade head: the retriggered voice dying out
  float old_left_ = 0.0f;  // fade-head samples left
  float left_ = 0.0f;      // main head's: fade_ until its gate falls
  bool rev_ = false, old_rev_ = false;  // heads that play backwards
  bool seam_ = false;      // the main head wrapped or stopped last sample
};

std::unique_ptr<Module> make() { return std::make_unique<Sampler>(); }

}  // namespace

const ModuleInfo sampler_info{"sampler", kIns, kCfg, kOuts, &make, false, false, &validate};

}  // namespace ms::dsp

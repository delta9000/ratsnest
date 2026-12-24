#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>
#include "dsp/input_key.h"
#include "dsp/mastering.h"
#include "dsp/modules.h"
#include "dsp/spatial.h"

// The final mix as a place: sixteen sources around the listener in one room,
// heard on headphones (`l`, `r`) and, when `speakers` lays some out, through
// them (`ch1`..). The room is an image-source model of its six walls (Allen
// and Berkley 1979) and a feedback delay network, each wall and each part of
// the tail heard from its own direction. See docs/attribution.md.

namespace ms::dsp {
namespace {

constexpr int kSlots = 16, kWalls = 6, kLines = 8;
constexpr InputInfo kIns[] = {
    {"in1", 0.f}, {"in2", 0.f}, {"in3", 0.f}, {"in4", 0.f}, {"in5", 0.f}, {"in6", 0.f}, {"in7", 0.f}, {"in8", 0.f},
    {"in9", 0.f}, {"in10", 0.f}, {"in11", 0.f}, {"in12", 0.f}, {"in13", 0.f}, {"in14", 0.f}, {"in15", 0.f}, {"in16", 0.f},
    {"az1", 0.f}, {"az2", 0.f}, {"az3", 0.f}, {"az4", 0.f}, {"az5", 0.f}, {"az6", 0.f}, {"az7", 0.f}, {"az8", 0.f},
    {"az9", 0.f}, {"az10", 0.f}, {"az11", 0.f}, {"az12", 0.f}, {"az13", 0.f}, {"az14", 0.f}, {"az15", 0.f}, {"az16", 0.f},
    {"el1", 0.f}, {"el2", 0.f}, {"el3", 0.f}, {"el4", 0.f}, {"el5", 0.f}, {"el6", 0.f}, {"el7", 0.f}, {"el8", 0.f},
    {"el9", 0.f}, {"el10", 0.f}, {"el11", 0.f}, {"el12", 0.f}, {"el13", 0.f}, {"el14", 0.f}, {"el15", 0.f}, {"el16", 0.f},
    {"dist1", 1.f}, {"dist2", 1.f}, {"dist3", 1.f}, {"dist4", 1.f}, {"dist5", 1.f}, {"dist6", 1.f}, {"dist7", 1.f}, {"dist8", 1.f},
    {"dist9", 1.f}, {"dist10", 1.f}, {"dist11", 1.f}, {"dist12", 1.f}, {"dist13", 1.f}, {"dist14", 1.f}, {"dist15", 1.f}, {"dist16", 1.f},
    {"lvl1", 1.f}, {"lvl2", 1.f}, {"lvl3", 1.f}, {"lvl4", 1.f}, {"lvl5", 1.f}, {"lvl6", 1.f}, {"lvl7", 1.f}, {"lvl8", 1.f},
    {"lvl9", 1.f}, {"lvl10", 1.f}, {"lvl11", 1.f}, {"lvl12", 1.f}, {"lvl13", 1.f}, {"lvl14", 1.f}, {"lvl15", 1.f}, {"lvl16", 1.f},
    {"in_l", 0.f}, {"in_r", 0.f}, {"room_in", 0.f},
    {"level", 1.f}, {"width", 1.f}, {"depth", 1.f}, {"turn", 0.f},
    {"room", 0.3f}, in_secs("decay", 0.4f), {"damp", 0.4f}};
enum Input { kIn = 0, kAz = 16, kEl = 32, kDist = 48, kLvl = 64, kBedL = 80, kBedR, kRoomIn,
             kLevel, kWidth, kDepth, kTurn, kRoom, kDecay, kDamp };
constexpr const char* kSwitch[] = {"off", "on", nullptr};
constexpr ConfigInfo kCfg[] = {
    {"size", nullptr, ConfigKind::Numbers}, {"speakers", nullptr, ConfigKind::Numbers},
    {"heights", nullptr, ConfigKind::Numbers}, {"distances", nullptr, ConfigKind::Numbers},
    {"doppler", kSwitch}, {"rolloff", nullptr}, {"approach", nullptr},
    {"file", nullptr, ConfigKind::Text}, {"head", nullptr}};
constexpr OutputInfo kOuts[] = {
    {"l"}, {"r"},
    {"ch1"}, {"ch2"}, {"ch3"}, {"ch4"}, {"ch5"}, {"ch6"}, {"ch7"}, {"ch8"},
    {"ch9"}, {"ch10"}, {"ch11"}, {"ch12"}, {"ch13"}, {"ch14"}, {"ch15"}, {"ch16"}};

std::string validate(const Config& cfg) {
  const auto &size = cfg_arr(cfg, "size"), &speakers = cfg_arr(cfg, "speakers"), &distances = cfg_arr(cfg, "distances");
  const auto outside = [](const std::vector<double>& v, double lo, double hi) {
    return std::any_of(v.begin(), v.end(), [&](double x) { return !(x >= lo && x <= hi); });
  };
  if (!size.empty() && (size.size() != 3 || outside(size, 1.5, 60.0))) return "size takes [width, depth, height] in metres, 1.5..60 each";
  if (speakers.size() > Speakers::kMax) return "speakers takes at most 16 azimuths";
  if (std::max(cfg_arr(cfg, "heights").size(), distances.size()) > speakers.size()) return "heights and distances go with speakers, one each at most";
  return outside(distances, 0.1, 50.0) ? "distances are in metres, 0.1..50" : "";
}

// How the stage as a whole bends one source's place: `width` scales how far to
// the side it is, keeping front in front and back behind; `turn` rotates.
Pose on_stage(const float* in, int slot) {
  float az = std::remainder(sanitize(in[kAz + slot]), 360.0f);
  const float width = sanitize_clamp(in[kWidth], 0.0f, 4.0f, 1.0f);
  const bool behind = std::abs(az) > 90.0f;
  if (behind) az = std::copysign(180.0f, az) - az;
  az = std::clamp(az * width, -90.0f, 90.0f);
  if (behind) az = std::copysign(180.0f, az) - az;
  return make_pose(az + sanitize(in[kTurn]), in[kEl + slot],
                   sanitize(in[kDist + slot], 1.0f) * sanitize_clamp(in[kDepth], 0.0f, 100.0f, 1.0f));
}

// A box around the listener. Every source's first echo off each wall arrives
// from that wall, and the tail arrives from all six.
class Room {
 public:
  static constexpr std::array<Vec, kWalls> kNormals{{{-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
  struct Echo { float late, gain; };  // seconds from Room, samples in a Slot
  using Echoes = std::array<Echo, kWalls>;

  void init(double rate, const std::vector<double>& size, const Head& head, const Speakers& speakers) {
    rate_ = static_cast<float>(rate);
    const auto m = [&](std::size_t i, float def) { return size.empty() ? def : static_cast<float>(size[i]); };
    const float w = m(0, 6.0f), d = m(1, 8.0f), h = m(2, 3.0f), ears = std::min(1.5f, 0.5f * h);
    wall_ = {w / 2, w / 2, d / 2, d / 2, h - ears, ears};
    volume_ = w * d * h;
    surface_ = 2.0f * (w * d + w * h + d * h);
    // The tail's delays spread around the mean time between walls (4V/S).
    constexpr float kSpread[kLines] = {0.61f, 0.73f, 0.83f, 0.97f, 1.09f, 1.27f, 1.43f, 1.61f};
    for (std::size_t i = 0; i < kLines; ++i)
      lines_[i].assign(static_cast<std::size_t>(std::max(8.0f, 4.0f * volume_ / surface_ / kSoundSpeed * kSpread[i] * rate_)) | 1u, 0.0f);
    constexpr float kDiffuse[2] = {0.0047f, 0.0031f};
    for (std::size_t i = 0; i < 2; ++i) diffusers_[i].assign(static_cast<std::size_t>(kDiffuse[i] * rate_) | 1u, 0.0f);
    taps_ = head.taps();
    const int longest = static_cast<int>(0.0015f * rate_);
    for (std::size_t k = 0; k < kWalls; ++k) {
      Wall& b = walls_[k];
      b.past.init(taps_ + longest);
      for (int e = 0; e < 2; ++e) {
        const Pose p{kNormals[k], wall_[k]};
        const auto i = static_cast<std::size_t>(e);
        b.filter[i].assign(static_cast<std::size_t>(taps_), 0.0f);
        head.filter(e, p, 1.0f, b.filter[i].data());
        b.lead[i] = longest - std::min(longest, static_cast<int>(std::lround(head.lag(e, p) * rate_)));
      }
      b.central = b.filter[0] == b.filter[1] && b.lead[0] == b.lead[1];
      b.channels = speakers.pan(kNormals[k]);
    }
    speakers_ = speakers.count();
  }

  // Sabine and Eyring: how much a wall reflects, and how loud the tail is
  // beside the direct sound at 1 m, for the decay to take `decay` seconds.
  // True when the walls' share changed.
  bool tune(float decay, float damp) {
    if (!key_.changed({decay, damp})) return false;
    const float rt = sanitize_clamp(decay, 0.05f, 20.0f, 0.4f);
    reflect_ = std::exp(-0.5f * 0.161f * volume_ / (surface_ * rt));
    float kept = 0.0f, early = 0.0f;
    for (std::size_t i = 0; i < kLines; ++i) {
      loss_[i] = std::pow(10.0f, -3.0f * static_cast<float>(lines_[i].size()) / (rt * rate_));
      kept += loss_[i] * loss_[i] / kLines;
    }
    for (const float w : wall_) early += reflect_ * reflect_ / (4.0f * w * w);
    const float whole = rt / (0.00325f * volume_);  // 1 / critical distance squared
    late_ = std::sqrt(std::max(0.25f * whole, whole - early) * (1.0f - kept));
    const float corner = std::min(20000.0f * std::pow(0.05f, sanitize_clamp(damp, 0.0f, 1.0f, 0.4f)), 0.45f * rate_);
    soften_ = 1.0f - std::exp(-2.0f * std::numbers::pi_v<float> * corner / rate_);
    return true;
  }

  // The six mirror images of a source: how much later and louder each is than
  // the source itself at 1 m. A source past a wall stands just inside it.
  Echoes echoes(const Pose& p) const {
    const auto inside = [&](float v, std::size_t up, std::size_t down) { return std::clamp(v, -0.9f * wall_[down], 0.9f * wall_[up]); };
    const Vec at{inside(p.dir.x * p.dist, 1, 0), inside(p.dir.y * p.dist, 2, 3), inside(p.dir.z * p.dist, 4, 5)};
    const float direct = at.length();
    Echoes out;
    for (std::size_t k = 0; k < kWalls; ++k) {
      const float beyond = 2.0f * (wall_[k] - at.dot(kNormals[k]));
      const Vec &n = kNormals[k], image{at.x + beyond * n.x, at.y + beyond * n.y, at.z + beyond * n.z};
      const float path = image.length();
      out[k] = {std::max(0.0f, path - direct) / kSoundSpeed, reflect_ / path};
    }
    return out;
  }
  double longest_echo() const { return 2.0 * static_cast<double>(*std::max_element(wall_.begin(), wall_.end())) / static_cast<double>(kSoundSpeed) + 0.01; }

  // `early`: the echoes now arriving at each wall. `in`: what feeds the tail.
  void process(std::array<float, kWalls> early, float in, float& l, float& r, Speakers::Gains& ch) {
    const bool fed = in != 0.0f || std::any_of(early.begin(), early.end(), [](float v) { return v != 0.0f; });
    if (fed) quiet_ = 0;
    if (quiet_ > static_cast<int>(rate_)) return;  // a second under -140 dB
    float peak = 0.0f;
    tail(in * late_, early);
    for (std::size_t k = 0; k < kWalls; ++k) {
      Wall& b = walls_[k];
      b.dark = flush_denormal(b.dark + soften_ * (early[k] - b.dark));
      peak = std::max(peak, std::abs(b.dark));
      b.past.push(b.dark);
      const float left = fir(b.past.window() + b.lead[0], b.filter[0].data(), taps_);
      l += left;
      r += b.central ? left : fir(b.past.window() + b.lead[1], b.filter[1].data(), taps_);
      for (int c = 0; c < speakers_; ++c) ch[static_cast<std::size_t>(c)] += b.dark * b.channels[static_cast<std::size_t>(c)];
    }
    quiet_ = peak > 1e-7f ? 0 : quiet_ + 1;
  }

  void copy_from(const Room& o) {
    const auto carry = [](std::vector<float>& to, const std::vector<float>& from) {
      if (to.size() == from.size()) std::copy(from.begin(), from.end(), to.begin());
      return to.size() == from.size();
    };
    for (std::size_t i = 0; i < kLines; ++i)
      if (carry(lines_[i], o.lines_[i])) at_[i] = o.at_[i], held_[i] = o.held_[i];
    for (std::size_t i = 0; i < 2; ++i)
      if (carry(diffusers_[i], o.diffusers_[i])) diffuse_at_[i] = o.diffuse_at_[i];
    for (std::size_t k = 0; k < kWalls; ++k) walls_[k].past.copy_from(o.walls_[k].past), walls_[k].dark = o.walls_[k].dark;
    quiet_ = 0;
  }

 private:
  struct Wall {
    History past;
    std::array<std::vector<float>, 2> filter;  // per ear
    std::array<int, 2> lead{};                 // where in the window each ear listens
    bool central = false;                      // both ears hear the same
    Speakers::Gains channels{};
    float dark = 0.0f;
  };
  // Two allpass diffusers into eight lines, mixed by a Householder matrix.
  void tail(float x, std::array<float, kWalls>& walls) {
    for (std::size_t i = 0; i < 2; ++i) {
      float& cell = diffusers_[i][diffuse_at_[i]];
      if (++diffuse_at_[i] == diffusers_[i].size()) diffuse_at_[i] = 0;
      const float z = cell;
      cell = flush_denormal(x + 0.6f * z);
      x = z - 0.6f * cell;
    }
    float y[kLines], sum = 0.0f;
    for (std::size_t i = 0; i < kLines; ++i) {
      y[i] = lines_[i][at_[i]];
      walls[i % kWalls] += y[i];
      held_[i] = flush_denormal(held_[i] + soften_ * (y[i] - held_[i]));
      sum += y[i] = loss_[i] * held_[i];
    }
    constexpr float kSpread = 0.35355339f;  // 1 / sqrt(8)
    for (std::size_t i = 0; i < kLines; ++i) {
      lines_[i][at_[i]] = y[i] - 2.0f / kLines * sum + (i & 2 ? -x : x) * kSpread;
      if (++at_[i] == lines_[i].size()) at_[i] = 0;
    }
  }

  float rate_ = 48000.0f, volume_ = 0.0f, surface_ = 0.0f;
  float reflect_ = 0.0f, late_ = 0.0f, soften_ = 1.0f;
  std::array<float, kWalls> wall_{};  // metres: left, right, front, back, ceiling, floor
  std::array<Wall, kWalls> walls_;
  std::array<std::vector<float>, kLines> lines_;
  std::array<std::vector<float>, 2> diffusers_;
  std::array<std::size_t, kLines> at_{};
  std::array<std::size_t, 2> diffuse_at_{};
  std::array<float, kLines> loss_{}, held_{};
  InputKey<2> key_;
  int taps_ = 0, speakers_ = 0, quiet_ = 0;
};

class Stage final : public Module {
 public:
  void init(double rate, const Config& cfg) override {
    rate_ = static_cast<float>(rate);
    block_ = spatial_block(rate);
    doppler_ = cfg_enum(cfg, "doppler", kSwitch) == 1;
    law_ = distance_law(cfg);
    head_.init(rate, cfg_str(cfg, "file", ""), static_cast<float>(cfg_num(cfg, "head", 0.0)));
    speakers_.init(cfg_arr(cfg, "speakers"), cfg_arr(cfg, "heights"));
    bed_[0] = speakers_.pan(direction(-30.0f, 0.0f));
    bed_[1] = speakers_.pan(direction(30.0f, 0.0f));
    room_.init(rate, cfg_arr(cfg, "size"), head_, speakers_);
    for (Slot& s : slots_) {
      s.ears.init(head_, rate);
      s.line.init(room_.longest_echo() + (doppler_ ? static_cast<double>(kFarthest / kSoundSpeed) : 0.0), rate);
      s.idle = static_cast<int>(s.line.size());
    }
    line_up(cfg_arr(cfg, "distances"));
  }

  void process(const float* in, float* out) override {
    if (tick_ == 0) begin_block(in);
    const float t = static_cast<float>(++tick_) / static_cast<float>(block_);
    if (tick_ == block_) tick_ = 0;

    float l = 0.0f, r = 0.0f, to_room = 0.0f;
    std::array<float, kWalls> early{};
    Speakers::Gains ch{};
    for (int i = 0; i < kSlots; ++i) {
      Slot& s = slots_[static_cast<std::size_t>(i)];
      const float x = sanitize(in[kIn + i] * sanitize_clamp(in[kLvl + i], 0.0f, 8.0f));
      if (x != 0.0f) {
        if (asleep(s)) wake(s, in, i);
        s.idle = 0;
      } else if (asleep(s)) {
        continue;
      } else {
        ++s.idle;
      }
      s.line.write(x);
      s.ears.process(s.line, t, l, r);
      to_room += x * (s.from.room + (s.to.room - s.from.room) * t);
      reflect(s, t, early);
      play(s, t, ch);
    }
    const float wet = sanitize_clamp(in[kRoom], 0.0f, 8.0f);
    for (float& e : early) e *= wet;
    room_.process(early, (to_room + sanitize(in[kRoomIn])) * wet, l, r, ch);

    const float bed[2] = {sanitize(in[kBedL]), sanitize(in[kBedR])}, level = sanitize_clamp(in[kLevel], 0.0f, 8.0f);
    out[0] = (l + bed[0]) * level;
    out[1] = (r + bed[1]) * level;
    std::fill(out + 2, out + 2 + Speakers::kMax, 0.0f);
    for (std::size_t c = 0; c < static_cast<std::size_t>(speakers_.count()); ++c)
      out[2 + c] = trim(c, (ch[c] + bed[0] * bed_[0][c] + bed[1] * bed_[1][c]) * level);
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Stage&>(other);
    for (std::size_t i = 0; i < kSlots; ++i) {
      Slot& s = slots_[i];
      if (s.line.size() != o.slots_[i].line.size()) continue;
      s.line.copy_from(o.slots_[i].line);
      s.ears.copy_from(o.slots_[i].ears);
      s.from = s.to = o.slots_[i].to;
      s.idle = o.slots_[i].idle;
    }
    room_.copy_from(o.room_);
  }

 private:
  // Everything a source's place decides but the two ears' filters.
  struct Place {
    float late = 0.0f;  // samples behind, with doppler
    float room = 0.0f;
    Room::Echoes echoes{};
    Speakers::Gains channels{};
  };
  struct Slot {
    SincLine line;
    Binaural ears;
    Place from, to;
    InputKey<6> key;
    int idle = 0;  // samples since the input was last heard
  };
  struct Trim { std::vector<float> line; std::size_t at = 0; float gain = 1.0f; };

  static bool asleep(const Slot& s) { return s.idle >= static_cast<int>(s.line.size()); }

  void begin_block(const float* in) {
    const bool walls = room_.tune(in[kDecay], in[kDamp]);
    for (int i = 0; i < kSlots; ++i) {
      Slot& s = slots_[static_cast<std::size_t>(i)];
      if (asleep(s)) continue;
      s.from = s.to;
      if (moved(s, in, i) || walls) aim(s, on_stage(in, i));
      else s.ears.settle();
    }
  }
  static bool moved(Slot& s, const float* in, int i) {
    return s.key.changed({in[kAz + i], in[kEl + i], in[kDist + i], in[kWidth], in[kDepth], in[kTurn]});
  }
  void aim(Slot& s, const Pose& p) {
    const auto g = law_.at(p.dist, head_.near_rise(p));
    const float late = doppler_ ? p.dist / kSoundSpeed : 0.0f;
    s.ears.aim(head_, p, g.direct, late);
    s.to.late = late * rate_;
    s.to.room = g.room;
    s.to.echoes = room_.echoes(p);
    for (Room::Echo& e : s.to.echoes) e = {(e.late + late) * rate_, e.gain * g.room};
    if (speakers_.count() == 0) return;
    // No ears close by to grow louder at: the level alone follows distance.
    const float direct = law_.at(p.dist, 1.0f).direct;
    s.to.channels = speakers_.pan(p.dir);
    for (float& c : s.to.channels) c *= direct;
  }
  // A silent source that sounds again is already where it should be.
  void wake(Slot& s, const float* in, int i) {
    moved(s, in, i);
    s.ears.forget();
    aim(s, on_stage(in, i));
    s.from = s.to;
  }

  static void reflect(const Slot& s, float t, std::array<float, kWalls>& early) {
    for (std::size_t k = 0; k < kWalls; ++k) {
      const Room::Echo &a = s.from.echoes[k], &b = s.to.echoes[k];
      early[k] += s.line.read_linear(a.late + (b.late - a.late) * t) * (a.gain + (b.gain - a.gain) * t);
    }
  }
  void play(const Slot& s, float t, Speakers::Gains& ch) const {
    if (speakers_.count() == 0) return;
    const float x = s.line.read_linear(s.from.late + (s.to.late - s.from.late) * t);
    for (std::size_t c = 0; c < ch.size(); ++c)
      ch[c] += x * (s.from.channels[c] + (s.to.channels[c] - s.from.channels[c]) * t);
  }

  // Speakers at unequal distances: the near ones wait for, and are turned
  // down to, the farthest.
  void line_up(const std::vector<double>& metres) {
    const double far = std::accumulate(metres.begin(), metres.end(), 0.0, [](double a, double b) { return std::max(a, b); });
    trims_.assign(static_cast<std::size_t>(speakers_.count()), {});
    for (std::size_t c = 0; c < trims_.size() && c < metres.size(); ++c) {
      trims_[c].gain = static_cast<float>(metres[c] / far);
      trims_[c].line.assign(static_cast<std::size_t>((far - metres[c]) / static_cast<double>(kSoundSpeed) * static_cast<double>(rate_)), 0.0f);
    }
  }
  float trim(std::size_t c, float x) {
    Trim& d = trims_[c];
    x *= d.gain;
    if (d.line.empty()) return x;
    std::swap(x, d.line[d.at]);
    if (++d.at == d.line.size()) d.at = 0;
    return x;
  }

  float rate_ = 48000.0f;
  Head head_;
  Speakers speakers_;
  Room room_;
  DistanceLaw law_;
  std::array<Slot, kSlots> slots_;
  std::array<Speakers::Gains, 2> bed_{};  // in_l and in_r, as speakers at -30 and 30
  std::vector<Trim> trims_;
  bool doppler_ = false;
  int block_ = 32, tick_ = 0;
};

std::unique_ptr<Module> make() { return std::make_unique<Stage>(); }
}  // namespace

const ModuleInfo stage_info{"stage", kIns, kCfg, kOuts, &make, false, false, &validate};
}  // namespace ms::dsp

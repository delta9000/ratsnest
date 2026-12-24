#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>
#include "dsp/module.h"
#include "dsp/util.h"

// Placing a sound around a listener, shared by `place` and `stage`: where a
// source is, what each ear hears of it, and how a set of loudspeakers can
// stand in for it. Everything allocates in init(); the rest is RT-safe.
// Sources and the model: docs/attribution.md, docs/explanation/spatial.md.

namespace ms::dsp {

inline constexpr float kSoundSpeed = 343.0f;  // m/s
inline constexpr float kNearest = 0.1f, kFarthest = 100.0f;  // metres a source may stand off

struct Vec {
  float x = 0.0f, y = 1.0f, z = 0.0f;  // right, front, up
  float dot(const Vec& o) const { return x * o.x + y * o.y + z * o.z; }
  float length() const { return std::sqrt(dot(*this)); }
  Vec operator*(float k) const { return {x * k, y * k, z * k}; }
};
// Azimuth 0 is ahead and 90 the right ear; elevation 90 is overhead. Degrees.
Vec direction(float az, float el);

// A source's place: its direction, its distance from the centre of the head
// in metres, and the gains that distance asks for.
struct Pose {
  Vec dir;
  float dist = 1.0f;
};
Pose make_pose(float az, float el, float dist);

// How loudness follows distance. Beyond 1 m the direct sound falls as
// dist^-rolloff. Inside 1 m the nearer ear would gain up to 30 dB; `approach`
// is the share of that rise kept, and the rest is taken off the source, room
// and all, so a close sound is close by its cues and not by its level.
struct DistanceLaw {
  float rolloff = 1.0f, approach = 0.0f;
  struct Gains { float direct, room; };
  // near_rise: the nearer ear's own gain over its gain at 1 m, past 1/dist.
  Gains at(float dist, float near_rise) const;
};
DistanceLaw distance_law(const Config& cfg);  // its `rolloff` and `approach`

// A delay line read between samples with a 16-tap windowed sinc, so a source
// keeps its treble wherever the ears are. Reads lag by kSincLag samples.
class SincLine {
 public:
  static constexpr int kTaps = 16, kSincLag = kTaps / 2;
  using Kernel = std::array<float, kTaps>;
  void init(double max_seconds, double rate);
  void write(float x) {
    pos_ = (pos_ + 1) & mask_;
    buf_[pos_] = x;
    if (pos_ < kTaps) buf_[pos_ + mask_ + 1] = x;  // so that every read is contiguous
  }
  float read(float delay, const Kernel& k) const;
  // Cheap read for reflections: linear between samples, same lag.
  float read_linear(float delay) const;
  static Kernel kernel(float delay);  // for the fraction of `delay`
  std::size_t size() const { return mask_ + 1; }
  void copy_from(const SincLine& o);

 private:
  std::vector<float> buf_{std::vector<float>(kTaps + 1)};
  std::size_t mask_ = 0, pos_ = 0;
};

// Newest-last window over the last `n` samples of a signal, for FIR filters.
class History {
 public:
  void init(int n) { n_ = static_cast<std::size_t>(n), at_ = 0, buf_.assign(2 * n_, 0.0f); }
  void push(float x) {
    buf_[at_] = buf_[at_ + n_] = x;
    at_ = at_ + 1 == n_ ? 0 : at_ + 1;
  }
  const float* window() const { return buf_.data() + at_; }
  void copy_from(const History& o);

 private:
  std::vector<float> buf_;
  std::size_t n_ = 0, at_ = 0;
};

// Sum of products; n is a multiple of 8.
float fir(const float* x, const float* h, int n);

// What a head does to sound: measured filters for the direction, a rigid
// sphere for the time between the ears and for sources closer than arm's
// length. `file` is a table from tools/hrtf.py, "" the built-in KEMAR head.
class Head {
 public:
  void init(double rate, const std::string& file, float radius_cm);
  int taps() const { return taps_; }  // a multiple of 8
  bool symmetrical() const { return ears_ == 1; }
  // Writes the filter from a source to ear `e` (0 left, 1 right), newest
  // sample last, times `gain`. No 1/dist: that is DistanceLaw's.
  void filter(int e, const Pose& p, float gain, float* h) const;
  // Seconds from the source to the ear, less those to the head's centre, plus
  // the head radius so that it is never negative.
  float lag(int e, const Pose& p) const;
  float near_rise(const Pose& p) const;  // for DistanceLaw::at

 private:
  struct Shelf { float low_db, high_db, fc; };
  Shelf near_field(int e, const Pose& p) const;

  std::vector<float> table_;  // [direction][ear][tap], tap 0 first
  int taps_ = 0, ears_ = 1;
  float rate_ = 48000.0f, radius_ = 0.0875f;
};

// One source to two ears. aim() sets where it goes; the filters crossfade and
// the delays glide there over the block that follows, so motion is smooth.
class Binaural {
 public:
  void init(const Head& head, double rate);
  // `late`: seconds the source is behind, on top of the ears' own lag.
  void aim(const Head& head, const Pose& p, float gain, float late);
  void settle() { moving_ = false; }  // a block began and nothing moved
  void forget() { aimed_ = false; }  // the next aim() jumps
  // One sample from the source's line, `t` of the way through the block.
  void process(const SincLine& line, float t, float& l, float& r);
  void copy_from(const Binaural& o);

 private:
  struct Ear {
    std::vector<float> from, to;
    float d_from = 0.0f, d_to = 0.0f, d_now = -1.0f;
    SincLine::Kernel kernel{};
    History past;
  };
  std::array<Ear, 2> ears_;
  float rate_ = 48000.0f;
  int taps_ = 0;
  bool moving_ = false, aimed_ = false;
};

// Loudspeakers anywhere around the listener (vector base amplitude panning,
// Pulkki 1997): a source plays from the two or three speakers around it. Gaps
// in the layout are bridged by imaginary speakers whose share goes to the
// real ones nearest them.
class Speakers {
 public:
  static constexpr int kMax = 16;
  using Gains = std::array<float, kMax>;
  void init(const std::vector<double>& az, const std::vector<double>& el);
  int count() const { return count_; }
  Gains pan(const Vec& dir) const;  // unit power

 private:
  void add(const Vec& v) { points_.push_back(v); }
  void bridge(const std::vector<double>& az);
  void share_imaginary();
  void find_faces();
  struct Face { std::array<int, 3> at; std::array<Vec, 3> inverse; };
  int count_ = 0;
  std::vector<Vec> points_;     // real speakers, then imaginary ones
  std::vector<Gains> shares_;   // an imaginary speaker's share to each real one
  std::vector<Face> faces_;
};

// Positions are taken up in steps of this many samples (0.67 ms).
inline int spatial_block(double rate) { return 32 * samples_per_48k(rate); }

}  // namespace ms::dsp

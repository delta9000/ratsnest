#include "dsp/spatial.h"
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <numbers>
#include "dsp/mastering.h"
#include "io/wav.h"

namespace ms::dsp {
namespace {

#include "dsp/hrtf_table.inc"

constexpr float kDeg = std::numbers::pi_v<float> / 180.0f;
constexpr double kPi = std::numbers::pi;

// The table's grid (tools/hrtf.py): elevation -40..90 and azimuth 0..350.
constexpr int kEls = 14, kAzs = 36, kDirs = kEls * kAzs;
constexpr float kStep = 10.0f, kLowest = -40.0f;
constexpr int kNearRhos = static_cast<int>(std::size(kNearRho)), kNearAngles = 13;
constexpr float kNearStep = 15.0f, kNearHead = 0.0875f;  // the head kNear was made for
static_assert(std::size(kHrirQ13) == static_cast<std::size_t>(kDirs * kTableTaps));
static_assert(std::size(kNear) == static_cast<std::size_t>(kNearAngles * kNearRhos));

float lerp(float a, float b, float t) { return a + (b - a) * t; }

double sinc(double x) { return std::abs(x) < 1e-9 ? 1.0 : std::sin(kPi * x) / (kPi * x); }
// Blackman-windowed sinc, `half` samples to a side.
double windowed_sinc(double x, double half) {
  if (std::abs(x) >= half) return 0.0;
  const double w = kPi * x / half;
  return sinc(x) * (0.42 + 0.5 * std::cos(w) + 0.08 * std::cos(2.0 * w));
}

// SincLine kernels at kPhases fractions of a sample, and one more to
// interpolate toward.
constexpr int kPhases = 128;
const std::vector<SincLine::Kernel>& kernels() {
  static const std::vector<SincLine::Kernel> table = [] {
    std::vector<SincLine::Kernel> t(kPhases + 1);
    for (int p = 0; p <= kPhases; ++p) {
      double sum = 0.0, v[SincLine::kTaps];
      for (int i = 0; i < SincLine::kTaps; ++i)  // oldest sample first
        sum += v[i] = windowed_sinc(i - SincLine::kSincLag + static_cast<double>(p) / kPhases, SincLine::kSincLag);
      for (std::size_t i = 0; i < t[0].size(); ++i) t[static_cast<std::size_t>(p)][i] = static_cast<float>(v[i] / sum);
    }
    return t;
  }();
  return table;
}

// The table's filters, at the engine's rate and `taps` long.
std::vector<float> resample(const std::vector<float>& in, int from, int taps, double rate) {
  constexpr int kLead = 8;  // room for the sinc before a filter's sharp onset
  const double ratio = 48000.0 / rate, cut = std::min(1.0, 1.0 / ratio);
  std::vector<float> out(in.size() / static_cast<std::size_t>(from) * static_cast<std::size_t>(taps));
  for (std::size_t f = 0; f * static_cast<std::size_t>(from) < in.size(); ++f)
    for (int i = 0; i < taps; ++i) {
      const double at = i * ratio - kLead;
      double acc = 0.0;
      for (int k = std::max(0, static_cast<int>(at) - 18); k < std::min(from, static_cast<int>(at) + 19); ++k)
        acc += static_cast<double>(in[f * static_cast<std::size_t>(from) + static_cast<std::size_t>(k)]) *
               windowed_sinc((at - k) * cut, 16.0 * cut);
      out[f * static_cast<std::size_t>(taps) + static_cast<std::size_t>(i)] = static_cast<float>(acc * cut * ratio);
    }
  return out;
}

// A table file's filters as [direction][ear][tap], or empty when it is not one.
std::vector<float> load_table(const std::string& file, int& ears, int& taps) {
  io::WavData w;
  if (file.empty() || !io::load_sample(file, w)) return {};
  taps = static_cast<int>(w.frames) / kDirs;
  ears = w.channels;
  if (w.sample_rate != 48000 || ears > 2 || taps < 8 || taps > 256 || taps % 8 != 0 ||
      static_cast<int>(w.frames) != taps * kDirs) {
    std::fprintf(stderr, "warning: '%s' is not a head table from tools/hrtf.py; using the built-in head\n", file.c_str());
    return {};
  }
  std::vector<float> t(w.samples.size());
  const auto ch = static_cast<std::size_t>(ears), n = static_cast<std::size_t>(taps);
  for (std::size_t i = 0; i < w.frames; ++i)
    for (std::size_t e = 0; e < ch; ++e) t[(i / n * ch + e) * n + i % n] = sanitize(w.samples[i * ch + e]);
  return t;
}

}  // namespace

Vec direction(float az, float el) {
  const float a = az * kDeg, e = el * kDeg;
  return {std::sin(a) * std::cos(e), std::cos(a) * std::cos(e), std::sin(e)};
}

Pose make_pose(float az, float el, float dist) {
  return {direction(std::fmod(sanitize(az), 360.0f), sanitize_clamp(el, -90.0f, 90.0f)),
          sanitize_clamp(dist, kNearest, kFarthest, 1.0f)};
}

DistanceLaw distance_law(const Config& cfg) {
  const auto share = [&](const char* name, double def) {
    return sanitize_clamp(static_cast<float>(cfg_num(cfg, name, def)), 0.0f, 2.0f, static_cast<float>(def));
  };
  return {share("rolloff", 1.0), std::min(share("approach", 0.0), 1.0f)};
}

DistanceLaw::Gains DistanceLaw::at(float dist, float near_rise) const {
  if (dist >= 1.0f) return {std::pow(dist, -rolloff), std::pow(dist, 1.0f - rolloff)};
  const float held = std::pow(near_rise / dist, approach - 1.0f);
  return {held / dist, held};
}

// ---- SincLine, History, fir -------------------------------------------------

void SincLine::init(double max_seconds, double rate) {
  std::size_t size = 64;
  while (static_cast<double>(size) < max_seconds * rate + 2 * kTaps) size <<= 1;
  buf_.assign(size + kTaps, 0.0f);
  mask_ = size - 1;
  pos_ = 0;
  kernels();  // built here, not on the audio thread
}

SincLine::Kernel SincLine::kernel(float delay) {
  const float p = (delay - std::floor(delay)) * kPhases;
  const auto i = static_cast<std::size_t>(p);
  const float f = p - static_cast<float>(i);
  const Kernel &a = kernels()[i], &b = kernels()[std::min<std::size_t>(i + 1, kPhases)];
  Kernel k;
  for (std::size_t t = 0; t < k.size(); ++t) k[t] = lerp(a[t], b[t], f);
  return k;
}

float SincLine::read(float delay, const Kernel& k) const {
  const std::size_t from = (pos_ - static_cast<std::size_t>(delay) - (kTaps - 1)) & mask_;
  return fir(&buf_[from], k.data(), kTaps);
}

float SincLine::read_linear(float delay) const {
  const auto i = static_cast<std::size_t>(delay);
  const float f = delay - static_cast<float>(i);
  const std::size_t at = pos_ - i - (kSincLag - 1);
  return lerp(buf_[at & mask_], buf_[(at - 1) & mask_], f);
}

void SincLine::copy_from(const SincLine& o) {
  if (buf_.size() != o.buf_.size()) return;
  std::copy(o.buf_.begin(), o.buf_.end(), buf_.begin());
  pos_ = o.pos_;
}

void History::copy_from(const History& o) {
  if (buf_.size() != o.buf_.size()) return;
  std::copy(o.buf_.begin(), o.buf_.end(), buf_.begin());
  at_ = o.at_;
}

float fir(const float* x, const float* h, int n) {
  float acc[8] = {};
  for (int i = 0; i < n; i += 8)
    for (int k = 0; k < 8; ++k) acc[k] += x[i + k] * h[i + k];
  return (acc[0] + acc[4]) + (acc[1] + acc[5]) + (acc[2] + acc[6]) + (acc[3] + acc[7]);
}

// ---- Head -------------------------------------------------------------------

void Head::init(double rate, const std::string& file, float radius_cm) {
  rate_ = static_cast<float>(rate);
  int taps = kTableTaps;
  std::vector<float> t = load_table(file, ears_, taps);
  if (t.empty()) {
    ears_ = 1;
    taps = kTableTaps;
    t.resize(std::size(kHrirQ13));
    std::transform(std::begin(kHrirQ13), std::end(kHrirQ13), t.begin(), [](short q) { return static_cast<float>(q) / 8192.0f; });
  }
  taps_ = taps;
  if (rate != 48000.0) {
    taps_ = (static_cast<int>(std::ceil((taps + 8) * rate / 48000.0)) + 7) / 8 * 8;
    t = resample(t, taps, taps_, rate);
  }
  table_ = std::move(t);
  radius_ = radius_cm > 0.0f ? radius_cm * 0.01f : kKemarRadius;
}

Head::Shelf Head::near_field(int e, const Pose& p) const {
  const float ang = std::acos(std::clamp(e == 0 ? -p.dir.x : p.dir.x, -1.0f, 1.0f)) / kDeg / kNearStep;
  const int a = std::min(static_cast<int>(ang), kNearAngles - 2);
  const float rho = std::clamp(p.dist / radius_, kNearRho[0], kNearRho[kNearRhos - 1]);
  const auto over = std::upper_bound(std::begin(kNearRho), std::end(kNearRho) - 1, rho);
  const int r = static_cast<int>(over - std::begin(kNearRho)) - 1;
  const float fa = ang - static_cast<float>(a);
  const float fr = std::log(rho / kNearRho[r]) / std::log(kNearRho[r + 1] / kNearRho[r]);
  const auto at = [&](int k) {
    const auto v = [&](int da, int dr) { return kNear[(a + da) * kNearRhos + r + dr][k]; };
    return lerp(lerp(v(0, 0), v(0, 1), fr), lerp(v(1, 0), v(1, 1), fr), fa);
  };
  return {at(0), at(1), at(2)};
}

float Head::near_rise(const Pose& p) const {
  const int e = p.dir.x > 0.0f;
  return db_to_linear(near_field(e, p).low_db - near_field(e, {p.dir, 1.0f}).low_db);
}

void Head::filter(int e, const Pose& p, float gain, float* h) const {
  // Between the four measured directions around this one.
  const float el = std::clamp((std::asin(std::clamp(p.dir.z, -1.0f, 1.0f)) / kDeg - kLowest) / kStep, 0.0f, kEls - 1.0f);
  const float side = e == 1 && symmetrical() ? -p.dir.x : p.dir.x;
  float az = std::atan2(side, p.dir.y) / kDeg / kStep;
  if (az < 0.0f) az += kAzs;
  const int i = std::min(static_cast<int>(el), kEls - 2), j = static_cast<int>(az);
  const float fi = el - static_cast<float>(i), fj = az - static_cast<float>(j);
  const auto row = [&](int di, int dj) {
    const int dir = (i + di) * kAzs + (j + dj) % kAzs;
    return table_.data() + (dir * ears_ + (ears_ == 2 ? e : 0)) * taps_;
  };
  const float *a = row(0, 0), *b = row(0, 1), *c = row(1, 0), *d = row(1, 1);
  // The near field's first-order shelf is run along the filter itself.
  const Shelf s = near_field(e, p);
  const float fc = std::min(s.fc * kNearHead / radius_, 0.4f * rate_);
  const float k = std::tan(std::numbers::pi_v<float> * fc / rate_), norm = gain / (k + 1.0f);
  const float low = db_to_linear(s.low_db) * k, high = db_to_linear(s.high_db);
  const float b0 = (low + high) * norm, b1 = (low - high) * norm, a1 = (k - 1.0f) / (k + 1.0f);
  float z = 0.0f;
  for (int t = 0; t < taps_; ++t) {
    const float x = lerp(lerp(a[t], b[t], fj), lerp(c[t], d[t], fj), fi);
    const float y = b0 * x + z;
    z = b1 * x - a1 * y;
    h[taps_ - 1 - t] = y;
  }
}

float Head::lag(int e, const Pose& p) const {
  // Straight to an ear in sight, else to the edge of the head and round it.
  const float r = std::max(p.dist, 1.01f * radius_), a = radius_;
  const float c = std::clamp(e == 0 ? -p.dir.x : p.dir.x, -1.0f, 1.0f);
  const float ang = std::acos(c), edge = std::acos(a / r);
  const float path = ang < edge ? std::sqrt(r * r + a * a - 2.0f * r * a * c)
                                : std::sqrt(r * r - a * a) + a * (ang - edge);
  return std::max(0.0f, path - r + a) / kSoundSpeed;
}

// ---- Binaural ---------------------------------------------------------------

void Binaural::init(const Head& head, double rate) {
  rate_ = static_cast<float>(rate);
  taps_ = head.taps();
  for (Ear& e : ears_) {
    e = Ear{};
    e.from.assign(static_cast<std::size_t>(taps_), 0.0f);
    e.to = e.from;
    e.past.init(taps_);
  }
  moving_ = aimed_ = false;
}

void Binaural::aim(const Head& head, const Pose& p, float gain, float late) {
  for (int i = 0; i < 2; ++i) {
    Ear& e = ears_[static_cast<std::size_t>(i)];
    std::swap(e.from, e.to);
    e.d_from = e.d_to;
    head.filter(i, p, gain, e.to.data());
    e.d_to = (head.lag(i, p) + late) * rate_;
    if (!aimed_) std::copy(e.to.begin(), e.to.end(), e.from.begin()), e.d_from = e.d_to;
  }
  moving_ = aimed_ = true;
}

void Binaural::process(const SincLine& line, float t, float& l, float& r) {
  float out[2];
  for (std::size_t i = 0; i < 2; ++i) {
    Ear& e = ears_[i];
    const float d = moving_ ? lerp(e.d_from, e.d_to, t) : e.d_to;
    if (d != e.d_now) e.kernel = SincLine::kernel(e.d_now = d);
    e.past.push(line.read(d, e.kernel));
    out[i] = fir(e.past.window(), e.to.data(), taps_);
    if (moving_) out[i] = lerp(fir(e.past.window(), e.from.data(), taps_), out[i], t);
  }
  l += out[0];
  r += out[1];
}

void Binaural::copy_from(const Binaural& o) {
  if (taps_ != o.taps_) return;
  for (std::size_t i = 0; i < 2; ++i) {
    std::copy(o.ears_[i].to.begin(), o.ears_[i].to.end(), ears_[i].to.begin());
    ears_[i].d_to = o.ears_[i].d_to;
    ears_[i].past.copy_from(o.ears_[i].past);
  }
  aimed_ = o.aimed_;
}

// ---- Speakers ---------------------------------------------------------------

// Imaginary speakers overhead and underfoot, and through every gap in the
// ring too wide to pan across.
void Speakers::bridge(const std::vector<double>& az) {
  add({0.0f, 0.0f, 1.0f});
  add({0.0f, 0.0f, -1.0f});
  std::vector<double> ring;
  for (const double a : az) ring.push_back(a - 360.0 * std::floor(a / 360.0));
  std::sort(ring.begin(), ring.end());
  for (std::size_t i = 0; i < ring.size(); ++i) {
    const double gap = i + 1 < ring.size() ? ring[i + 1] - ring[i] : ring[0] + 360.0 - ring[i];
    const int parts = gap > 150.0 ? static_cast<int>(std::ceil(gap / 90.0)) : 1;
    for (int k = 1; k < parts; ++k) add(direction(static_cast<float>(ring[i] + gap * k / parts), 0.0f));
  }
}

void Speakers::init(const std::vector<double>& az, const std::vector<double>& el) {
  points_.clear(), shares_.clear(), faces_.clear();
  count_ = static_cast<int>(std::min<std::size_t>(az.size(), kMax));
  if (count_ == 0) return;
  const auto n = static_cast<std::size_t>(count_);
  for (std::size_t i = 0; i < n; ++i)
    add(direction(static_cast<float>(az[i]), i < el.size() ? static_cast<float>(el[i]) : 0.0f));
  bridge(az);
  share_imaginary();
  find_faces();
}

void Speakers::share_imaginary() {
  const auto n = static_cast<std::size_t>(count_);
  for (std::size_t v = n; v < points_.size(); ++v) {
    Gains g{};
    float total = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
      const float ang = std::acos(std::clamp(points_[v].dot(points_[i]), -1.0f, 1.0f)) + 0.02f;
      total += g[i] = 1.0f / (ang * ang * ang * ang);
    }
    for (std::size_t i = 0; i < n; ++i) g[i] = std::sqrt(g[i] / total);
    shares_.push_back(g);
  }
}

// The triangles between neighbours are the faces of the convex hull. Four
// speakers in one plane could be split two ways, so each is nudged a little.
void Speakers::find_faces() {
  std::vector<Vec> hull = points_;
  for (std::size_t i = 0; i < hull.size(); ++i) hull[i] = hull[i] * (1.0f + 1e-3f * static_cast<float>(i * 7 % 11));
  const auto minus = [](const Vec& a, const Vec& b) { return Vec{a.x - b.x, a.y - b.y, a.z - b.z}; };
  const auto cross = [](const Vec& a, const Vec& b) {
    return Vec{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
  };
  const auto is_face = [&](std::size_t a, std::size_t b, std::size_t c) {
    const Vec out = cross(minus(hull[b], hull[a]), minus(hull[c], hull[a]));
    const float level = out.dot(hull[a]);
    return std::none_of(hull.begin(), hull.end(), [&](const Vec& p) {
      return &p != &hull[a] && &p != &hull[b] && &p != &hull[c] && (out.dot(p) - level) * level > 0.0f;
    });
  };
  for (std::size_t a = 0; a < points_.size(); ++a)
    for (std::size_t b = a + 1; b < points_.size(); ++b)
      for (std::size_t c = b + 1; c < points_.size(); ++c) {
        const Vec &p = points_[a], &q = points_[b], &r = points_[c];
        const float det = p.dot(cross(q, r));
        if (std::abs(det) < 1e-4f || !is_face(a, b, c)) continue;
        faces_.push_back({{static_cast<int>(a), static_cast<int>(b), static_cast<int>(c)},
                          {cross(q, r) * (1.0f / det), cross(r, p) * (1.0f / det), cross(p, q) * (1.0f / det)}});
      }
}

Speakers::Gains Speakers::pan(const Vec& dir) const {
  // The face the direction passes through: every gain in it is positive.
  float best = -1e9f, g[3] = {};
  const Face* face = nullptr;
  for (const Face& f : faces_) {
    const float v[3] = {f.inverse[0].dot(dir), f.inverse[1].dot(dir), f.inverse[2].dot(dir)};
    const float least = std::min({v[0], v[1], v[2]});
    if (least > best) best = least, face = &f, std::copy_n(v, 3, g);
  }
  Gains out{};
  for (std::size_t k = 0; k < 3 && face; ++k) {
    const float v = std::max(g[k], 0.0f);
    const int p = face->at[k];
    if (p < count_) out[static_cast<std::size_t>(p)] += v;
    else for (std::size_t i = 0; i < out.size(); ++i) out[i] += v * shares_[static_cast<std::size_t>(p - count_)][i];
  }
  float power = 0.0f;
  for (const float v : out) power += v * v;
  const float norm = power > 0.0f ? 1.0f / std::sqrt(power) : 0.0f;
  for (float& v : out) v *= norm;
  return out;
}

}  // namespace ms::dsp

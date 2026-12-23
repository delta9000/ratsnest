#include "engine/song_time.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include "io/trk.h"

namespace ms::engine {
namespace {

constexpr double kIdle = 120.0, kLongest = 1800.0;  // seconds: when to give up

// `3:42.500`.
std::string clock_time(double seconds) {
  const long long ms = std::llround(seconds * 1000.0);
  char buf[40];
  std::snprintf(buf, sizeof buf, "%lld:%02lld.%03lld", ms / 60000, ms / 1000 % 60, ms % 1000);
  return buf;
}

// Stands in for one tracker and times its rows. It lets the tracker sleep while
// the inputs hold still: position moves on input edges alone, and so do the
// outputs, a sample later, unless a row has a delay or ratchet and something
// here reads them (`leaf` is false).
class Stopwatch final : public dsp::Module {
 public:
  Stopwatch(const graph::Node& n, double rate, bool leaf, size_t wraps)
      : inner_(n.info->create()), rate_(rate),
        song_(io::parse_trk(dsp::cfg_str(n.config, "text", "")).song),
        time_{n.name, dsp::cfg_str(n.config, "text", ""), song_.length(), song_.loop >= 0, -1.0, {},
              std::vector<double>(static_cast<size_t>(song_.length()), -1.0), ""} {
    inner_->init(rate, n.config);
    sleeps_ = leaf || std::all_of(song_.rows.begin(), song_.rows.end(),
                                  [](const io::TrkRow& r) { return r.delay + static_cast<float>(r.ratchet) == 1.0f; });
    wanted_ = time_.loops ? wraps : 1;
    for (size_t i = 0; i < port_.size(); ++i)
      port_[i] = static_cast<size_t>(n.info->output_index(std::array{"step", "row", "row_trig", "end"}[i]));
  }

  void process(const float* in, float* out) override {
    ++now_;
    awake_ = std::equal(last_.begin(), last_.end(), in) ? awake_ - 1 : 1;
    if (sleeps_ && awake_ < 0) return;
    std::copy_n(in, last_.size(), last_.begin());
    inner_->process(in, out);
    const bool end = out[port_[3]] > 0.5f;
    if (end && !end_) time_.ends.push_back(seconds());
    end_ = end;
    if (out[port_[2]] > 0.5f) row(static_cast<int>(out[port_[0]]), static_cast<size_t>(out[port_[1]]));
  }

  // Whether the song has been timed, or given up on.
  bool finished() {
    if (done()) return true;
    const double longest = kLongest * static_cast<double>(wanted_);
    if (now_ < rate_ * std::min(seen_ + kIdle, longest)) return false;
    time_.problem = (seen_ + kIdle < longest ? "no clock after " : "still playing at ") + clock_time(seen_);
    return true;
  }
  SongTime take() { return std::move(time_); }

 private:
  bool done() const { return time_.ends.size() >= wanted_; }
  double seconds() const { return (now_ - 1.0) / rate_; }
  void row(int step, size_t row) {
    seen_ = seconds();
    double& first = time_.row_start[static_cast<size_t>(song_.step_start[static_cast<size_t>(step)]) + row];
    if (first < 0.0) first = seen_;
    if (time_.loop_start < 0.0 && step >= song_.loop) time_.loop_start = seen_;
  }

  std::unique_ptr<dsp::Module> inner_;
  double rate_, now_ = 0.0, seen_ = 0.0;  // samples run, the last row's time
  bool sleeps_ = false, end_ = false;
  int awake_ = 0;  // samples left to run since an input moved
  size_t wanted_ = 1;
  std::array<size_t, 4> port_{};
  std::array<float, 3> last_{std::numeric_limits<float>::quiet_NaN()};  // clock, reset, start
  io::TrkSong song_;
  SongTime time_;
};

// `g` cut down to its trackers, under stopwatches, and every node their inputs
// hang on, in the same order so that feedback is late on the same cables.
std::unique_ptr<graph::Graph> clockwork(const graph::Graph& g, size_t wraps, std::vector<Stopwatch*>& watches) {
  const auto tracker = [&](int i) { return g.nodes[static_cast<size_t>(i)].info == dsp::find_module("tracker"); };
  std::vector<int> found;
  std::set<int> keep, read;
  for (int i = 0; i < static_cast<int>(g.nodes.size()); ++i)
    if (tracker(i)) keep.insert(i), found.push_back(i);
  for (size_t k = 0; k < found.size(); ++k)
    for (const graph::Cable& c : g.in_cables[static_cast<size_t>(found[k])]) {
      read.insert(c.src_mod);
      if (keep.insert(c.src_mod).second) found.push_back(c.src_mod);
    }

  auto cut = std::make_unique<graph::Graph>();
  cut->sample_rate = g.sample_rate;
  const auto add = [&](int i) {
    const graph::Node& n = g.nodes[static_cast<size_t>(i)];
    cut->nodes.push_back({n.name, n.info, n.input_base, n.config, n.info->create()});
    cut->nodes.back().instance->init(g.sample_rate, n.config);
  };
  const auto at = [&](int i) { return static_cast<int>(std::distance(keep.begin(), keep.find(i))); };
  for (int i : keep) {
    add(i);
    if (tracker(i)) {
      watches.push_back(new Stopwatch(cut->nodes.back(), g.sample_rate, !read.contains(i), wraps));
      cut->nodes.back().instance.reset(watches.back());
    }
    cut->in_cables.push_back(g.in_cables[static_cast<size_t>(i)]);
    for (graph::Cable& c : cut->in_cables.back()) c.src_mod = at(c.src_mod), c.dst_mod = at(c.dst_mod);
  }
  add(g.out_node);  // an Engine has one; nothing is cabled into it here
  cut->in_cables.emplace_back();
  cut->out_node = static_cast<int>(keep.size());
  return cut;
}

}  // namespace

std::vector<SongTime> measure_songs(const graph::Graph& g, size_t wraps, const Feed& feed) {
  std::vector<Stopwatch*> watches;
  Engine engine(clockwork(g, wraps, watches));
  std::array<float, 4096> l{}, r{};
  size_t at = 0;
  while (!std::all_of(watches.begin(), watches.end(), [](Stopwatch* w) { return w->finished(); })) {
    const size_t n = feed(engine, at, l.size());
    engine.process(l.data(), r.data(), n);
    at += n;
  }
  std::vector<SongTime> songs;
  for (Stopwatch* w : watches) songs.push_back(w->take());
  return songs;
}

std::string song_line(const SongTime& s) {
  std::string length = "no length (" + s.problem + ")";
  if (!s.ends.empty()) length = clock_time(s.ends[0]);
  if (!s.ends.empty() && s.loops) length = "loops " + clock_time(s.loop_start) + ".." + length;
  return s.name + ": " + length + ", " + std::to_string(s.rows) + " rows";
}

Span render_span(const std::vector<SongTime>& songs, bool loop, double rate) {
  Span span;
  const auto length = [&] { return span.end - span.start; };
  const auto timed = [&](const SongTime& s) { return s.ends.size() > size_t{loop}; };
  for (const SongTime& s : songs) {
    if (!timed(s)) continue;
    const Span own{loop ? s.ends[0] : 0.0, s.ends[size_t{loop}], {}};
    if (own.end - own.start > length()) span = own;
  }
  for (const SongTime& s : songs) {
    if (!timed(s)) {
      span.warnings.push_back("'" + s.name + (s.problem.empty() ? "' does not loop" : "' has no length: " + s.problem));
    } else if (loop) {
      // A pass is a whole number of samples, so each may be one off.
      const double pass = s.ends[1] - s.ends[0], slack = (length() / pass + 1.0) / rate;
      if (std::abs(std::remainder(length(), pass)) > slack || s.loop_start > span.start + slack)
        span.warnings.push_back("'" + s.name + "' (a loop of " + clock_time(pass) +
                                ") does not repeat with the longest loop (" + clock_time(length()) + ")");
    }
  }
  return span;
}

}  // namespace ms::engine

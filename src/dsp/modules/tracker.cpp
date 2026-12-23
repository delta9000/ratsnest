#include <algorithm>
#include <array>
#include <limits>
#include "dsp/modules.h"
#include "dsp/util.h"
#include "io/trk.h"

namespace ms::dsp {
namespace {
constexpr InputInfo kIns[] = {
    {"clock", 0.f, false}, {"reset", 0.f, false}, {"start", 0.f, false}};
// `file` is read by the loader (graph/trackfile.cpp), which embeds the song
// as `text`; init only parses text, so it does no I/O.
constexpr ConfigInfo kCfg[] = {{"file", nullptr, ConfigKind::Text},
                               {"text", nullptr, ConfigKind::Text},
                               {"seed", nullptr}};
// Banks like alloc/midi (`voct1..16`, ...), grouped per track: track t's
// columns are outputs kCols*t onward. Patches cable by name, so the order may grow.
#define MS_TRACK(n) {"voct" #n}, {"gate" #n}, {"vel" #n}, {"cva" #n}, {"cvb" #n}, {"cvd" #n}, \
    {"cve" #n}, {"cvf" #n}, {"cvg" #n}, {"cvh" #n}, {"slide" #n}
constexpr OutputInfo kOuts[] = {
    MS_TRACK(1),  MS_TRACK(2),  MS_TRACK(3),  MS_TRACK(4),
    MS_TRACK(5),  MS_TRACK(6),  MS_TRACK(7),  MS_TRACK(8),
    MS_TRACK(9),  MS_TRACK(10), MS_TRACK(11), MS_TRACK(12),
    MS_TRACK(13), MS_TRACK(14), MS_TRACK(15), MS_TRACK(16),
    {"step"}, {"pattern"}, {"row"}, {"step_trig"}, {"row_trig"}, {"end"}};
#undef MS_TRACK
constexpr int kCols = 11;
static_assert(std::size(kOuts) == io::kTrkTracks * kCols + 6);
constexpr int kSongOut = io::kTrkTracks * kCols;

constexpr int kNotDue = std::numeric_limits<int>::max();
// What one track still plays before the next edge, as indices into the
// song's hits: those of its row `row` (-1: none yet) from `i` up to `end`,
// then the early ones of row `next` from `j` up to `early`. `cell` is the
// hit that lands the row's own change (-1: it has none), `lead` the time of the first hit of a
// row begun too late to play it early: the early ones all move up by it.
struct Pending { int row = -1, next = -1, i = 0, end = 0, j = 0, early = 0, cell = -1, lead = 0; };

// Plays a .trk song: one row per rising clock edge, everything precomputed.
// Position is (order step, absolute song row); pos_ = -1 waits for the first
// edge after load or reset. Hits inside a row fall on fractions of a measured
// row length, so they follow tempo without a tempo input.
class Tracker final : public Module {
 public:
  void init(double, const Config& cfg) override {
    io::TrkParse p = io::parse_trk(cfg_str(cfg, "text", ""));
    if (p.ok()) song_ = std::move(p.song);
    seed_ = rng_ = cfg_seed(cfg);
    due_.fill(kNotDue);
  }
  void process(const float* in, float* out) override {
    const bool reset = reset_edge_(in[1]);
    const bool tick = clock_edge_(in[0]);
    measure(tick);
    if (song_.length() == 0) return std::fill(out, out + kSongOut + 6, 0.0f);
    if (reset) rewind(in[2]);
    bool step_trig = false, wrapped = false;
    const bool played = tick && !ended_ && advance(step_trig, wrapped);
    if (played) schedule();
    if (tick && ended_) settle();
    tracks(out);
    const int start = song_.step_start[static_cast<size_t>(step_)];
    out[kSongOut] = static_cast<float>(step_);
    out[kSongOut + 1] = static_cast<float>(song_.step_pattern[static_cast<size_t>(step_)]);
    out[kSongOut + 2] = static_cast<float>(pos_ < 0 ? 0 : pos_ - start);
    out[kSongOut + 3] = as_gate(step_trig);
    out[kSongOut + 4] = as_gate(played);
    out[kSongOut + 5] = as_gate(ended_ || wrapped);
  }
  // Keeps the order step and the row within it, clamped to this song, and
  // shows the edited row at once; what is still ahead in the row plays.
  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Tracker&>(other);
    clock_edge_ = o.clock_edge_;
    reset_edge_ = o.reset_edge_;
    gate_ = o.gate_;
    mute_ = o.mute_;
    ended_ = o.ended_;
    since_ = o.since_;
    last_ = o.last_;
    period_ = o.period_;
    if (seed_ == o.seed_) rng_ = o.rng_;
    const int steps = song_.steps();
    if (steps == 0) return;
    step_ = std::min(o.step_, steps - 1);
    pos_ = -1;
    if (o.pos_ < 0) return;
    const int row = o.step_ < steps ? o.pos_ - o.song_.step_start[static_cast<size_t>(o.step_)]
                                    : io::kTrkMaxRows;
    const int first = song_.step_start[static_cast<size_t>(step_)];
    pos_ = std::min(first + row, song_.step_start[static_cast<size_t>(step_) + 1] - 1);
    for (int t = 0; t < song_.tracks; ++t) resume(t, o.cur_[static_cast<size_t>(t)]);
  }

 private:
  const io::TrkRow& at(int row, int t) const {
    return song_.rows[static_cast<size_t>(row * song_.tracks + t)];
  }
  int time_of(const io::TrkHit& h, float row) const {
    const float span = static_cast<float>(period_);
    const int gap = std::max(1, static_cast<int>(span * h.rest / static_cast<float>(h.slots)));
    return static_cast<int>(span * (row + h.at)) + static_cast<int>(h.slot * static_cast<float>(gap));
  }
  const io::TrkHit& hit_of(int i) const { return song_.hits[static_cast<size_t>(i)]; }
  // Sets the sample of the row track `t`'s next hit falls on. Until a row has been
  // measured its own change lands on the edge, and the rest waits for the next.
  void arm(int t) {
    const int d = due_[static_cast<size_t>(t)] = due(pend_[static_cast<size_t>(t)]);
    soon_ = std::min(soon_, d);
  }
  int due(const Pending& p) const {
    const bool own = p.i < p.end;
    if (!own && p.j == p.early) return kNotDue;
    const io::TrkHit& h = hit_of(own ? p.i : p.j);
    if (period_ == 0) return own && (p.i <= p.cell || (p.cell < 0 && h.time() <= 0.0f)) ? 0 : kNotDue;
    const int w = time_of(h, own ? 0.0f : 1.0f);
    return own ? w - p.lead : w;
  }
  // A row's length is taken as the one two rows back: under a transport's
  // swing rows alternate long and short, so that is the row's own length,
  // and on a straight grid it is the period. 0 until three edges are seen.
  void measure(bool tick) {
    if (since_ < kNever) ++since_;
    if (!tick) return;
    period_ = last_;
    last_ = since_ < kNever ? since_ : 0;
    since_ = 0;
  }
  void rewind(float start) {
    step_ = round_clamp(start, 0, song_.steps() - 1, 0);
    pos_ = -1;
    ended_ = false;
    rng_ = seed_;
    pend_.fill({});
    mute_.fill(false);
    due_.fill(kNotDue);
  }
  // One clock edge. False when the song has just ended.
  bool advance(bool& step_trig, bool& wrapped) {
    const auto at = [&](int s) { return song_.step_start[static_cast<size_t>(s)]; };
    if (pos_ >= 0 && ++pos_ < at(step_ + 1)) return true;
    step_trig = true;
    if (pos_ < 0) return (pos_ = at(step_)), true;
    if (++step_ < song_.steps()) return true;
    if (song_.loop < 0) {
      ended_ = true;
      --step_;
      --pos_;
      return false;
    }
    step_ = song_.loop;
    pos_ = at(step_);
    wrapped = true;
    return true;
  }
  // Lands whatever the last row still owed, unheard, so the song ends on its
  // values and a row cut short leaves the state it should.
  void settle() {
    for (int t = 0; t < song_.tracks; ++t) {
      Pending& p = pend_[static_cast<size_t>(t)];
      while (p.i < p.end) land(t);
      arm(t);
    }
  }
  // Points track `t` at row pos_, from hit `from` on (-1: all of them).
  void begin(int t, int from) {
    const int next = pos_ + 1 < song_.length() ? pos_ + 1 : song_.loop < 0 ? -1 : song_.step_start[static_cast<size_t>(song_.loop)];
    const int first = song_.hit_at(pos_, t), end = song_.hit_at(pos_ + 1, t);
    Pending& p = pend_[static_cast<size_t>(t)];
    p = {pos_, next, from < 0 ? first : from, end};
    for (int i = first; i < end; ++i)
      if (hit_of(i).values) p.cell = i;
    if (p.i < end) p.lead = std::min(0, time_of(hit_of(p.i), 0.0f));
    if (next >= 0) {
      p.j = p.early = song_.hit_at(next, t);
      for (const int stop = song_.hit_at(next + 1, t); p.early < stop && hit_of(p.early).time() < 0.0f;) ++p.early;
    }
    arm(t);
  }
  bool strikes(const Pending& p) const { return p.cell >= 0 && hit_of(p.cell).note; }
  // A new row. One that does not follow the last (the first, or a loop's)
  // takes over the state the song has there, up to a note of its own.
  void schedule() {
    settle();
    for (int t = 0; t < song_.tracks; ++t) {
      Pending& p = pend_[static_cast<size_t>(t)];
      const int last = p.row;
      begin(t, last < 0 ? -1 : p.j);
      if (last + 1 == pos_ && last >= 0) continue;
      io::TrkRow& r = cur_[static_cast<size_t>(t)];
      if (last < 0 || !strikes(p)) {
        r = at(pos_, t);
        mute_[static_cast<size_t>(t)] = false;
      }
      if (last < 0 && strikes(p)) r.on = false;
    }
  }
  // Track `t` of an edited song, mid-row: hits already past count as played,
  // and `was` sounds on until the row's own note if that is still ahead.
  void resume(int t, const io::TrkRow& was) {
    Pending& p = pend_[static_cast<size_t>(t)];
    begin(t, -1);
    p.lead = 0;
    arm(t);
    cur_[static_cast<size_t>(t)] = at(pos_, t);
    for (; since_ >= due_[static_cast<size_t>(t)]; arm(t)) land(t);
    if (strikes(p) && p.i <= p.cell) cur_[static_cast<size_t>(t)] = was;
  }
  // Takes on track `t`'s next hit.
  const io::TrkHit& land(int t) {
    Pending& p = pend_[static_cast<size_t>(t)];
    const bool own = p.i < p.end;
    const io::TrkHit& h = hit_of(own ? p.i++ : p.j++);
    io::TrkRow& r = cur_[static_cast<size_t>(t)];
    const io::TrkRow was = r;
    if (h.values) r = at(own ? p.row : p.next, t);
    r.voct = h.note ? h.voct : was.voct;
    r.on = h.note ? h.on : was.on;
    r.slide = h.note ? h.slide : was.slide;
    return h;
  }
  // Plays track `t`'s due hits: true when one re-articulates the note. A
  // note rolls its chance; the hits that belong to it go with the roll.
  bool hit(int t) {
    bool art = false;
    for (; since_ >= due_[static_cast<size_t>(t)]; arm(t)) {
      const io::TrkHit& h = land(t);
      art |= h.art;
      if (h.chance >= 0.0f) mute_[static_cast<size_t>(t)] = unit_float(xorshift32(rng_)) >= h.chance;
    }
    soon_ = std::min(soon_, due_[static_cast<size_t>(t)]);
    return art;
  }
  // A re-articulated note drops its gate for one sample.
  void tracks(float* out) {
    const int first = song_.step_start[static_cast<size_t>(step_)];
    // Undeclared tracks are zeroed once: the engine keeps `out` between samples.
    if (!zeroed_) std::fill(out, out + kSongOut, 0.0f);
    zeroed_ = true;
    const bool any = since_ >= soon_;  // most samples have no hit on any track
    if (any) soon_ = kNotDue;
    for (int t = 0; t < song_.tracks; ++t) {
      float* o = out + t * kCols;
      const size_t i = static_cast<size_t>(t);
      if (pos_ < 0) cur_[i] = at(first, t);
      const bool art = any && hit(t);
      const io::TrkRow& r = cur_[i];
      bool& g = gate_[i];
      g = pos_ >= 0 && !ended_ && r.on && !mute_[i] && !(art && g);
      o[0] = r.voct;
      o[1] = as_gate(g);
      o[2] = r.vel;
      o[3] = r.cva;
      o[4] = r.cvb;
      o[5] = r.cvd;
      o[6] = r.cve;
      o[7] = r.cvf;
      o[8] = r.cvg;
      o[9] = r.cvh;
      o[10] = as_gate(r.slide);
    }
  }

  io::TrkSong song_;
  static constexpr int kNever = 1 << 30;
  int step_ = 0, pos_ = -1, since_ = kNever, last_ = 0, period_ = 0;
  bool ended_ = false, zeroed_ = false;
  std::uint32_t seed_ = 1, rng_ = 1;
  std::array<io::TrkRow, io::kTrkTracks> cur_{};
  std::array<Pending, io::kTrkTracks> pend_{};
  std::array<int, io::kTrkTracks> due_{};  // the sample of the row each next hits on
  int soon_ = kNotDue;  // no later than the first of due_
  std::array<bool, io::kTrkTracks> gate_{}, mute_{};
  RisingEdge clock_edge_, reset_edge_;
};
std::unique_ptr<Module> make() { return std::make_unique<Tracker>(); }
}  // namespace
const ModuleInfo tracker_info{"tracker", kIns, kCfg, kOuts, &make};
}  // namespace ms::dsp

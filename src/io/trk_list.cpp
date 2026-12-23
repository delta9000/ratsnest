#include "io/trk_list.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include "dsl/lexer.h"

namespace ms::io {
namespace {

// Bit f of a TrkCell is field f, in this order.
constexpr const char* kNames[] = {"note", "vel", "cva", "cvb", "cvd", "cve", "cvf", "cvg", "cvh"};
constexpr int kFieldCount = 9;

float field(const TrkRow& r, int f) {
  const float v[] = {r.voct, r.vel, r.cva, r.cvb, r.cvd, r.cve, r.cvf, r.cvg, r.cvh};
  return v[f];
}
bool bit(unsigned bits, int f) { return (bits >> f) & 1u; }

[[gnu::format(printf, 1, 2)]] std::string text(const char* fmt, ...) {
  char buf[256];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, args);
  va_end(args);
  return buf;
}

// A number as a song writes it: `.8`, `12`, `-.25`.
std::string number(float v) {
  const std::string s = text("%.5g", static_cast<double>(v));
  const size_t zero = s.starts_with("-");
  return s.compare(zero, 2, "0.") == 0 ? s.substr(0, zero) + s.substr(zero + 1) : s;
}

// `Eb3`, `A3+14c`; a number if no note name reaches it (they run C0..B9).
std::string pitch(float v, bool flat) {
  if (std::abs(v - 1.2f) > 5.0f) return number(v);
  const float semis = v * 12.0f;
  const long cents = std::lround((semis - std::round(semis)) * 100.0f);
  return dsl::note_name(static_cast<double>(v), flat) + (cents ? text("%+ldc", cents) : "");
}

// A note's suffix (`*3`, `@.5`, `?.5`), unless it has the value of none.
std::string suffix(const char* mark, float v, float none) { return v == none ? "" : mark + number(v); }

class Lister {
 public:
  Lister(const TrkParse& p, const std::vector<double>& times)
      : p_(p), times_(times), notes_(static_cast<size_t>(p.song.tracks)), ramps_(static_cast<size_t>(p.song.tracks)) {
    for (int t = 0; t < p_.song.tracks; ++t) measure(t);
  }

  std::string tracks() const {
    std::string out;
    for (int t = 0; t < p_.song.tracks; ++t) {
      const auto& notes = notes_[static_cast<size_t>(t)];
      out += text("%3d %-12s %5zu notes", t + 1, p_.track_names[static_cast<size_t>(t)].c_str(), notes.size());
      if (!notes.empty()) out += range(t, notes);
      out += "\n";
    }
    return out;
  }

  std::string notes() {
    std::string out;
    for (int row = 0; row < p_.song.length(); ++row)
      for (int t = 0; t < p_.song.tracks; ++t) out += line(row, t);
    return out;
  }

 private:
  size_t at(int row, int t) const { return static_cast<size_t>(row) * static_cast<size_t>(p_.song.tracks) + static_cast<size_t>(t); }
  const TrkRow& state(int row, int t) const { return p_.song.rows[at(row, t)]; }
  const TrkCell& cell(int row, int t) const { return p_.cells[at(row, t)]; }

  // A note as it is heard: the hit that starts it, on row `row`, and how
  // many rows it sounds.
  struct Note { int row; const TrkHit* hit; float len; };

  // Finds track `t`'s notes. A slur to another pitch starts a new one; a
  // ratchet's hits are one note.
  void measure(int t) {
    std::vector<Note>& notes = notes_[static_cast<size_t>(t)];
    bool on = false;
    double end = 0.0;  // where the last note stopped, if it is not `on`
    const auto stop = [&](double now) {
      if (!notes.empty()) notes.back().len = static_cast<float>((on ? now : end) - when(notes.back().row, *notes.back().hit));
    };
    for (int row = 0; row < p_.song.length(); ++row)
      for (int i = p_.song.hit_at(row, t); i < p_.song.hit_at(row + 1, t); ++i) {
        const TrkHit& h = p_.song.hits[static_cast<size_t>(i)];
        if (!h.note) continue;
        const double now = when(row, h);
        if (h.on && h.slot == 0.0f && (h.art || !on || std::abs(h.voct - notes.back().hit->voct) > 1e-4f)) {
          stop(now);
          notes.push_back({row, &h, 0.0f});
        }
        if (on && !h.on) end = now;
        on = h.on;
      }
    stop(p_.song.length());
  }
  static double when(int row, const TrkHit& h) { return row + static_cast<double>(h.time()); }

  std::string range(int t, const std::vector<Note>& notes) const {
    const auto [lo, hi] = std::minmax_element(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.hit->voct < b.hit->voct; });
    const Note& longest = *std::max_element(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.len < b.len - 1e-3f; });
    return "  " + value(lo->row, t, 0, lo->hit->voct) + ".." + value(hi->row, t, 0, hi->hit->voct) + "  longest " + rows(longest.len) +
           "from " + place(longest.row);
  }

  static std::string rows(float n) { return number(std::round(n * 1000.0f) / 1000.0f) + " row(s) "; }

  // Field `f` as it stands on `row`: a pitch if it was written as one. A
  // track that was given no pitch yet plays `x`.
  std::string value(int row, int t, int f) const { return value(row, t, f, field(state(row, t), f)); }
  std::string value(int row, int t, int f, float v) const {
    if (bit(cell(row, t).pitch, f)) return pitch(v, bit(cell(row, t).flat, f));
    return f ? number(v) : "x";
  }

  // `row 64 (step 2, verse: mel row 0)`.
  std::string place(int row) const {
    const auto& starts = p_.song.step_start;
    const auto step = static_cast<size_t>(std::upper_bound(starts.begin(), starts.end(), row) - starts.begin() - 1);
    return "row " + std::to_string(row) + " (step " + std::to_string(step) + ", " + p_.step_sections[step] +
           p_.pattern_names[static_cast<size_t>(p_.song.step_pattern[step])] + " row " + std::to_string(row - starts[step]) + ")";
  }

  std::string time(int row) const {
    if (times_.empty()) return "";
    if (times_[static_cast<size_t>(row)] < 0.0) return "  -:--.---  ";  // the clock never got there
    const long ms = std::lround(times_[static_cast<size_t>(row)] * 1000.0);
    return text("%3ld:%02ld.%03ld  ", ms / 60000, ms / 1000 % 60, ms % 1000);
  }

  // What track `t` does on `row`: its notes, each with the values it sounds
  // with, or `.` with those that change; nothing if neither.
  std::string line(int row, int t) {
    const auto& notes = notes_[static_cast<size_t>(t)];
    int& next = next_[static_cast<size_t>(t)];
    std::string out;
    const auto print = [&](const std::string& token, const std::string& what) {
      out += time(row) + text("%-12s %-10s ", p_.track_names[static_cast<size_t>(t)].c_str(), token.c_str()) + what + " " + place(row) + "\n";
    };
    const auto first = next;
    for (; next < static_cast<int>(notes.size()) && notes[static_cast<size_t>(next)].row == row; ++next) {
      const Note& n = notes[static_cast<size_t>(next)];
      print(token(n, t), changes(row, t, true) + rows(n.len));
    }
    if (const std::string what = first == next ? changes(row, t, false) : ""; !what.empty()) print(".", what);
    return out;
  }

  std::string changes(int row, int t, bool note) {
    std::string what;
    for (int f = 1; f < kFieldCount; ++f) what += change(row, t, f, note);
    return what;
  }

  // A tuplet's later notes show where they land: `D4@.5`.
  std::string token(const Note& n, int t) const {
    const TrkHit& h = *n.hit;
    return (h.art ? "" : "~") + value(n.row, t, 0, h.voct) + suffix("*", static_cast<float>(h.values ? state(n.row, t).ratchet : 1), 1.0f) +
           suffix("@", h.at, 0.0f) + suffix("?", std::abs(h.chance), 1.0f);
  }

  // Field `f` on `row`: the ramp that starts there, or its value if it
  // changed, or if a `note` does and the song has written the field.
  std::string change(int row, int t, int f, bool note) {
    int& ramp = ramps_[static_cast<size_t>(t)][static_cast<size_t>(f)];  // the row the last one ends on, + 1
    const int n = row + 1 < ramp ? 0 : run(row, t, f);
    if (n > 1) {
      ramp = row + n + 1;
      return text("%s %s>%s (%d rows) ", kNames[f], value(row, t, f).c_str(), value(row + n, t, f).c_str(), n);
    }
    const bool written = bit(cell(row, t).set, f);
    const bool moved = row ? row >= ramp && field(state(row, t), f) != field(state(row - 1, t), f) : written;
    return moved || (note && written) ? text("%s %-6s ", kNames[f], value(row, t, f).c_str()) : "";
  }

  // How many rows after `row` field `f` keeps moving by the same amount.
  int run(int row, int t, int f) const {
    const auto step = [&](int r) { return field(state(r + 1, t), f) - field(state(r, t), f); };
    const float tol = 2e-6f * std::max(1.0f, std::abs(field(state(row, t), f)));  // rounding
    int end = row;
    while (end + 1 < p_.song.length() && step(end) != 0.0f && std::abs(step(end) - step(row)) <= tol) ++end;
    return end - row;
  }

  const TrkParse& p_;
  const std::vector<double>& times_;
  std::vector<std::vector<Note>> notes_;  // per track
  std::array<int, kTrkTracks> next_{};    // per track, the note to print next
  std::vector<std::array<int, kFieldCount>> ramps_;
};

}  // namespace

std::string list_tracks(const TrkParse& p) { return Lister(p, {}).tracks(); }
std::string list_notes(const TrkParse& p, const std::vector<double>& row_times) { return Lister(p, row_times).notes(); }

}  // namespace ms::io

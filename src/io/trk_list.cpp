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
constexpr const char* kNames[] = {"note", "vel", "cva", "cvb", "cvd"};
constexpr int kFieldCount = 5;

float field(const TrkRow& r, int f) {
  const float v[] = {r.voct, r.vel, r.cva, r.cvb, r.cvd};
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

// A number as a song writes it: `.8`, `12`.
std::string number(float v) {
  const std::string s = text("%.5g", static_cast<double>(v));
  return s.starts_with("0.") ? s.substr(1) : s;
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
      : p_(p), times_(times), lens_(p.song.rows.size()), ramps_(static_cast<size_t>(p.song.tracks)) {
    for (int t = 0; t < p_.song.tracks; ++t) measure(t);
  }

  std::string tracks() const {
    std::string out;
    for (int t = 0; t < p_.song.tracks; ++t) {
      std::vector<int> notes;  // the rows they start on
      for (int row = 0; row < p_.song.length(); ++row)
        if (lens_[at(row, t)]) notes.push_back(row);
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

  // Finds track `t`'s notes and how many rows each sounds. A slur to
  // another pitch starts a new one.
  void measure(int t) {
    size_t start = 0;
    TrkRow last;
    for (int row = 0; row < p_.song.length(); ++row) {
      const TrkRow& r = state(row, t);
      if (!last.on || r.retrig || std::abs(r.voct - last.voct) > 1e-4f) start = at(row, t);
      lens_[start] += r.on;
      last = r;
    }
  }

  std::string range(int t, const std::vector<int>& notes) const {
    const auto [lo, hi] = std::minmax_element(notes.begin(), notes.end(), [&](int a, int b) { return state(a, t).voct < state(b, t).voct; });
    const int longest = *std::max_element(notes.begin(), notes.end(), [&](int a, int b) { return lens_[at(a, t)] < lens_[at(b, t)]; });
    return "  " + value(*lo, t, 0) + ".." + value(*hi, t, 0) + "  longest " + std::to_string(lens_[at(longest, t)]) +
           " row(s) from " + place(longest);
  }

  // Field `f` as it stands on `row`: a pitch if it was written as one. A
  // track that was given no pitch yet plays `x`.
  std::string value(int row, int t, int f) const {
    const float v = field(state(row, t), f);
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

  // What track `t` does on `row`: a note with the values it sounds with, or
  // `.` with those that change; nothing if neither.
  std::string line(int row, int t) {
    const int len = lens_[at(row, t)];
    std::string what;
    for (int f = 1; f < kFieldCount; ++f) what += change(row, t, f, len > 0);
    if (len) what += text("%d row(s) ", len) + end(row + len, t);
    if (what.empty()) return "";
    return time(row) + text("%-12s %-10s ", p_.track_names[static_cast<size_t>(t)].c_str(), (len ? token(row, t) : ".").c_str()) +
           what + " " + place(row) + "\n";
  }

  std::string token(int row, int t) const {
    const TrkRow& r = state(row, t);
    return (r.retrig ? "" : "~") + value(row, t, 0) + suffix("*", static_cast<float>(r.ratchet), 1.0f) +
           suffix("@", r.delay, 0.0f) + suffix("?", r.chance, 1.0f);
  }

  // The `off@.5` that ends a note part of the way into `row`.
  std::string end(int row, int t) const {
    const TrkRow& r = state(std::min(row, p_.song.length() - 1), t);
    return r.on ? "" : suffix("off@", r.delay, 0.0f);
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
  std::vector<int> lens_;  // per song cell: the rows a note that starts there sounds, or 0
  std::vector<std::array<int, kFieldCount>> ramps_;
};

}  // namespace

std::string list_tracks(const TrkParse& p) { return Lister(p, {}).tracks(); }
std::string list_notes(const TrkParse& p, const std::vector<double>& row_times) { return Lister(p, row_times).notes(); }

}  // namespace ms::io

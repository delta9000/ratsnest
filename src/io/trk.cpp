#include "io/trk.h"
// Layout conventions borrowed from tracker text formats (concept only, see
// docs/attribution.md): `|`-prefixed cells from the OpenMPT/ModPlug pattern
// clipboard with dotted empty fields, `---`/`===` (tracker folklore, source
// unresolved), and the order list with a restart position. The `@D`, `*N`
// and `?P` note suffixes echo tracker delay/retrigger/maybe effects (concept
// only, source unresolved).
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <string>
#include "dsl/lexer.h"
#include "dsl/suggest.h"

namespace ms::io {
namespace {

enum Field { kNote, kVel, kCva, kCvb, kCvd, kCve, kCvf, kCvg, kCvh, kFieldCount };
constexpr const char* kFields[] = {"note", "vel", "cva", "cvb", "cvd", "cve", "cvf", "cvg", "cvh"};
static_assert(std::size(kFields) == kFieldCount);
constexpr const char* kFieldNames = "note, vel, cva, cvb, cvd, cve, cvf, cvg, cvh";
using Bits = std::uint16_t;  // one bit per field
enum class Kind : std::uint8_t { None, Note, Slur, Off, Hit };

struct Tok { std::string_view s; int col; };
constexpr int kMaxLen = 4096;  // note length in rows
// `len`: rows a note sounds before its gate drops; 0 holds until changed.
// `src`: the earlier tracks whose note, cva, cvb, cvd `t1`..`t4` (the
// second's: `t5`..`t8`) read; none, one or two.
constexpr int kTones = 4;  // chord tones per source track
struct Track { std::string name; std::vector<int> fields; int len = 0; std::vector<int> src = {}; };

bool has(const Track& t, int f) { return std::count(t.fields.begin(), t.fields.end(), f) > 0; }

// `t1`..`t8`, optionally offset: a chord tone of a source track.
bool is_tone(std::string_view s) { return s.size() >= 2 && s[0] == 't' && s[1] >= '1' && s[1] <= '8'; }
// One cell as written: a note event plus the value fields it sets (bit f of
// `set` for v[f]); bit f of `pitch` marks a cv value written as a note name,
// which an order-list `^N` transposes along with the note. `len` is the
// note's length in rows (`C4:3`, else the track's); 0 holds. `tone[f]` 1..8
// makes v[f] an offset from a source track's note, cva, cvb or cvd.
// `delay`, `ratchet` and `chance` are the note's `@D`, `*N` and `?P`.
// Bit f of `copied`: the field came with a copied pattern, so a cell written
// here may replace it. Bit f of `ramp`: v[f] glides to the song's next value;
// of `slope`: it is one row of a ramp that goes on to the next row's value.
struct Event {
  Kind kind = Kind::None;
  Bits set = 0, pitch = 0, copied = 0, ramp = 0, slope = 0;
  std::int16_t len = 0;
  std::uint8_t tone[kFieldCount] = {};
  float v[kFieldCount] = {};
  float delay = 0.0f, chance = 1.0f;
  int ratchet = 1;
  int line = 0, col = 0;  // the note's line; the last ramp's, for its error
};
bool blank(const Event& e) { return e.kind == Kind::None && !e.set; }
bool sounds(const Event& e) { return e.kind != Kind::None && e.kind != Kind::Off; }
// How a new note is written: `x` only if its pitch is not known.
Kind attack(const Event& e) { return e.set & (1u << kNote) ? Kind::Note : Kind::Hit; }

// Copies the fields of `from` that are set and in `mask` (bit f: field f).
constexpr unsigned kAllFields = (1u << kFieldCount) - 1;
void carry(Event& to, const Event& from, unsigned mask) {
  for (int f = kNote; f < kFieldCount; ++f) {
    const unsigned bit = 1u << f;
    if (!(mask & from.set & bit)) continue;
    to.v[f] = from.v[f];
    to.tone[f] = from.tone[f];
    to.set = static_cast<Bits>(to.set | bit);
    to.pitch = static_cast<Bits>((to.pitch & ~bit) | (from.pitch & bit));
  }
}

// Leaves field `f` of `e` as if it had never been written.
void wipe(Event& e, int f) {
  for (Bits* const b : {&e.set, &e.pitch, &e.copied, &e.ramp, &e.slope}) *b = static_cast<Bits>(*b & ~(1u << f));
  e.tone[f] = 0;
}
// Fills the `n - 1` rows between `a` and the value `b` of field `f` on a ramp;
// rows are `w` events apart.
void slope(Event* a, const Event& b, size_t w, size_t n, int f) {
  const unsigned bit = 1u << f;
  for (size_t k = 0; k < n; ++k) {
    Event& e = a[k * w];
    e.v[f] = a->v[f] + (b.v[f] - a->v[f]) * static_cast<float>(k) / static_cast<float>(n);
    e.set = static_cast<Bits>(e.set | bit);
    e.slope = static_cast<Bits>(e.slope | bit);
    if (k) e.pitch = static_cast<Bits>(e.pitch | (a->pitch & b.pitch & bit));
  }
}

struct Pattern {
  std::string name;
  int rows = 0;
  std::vector<int> tracks;
  std::vector<Event> ev;  // row * tracks.size() + column
  std::vector<int> bars = {};  // the rows of each bar (`4x16`, `3x14+18`); none: no bars
  int key = -1;           // the `key` in force where it was written; -1: none
  int line = 0;
  bool used = false;      // an order list, a section or a copy names it
  bool rang = false;      // its last note left ringing has been reported
  int of = -1;            // the pattern this is a `name>N` of; -1: written in the file
};
// `key E minor`: the root in semitones from A, and the scale's semitones
// above it, rising from 0.
struct Key { int root = 0; std::vector<int> scale; };
constexpr std::pair<std::string_view, std::string_view> kScales[] = {
    {"major", "0 2 4 5 7 9 11"},      {"minor", "0 2 3 5 7 8 10"},  {"dorian", "0 2 3 5 7 9 10"},
    {"phrygian", "0 1 3 5 7 8 10"},   {"lydian", "0 2 4 6 7 9 11"}, {"mixolydian", "0 2 4 5 7 9 10"},
    {"locrian", "0 1 3 5 6 8 10"}};

int floor_div(int a, int b) { return (a - ((a % b) + b) % b) / b; }

// Where pitch `v` (v/oct) sits in the scale of `k`, counted in its notes from
// the root; a pitch between two of them counts as the lower.
int degree_of(float v, const Key& k) {
  const float semi = v * 12.0f - static_cast<float>(k.root) + 0.01f;  // 0.01: rounding
  const float octave = std::floor(semi / 12.0f);
  const auto above = std::upper_bound(k.scale.begin(), k.scale.end(), static_cast<int>(std::floor(semi - 12.0f * octave)));
  return static_cast<int>(octave) * static_cast<int>(k.scale.size()) + static_cast<int>(above - k.scale.begin()) - 1;
}
// Semitones from the root of `k` up to its scale note `degree`.
int semis_of(int degree, const Key& k) {
  const int size = static_cast<int>(k.scale.size()), octave = floor_div(degree, size);
  return 12 * octave + k.scale[static_cast<size_t>(degree - octave * size)];
}
// How far pitch `v` (v/oct) moves when it goes `n` steps up the scale of
// `k`. A pitch between two scale notes keeps its distance from the lower.
float scale_move(float v, int n, const Key& k) {
  const int from = degree_of(v, k);
  return static_cast<float>(semis_of(from + n, k) - semis_of(from, k)) / 12.0f;
}
// A layer as written in the order list (`name^N`), then resolved.
// `steps` is `^Nd` (scale steps; `outer_steps` a section's).
// `at` is the `@R` text (col 0: none). `outer` is a section's `^N`, which
// moves written pitches but not chord tones: those follow their source.
// `free` is the column of a `~` (0: none), `solo` of a `!`. A group's `)^N`
// counts as a section's. `every` and `alt`
// are `%N:alt`.
struct Spec {
  Tok name;
  int shift = 0;
  Tok at{{}, 0};
  int outer = 0, free = 0, every = 1;
  Tok alt{{}, 0};
  bool in_section = false;
  int steps = 0, outer_steps = 0, solo = 0;
  int later = 0;  // `>N`
};
// `at`: the step row a one-shot overlay starts on; -1 loops within the
// step; kFree loops on the song row, so its phase carries across steps.
// `id` is the pattern it names. On its every `every`th pass it plays pattern
// `hit`, on the others `pat`; -1 is silence. `loops`: its passes per step.
// `solo`: an overlay whose empty rows silence the layers under it too.
constexpr int kFree = -2;
struct Layer {
  int id = 0, pat = 0, hit = 0;
  int at = -1, every = 1, loops = 1;
  int shift = 0, outer = 0, steps = 0, outer_steps = 0;
  bool solo = false;
};
int playing(const Layer& l, int pass) { return (pass + 1) % l.every == 0 ? l.hit : l.pat; }
struct Entry { std::vector<Spec> specs; int repeat = 1; std::vector<Layer> layers; };
// `section <name> <layers>`: a named layer group for the order list.
struct Section { std::string name; std::vector<Spec> specs; int line = 0; bool used = false; };
// A `.2>` ramp: field `f` of cell `cell` (row * width + column) in pattern
// `pat` glides to the field's next value; line/col locate the token.
struct Ramp { size_t pat, cell; int f, line, col; };
// The event a track plays on one row, and the layer and key it comes from.
struct Cue { const Event* e = nullptr; const Layer* l = nullptr; int key = -1; int pat = -1; };
// A ramp still looking for its next value: where it started (null: none).
struct Glide { const Event* e = nullptr; int row = 0; };
// A track's state while flattening: the row so far, the song row its sounding
// note's length runs out (-1: none), open ramps per field, the pattern it
// last played and how many rows ago that stopped with its note still held
// (not counted for an `x`, which is mostly a drum whose length is unheard).
struct Voice { TrkRow s; int off_at = -1; Glide glide[kFieldCount] = {}; int pat = -1, rings = 0; bool pitched = false;
  bool tuned = false; int blind = 0; };  // whether a pitch has been written yet; the line of an `x` before that (0: none)
float& field_of(TrkRow& s, int f) {
  float* const v[kFieldCount] = {&s.voct, &s.vel, &s.cva, &s.cvb, &s.cvd, &s.cve, &s.cvf, &s.cvg, &s.cvh};
  return *v[f];
}
constexpr int kRingRows = 16;  // a held note left ringing this long is reported

bool is_name(std::string_view s) {
  constexpr std::string_view kLower = "abcdefghijklmnopqrstuvwxyz";
  return !s.empty() && kLower.find(s[0]) != std::string_view::npos &&
         s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string_view::npos;
}

// Index of the item named `n` in `items`, or -1.
template <class Items>
int find_named(const Items& items, std::string_view n) {
  const auto it = std::find_if(items.begin(), items.end(), [&](const auto& x) { return x.name == n; });
  return it == items.end() ? -1 : static_cast<int>(it - items.begin());
}

// " (did you mean 'x'?)" among the names of `items`.
template <class Items>
std::string hint(const Items& items, std::string_view n) {
  std::vector<std::string> names;
  for (const auto& x : items) names.push_back(x.name);
  return dsl::did_you_mean(n, names);
}

bool to_int(std::string_view s, int lo, int hi, int& out) {
  const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
  return r.ec == std::errc{} && r.ptr == s.data() + s.size() && out >= lo && out <= hi;
}

// A run of only '.' or only '-': an empty field.
bool is_empty(std::string_view s) {
  return s.find_first_not_of('.') == std::string_view::npos ||
         s.find_first_not_of('-') == std::string_view::npos;
}

// A note name (always v/oct here) or a finite number within +/-1e6.
bool to_value(std::string_view s, float& out) {
  double d = 0.0;
  if (!s.empty() && s[0] >= 'A' && s[0] <= 'G') {
    const std::string v = s.back() == 'v' ? std::string(s) : std::string(s) + "v";
    if (!dsl::note_num(v, d)) return false;
  } else {
    const size_t n = dsl::scan_number(s, d);
    if (n == 0 || n != s.size() || !std::isfinite(d) || std::abs(d) > 1e6) return false;
  }
  out = static_cast<float>(d);
  return true;
}

// A plain number (no note name) in 0..1.
bool to_unit(std::string_view s, float& out) {
  return !s.empty() && !std::isupper(static_cast<unsigned char>(s[0])) && to_value(s, out) && out >= 0.0f && out <= 1.0f;
}

// Whitespace and '|' separate tokens; '|' (and '|:') is a token of its own.
// A '#' that starts a token starts a comment; inside one (`C#4`) it stays.
std::vector<Tok> tokenize(std::string_view l) {
  std::vector<Tok> out;
  size_t i = 0;
  while (i < l.size()) {
    const char c = l[i];
    if (c == '#') break;
    size_t n = 1;
    if (c == '|') {
      n = i + 1 < l.size() && l[i + 1] == ':' ? 2 : 1;
    } else if (c != ' ' && c != '\t' && c != '\r') {
      n = std::min(l.find_first_of(" \t\r|", i), l.size()) - i;
    } else {
      ++i;
      continue;
    }
    out.push_back({l.substr(i, n), static_cast<int>(i) + 1});
    i += n;
  }
  return out;
}

class Parser {
 public:
  TrkParse run(std::string_view text) {
    size_t at = 0;
    while (at <= text.size() && out_.errors.empty()) {
      const size_t nl = std::min(text.find('\n', at), text.size());
      ++line_;
      statement(tokenize(text.substr(at, nl - at)));
      at = nl + 1;
    }
    if (out_.errors.empty()) finish();
    if (!out_.errors.empty()) out_.song = TrkSong{};
    for (const auto& t : tracks_) out_.track_names.push_back(t.name);
    for (const auto& p : pats_)
      if (p.of < 0) out_.pattern_names.push_back(p.name);
    return std::move(out_);
  }

 private:
  void err(int col, std::string msg) {
    if (out_.errors.empty()) out_.errors.push_back({line_, col, std::move(msg), {}});
  }
  void err(const Tok& t, const std::string& msg) { err(t.col, msg); }
  void warn(int line, std::string msg) { out_.warnings.push_back({line, 1, std::move(msg), {}}); }

  void statement(const std::vector<Tok>& t) {
    if (t.empty()) return;
    using Directive = void (Parser::*)(const std::vector<Tok>&);
    static constexpr std::pair<std::string_view, Directive> kDirectives[] = {
        {"track", &Parser::track}, {"pattern", &Parser::pattern}, {"lane", &Parser::lane},
        {"section", &Parser::section}, {"order", &Parser::order}, {"key", &Parser::key}};
    const std::string_view w = t[0].s;
    for (const auto& [name, fn] : kDirectives)
      if (w == name) return (this->*fn)(t);
    if (w == "|" || std::isdigit(static_cast<unsigned char>(w[0]))) return row(t);
    err(t[0], "unknown directive '" + std::string(w) +
              "' (directives: track, key, pattern, lane, section, order; rows start with '|')" +
              dsl::did_you_mean(w, {"track", "key", "pattern", "lane", "section", "order"}));
  }

  // track <name> <field>... [len <rows>] [from <track>]
  void track(const std::vector<Tok>& t) {
    if (!pats_.empty()) return err(t[0], "tracks are declared before the first pattern");
    if (tracks_.size() == kTrkTracks) return err(t[0], "at most " + std::to_string(kTrkTracks) + " tracks");
    if (t.size() < 3) return err(t[0], std::string("track needs a name and fields (") + kFieldNames + ")");
    if (!is_name(t[1].s)) return err(t[1], "track name must be lowercase (a-z, 0-9, _)");
    if (find_named(tracks_, t[1].s) >= 0) return err(t[1], "duplicate track '" + std::string(t[1].s) + "'");
    Track tr{std::string(t[1].s), {}};
    for (size_t i = 2; i < t.size() && out_.errors.empty(); ++i) {
      if (t[i].s == "len" || t[i].s == "from") {
        option(t, i++, tr);
        continue;
      }
      const auto* f = std::find(std::begin(kFields), std::end(kFields), t[i].s);
      if (f == std::end(kFields))
        return err(t[i], "unknown field '" + std::string(t[i].s) + "' (fields: " + kFieldNames + ")");
      const int id = static_cast<int>(f - std::begin(kFields));
      if (has(tr, id))
        return err(t[i], "field '" + std::string(t[i].s) + "' listed twice");
      tr.fields.push_back(id);
    }
    if (tr.fields.empty()) err(t[0], std::string("track needs a name and fields (") + kFieldNames + ")");
    tracks_.push_back(std::move(tr));
  }

  // `len <rows>` or `from <track>` among a track's fields.
  void option(const std::vector<Tok>& t, size_t i, Track& tr) {
    if (i + 1 == t.size())
      return err(t[i], "'" + std::string(t[i].s) + "' needs a value ('len 1' rows, 'from <track>')");
    const Tok& v = t[i + 1];
    if (t[i].s == "len") {
      if (!to_int(v.s, 1, kMaxLen, tr.len)) err(v, "len must be a row count in 1..4096");
      return;
    }
    tr.src = named_tracks(v, " (a source track is declared earlier)");
    if (tr.src.size() > 2) return err(v, "a track reads chord tones from one or two tracks (from harm, from root,harm)");
    for (const int id : tr.src)
      if (const Track& src = tracks_[static_cast<size_t>(id)]; !has(src, kNote))
        err(v, "track '" + src.name + "' has no note field to read chord tones from");
  }

  // The tracks of a comma list (`a,b`), each once; empty after an error.
  std::vector<int> named_tracks(const Tok& t, const std::string& why) {
    std::vector<int> ids;
    for (size_t at = 0; at <= t.s.size();) {
      const size_t comma = std::min(t.s.find(',', at), t.s.size());
      const Tok n{t.s.substr(at, comma - at), t.col + static_cast<int>(at)};
      const int id = find_named(tracks_, n.s);
      if (id < 0) return err(n, "unknown track '" + std::string(n.s) + "'" + why + hint(tracks_, n.s)), std::vector<int>{};
      if (std::count(ids.begin(), ids.end(), id)) return err(n, "track '" + std::string(n.s) + "' listed twice"), std::vector<int>{};
      ids.push_back(id);
      at = comma + 1;
    }
    return ids;
  }

  // key <root> <scale name | semitones above the root>: the scale `^Nd`
  // steps through, for the patterns written after it.
  void key(const std::vector<Tok>& t) {
    if (!pats_.empty() && keys_.empty()) return err(t[0], "the first key is declared before the first pattern");
    if (t.size() < 3) return err(t[0], "key needs a root and a scale ('key E minor', 'key A 0 2 3 5 7 8 11')");
    double root = 0.0;
    if (!dsl::note_num(std::string(t[1].s) + "3v", root))
      return err(t[1], "'" + std::string(t[1].s) + "' is not a key root (uppercase, no octave: E, Fs, Bb)");
    Key k{static_cast<int>(std::lround(root * 12.0)), {}};
    const auto* named = std::find_if(std::begin(kScales), std::end(kScales), [&](const auto& x) { return x.first == t[2].s; });
    const bool known = named != std::end(kScales);
    for (const Tok& n : known ? tokenize(named->second) : std::vector<Tok>(t.begin() + 2, t.end())) {
      int semi = 0;
      if (!to_int(n.s, 0, 11, semi) || semi != (k.scale.empty() ? 0 : std::max(semi, k.scale.back() + 1)))
        return err(n, "a scale is major, minor, dorian, phrygian, lydian, mixolydian, locrian, or rising semitones from 0 (0 2 3 5 7 8 11)");
      k.scale.push_back(semi);
    }
    if (known && t.size() > 3) return err(t[3], "nothing follows a scale name");
    keys_.push_back(std::move(k));
  }

  // pattern <name> <rows|BARSxROWS[+...]> [<track>...]
  void pattern(const std::vector<Tok>& t) {
    if (tracks_.empty()) return err(t[0], "declare tracks before patterns ('track <name> <fields>')");
    if (t.size() < 3) return err(t[0], "pattern needs a name and a row count");
    if (!is_name(t[1].s)) return err(t[1], "pattern name must be lowercase (a-z, 0-9, _)");
    if (taken(t[1])) return;
    if (t[2].s == "=") return derive(t);
    Pattern p{std::string(t[1].s), 0, {}, {}};
    if (!size(t[2], p)) return;
    p.key = static_cast<int>(keys_.size()) - 1;
    p.line = line_;
    for (size_t i = 3; i < t.size(); ++i) {
      const int id = find_named(tracks_, t[i].s);
      if (id < 0) return err(t[i], "unknown track '" + std::string(t[i].s) + "'" + hint(tracks_, t[i].s));
      if (std::count(p.tracks.begin(), p.tracks.end(), id))
        return err(t[i], "track '" + std::string(t[i].s) + "' listed twice");
      p.tracks.push_back(id);
    }
    if (p.tracks.empty())
      for (int i = 0; i < static_cast<int>(tracks_.size()); ++i) p.tracks.push_back(i);
    p.ev.resize(static_cast<size_t>(p.rows) * p.tracks.size());
    pats_.push_back(std::move(p));
    next_row_ = 0;
  }

  // pattern <name> = <source>[^N] [<operation> [<value>] | ^N]...
  // The operations apply left to right to a copy of the source.
  void derive(const std::vector<Tok>& t) {
    if (t.size() < 4) return err(t[2], "'=' needs a source pattern ('pattern back = riff rev')");
    const Spec from = spec(t[3]);
    const int id = find_named(pats_, from.name.s);
    if (id < 0)
      return err(t[3], "unknown pattern '" + std::string(from.name.s) + "' (a source pattern is declared earlier)" +
                           hint(pats_, from.name.s));
    const int line = line_;
    for (const Ramp& rp : ramps_) ramp(rp);  // every pattern so far is complete
    ramps_.clear();
    line_ = line;
    Pattern p = pats_[static_cast<size_t>(id)];
    pats_[static_cast<size_t>(id)].used = true;
    p.name = t[1].s;
    p.line = line_;
    p.used = false;
    settle(p);
    move(t[3], from, p);
    for (size_t i = 4; i < t.size() && out_.errors.empty(); ++i) {
      if (t[i].s == "rev") reverse(t[i], p);
      else if (t[i].s[0] == '^') move(t[i], spec(t[i]), p);
      else if (t[i].s == "rekey") rekey(t[i], p);
      else operation(t, i++, p);
    }
    for (Event& e : p.ev) e.copied = static_cast<Bits>(e.set | (e.kind != Kind::None));
    pats_.push_back(std::move(p));
    next_row_ = 0;
  }

  // An operation with a value: t[i] is its name, t[i + 1] the value.
  void operation(const std::vector<Tok>& t, size_t i, Pattern& p) {
    using Op = void (Parser::*)(const Tok&, Pattern&);
    static constexpr std::pair<std::string_view, Op> kOps[] = {
        {"rot", &Parser::rotate}, {"to", &Parser::retrack},  {"vel", &Parser::soften},
        {"len", &Parser::relength}, {"rows", &Parser::excerpt}, {"only", &Parser::only},
        {"inv", &Parser::invert}, {"stretch", &Parser::stretch}, {"rep", &Parser::replay}, {"pad", &Parser::pad}, {"drop", &Parser::drop}};
    for (const auto& [name, fn] : kOps) {
      if (t[i].s != name) continue;
      if (i + 1 == t.size()) return err(t[i], "'" + std::string(name) + "' needs a value ('rot 3' rows, 'to <track>', 'vel .5', 'len 2' rows, 'rows 4..7', 'only <track>', 'inv E4', 'stretch 2', 'rep 4', 'pad 32' rows, 'drop vel')");
      return (this->*fn)(t[i + 1], p);
    }
    err(t[i], "unknown pattern operation '" + std::string(t[i].s) + "' (operations: rev, rekey, rot, to, vel, len, rows, only, inv, stretch, rep, pad, drop, ^N, ^Nd)" +
                  dsl::did_you_mean(t[i].s, {"rev", "rekey", "rot", "to", "vel", "len", "rows", "only", "inv", "stretch", "rep", "pad", "drop"}));
  }

  // `^N`, `^Nd`: written pitches move as under the same mark in the order list.
  void move(const Tok& t, const Spec& by, Pattern& p) {
    if (t.s.find_first_of("@~!%>") != std::string_view::npos)
      return err(t, "a copy takes '^N' and '^Nd' only (theme^-12 rev); '@', '~', '!' and '%' go in the order list, and '>N' is 'rot N' here");
    for (Event& e : p.ev)
      for (int f = kNote; f < kFieldCount; ++f) {
        if (!((e.pitch >> f) & 1u)) continue;
        if (by.steps && e.tone[f])
          return err(t, "'^Nd' on a copy moves written notes; this pattern uses chord tones (put it on the layer in the order list: 'name^2d', or offset them in semitones: '^3')");
        e.v[f] += static_cast<float>(by.shift) / 12.0f + (by.steps ? scale_move(e.v[f], by.steps, keys_[static_cast<size_t>(p.key)]) : 0.0f);
      }
  }

  // The values in force on each row of column `c`, as if the pattern looped.
  static std::vector<Event> held(const Pattern& p, size_t c) {
    std::vector<Event> out(static_cast<size_t>(p.rows));
    Event h;
    for (size_t i = 0; i < 2 * out.size(); ++i) {
      const size_t r = i % out.size();
      carry(h, p.ev[r * p.tracks.size() + c], kAllFields);
      out[r] = h;
    }
    return out;
  }

  // Writes every note out in full (its pitch and values, held ones too), so
  // it sounds the same wherever an operation moves it.
  static void settle(Pattern& p) {
    const size_t w = p.tracks.size();
    for (size_t c = 0; c < w; ++c) {
      const std::vector<Event> h = held(p, c);
      for (size_t r = 0; r < h.size(); ++r) {
        Event& e = p.ev[r * w + c];
        if (!sounds(e)) continue;
        carry(e, h[r], kAllFields);
        if (e.kind == Kind::Hit) e.kind = attack(e);
      }
    }
  }

  // `rev`: time runs backwards. Whole notes flip: each keeps its length and
  // starts where it used to end.
  void reverse(const Tok& t, Pattern& p) {
    if (std::any_of(p.ev.begin(), p.ev.end(), [](const Event& e) { return e.ramp != 0; }))
      return err(t, "'rev' cannot turn round a ramp '>' that leaves the pattern (end it inside)");
    std::vector<Event> out(p.ev.size());
    for (size_t c = 0; c < p.tracks.size(); ++c) reverse(p, c, out);
    p.ev = std::move(out);
    std::reverse(p.bars.begin(), p.bars.end());
  }

  static void reverse(const Pattern& p, size_t c, std::vector<Event>& out) {
    const std::vector<Event> h = held(p, c);
    const size_t w = p.tracks.size(), rows = h.size();
    size_t next = rows;                // the row of the event after this one
    bool slurred = false, any = false;  // was that event a slur; any events
    for (size_t r = rows; r-- > 0;) {
      const Event& e = p.ev[r * w + c];
      if (e.kind == Kind::None) {  // a value alone: going back undoes it
        if (r > 0) carry(out[(rows - r) * w + c], h[r - 1], e.set);
        continue;
      }
      if (sounds(e)) {
        const size_t gap = next - r, len = e.len > 0 ? std::min(static_cast<size_t>(e.len), gap) : gap;
        Event o = e;
        o.slope = 0;
        carry(o, h[r + len - 1], kAllFields);
        o.len = static_cast<std::int16_t>(len);
        o.kind = attack(o);
        if (slurred && len == gap) {
          o.kind = Kind::Slur;
          o.ratchet = 1;
          o.chance = 1.0f;
        }
        out[(rows - r - len) * w + c] = o;
      }
      slurred = e.kind == Kind::Slur;
      any = true;
      next = r;
    }
    if (!any) carry(out[c], h[rows - 1], kAllFields);
    for (size_t r = 0; r < rows; ++r) {  // a ramp from row r to the next runs back from that one
      const Bits on = p.ev[r * w + c].slope;
      Event& o = out[(2 * rows - 2 - r) % rows * w + c];
      carry(o, h[(r + 1) % rows], on);
      carry(out[(rows - 1 - r) * w + c], h[r], on);
      o.slope = static_cast<Bits>(o.slope | on);
    }
  }

  // `rot N`: everything N rows later (earlier if negative), wrapping round.
  void rotate(const Tok& t, Pattern& p) {
    int n = 0;
    if (!to_int(t.s, -kTrkMaxPatternRows, kTrkMaxPatternRows, n))
      return err(t, "rot must be a row count in -1024..1024 (positive is later)");
    later(p, n);
  }
  static void later(Pattern& p, int n) {
    const int first = ((-n % p.rows) + p.rows) % p.rows;  // the row that becomes row 0
    std::rotate(p.ev.begin(), p.ev.begin() + first * static_cast<std::ptrdiff_t>(p.tracks.size()), p.ev.end());
  }

  // `to <track>[,<track>...]`: the same phrase on other tracks, in order.
  void retrack(const Tok& t, Pattern& p) {
    const std::vector<int> ids = named_tracks(t, "");
    if (ids.empty()) return;
    if (ids.size() != p.tracks.size())
      return err(t, "'to' names a track for each of the pattern's; '" + p.name + "' has " + std::to_string(p.tracks.size()) +
                        " ('to a,b', or pick some first with 'only')");
    if (!holds(t, p, ids)) return;
    for (size_t i = 0; i < p.ev.size(); ++i) {
      const size_t c = i % ids.size();
      if (!accepts(t, p.ev[i], tracks_[static_cast<size_t>(p.tracks[c])], tracks_[static_cast<size_t>(ids[c])])) return;
    }
    p.tracks = ids;
  }

  // Whether tracks `ids` have every field that `p` writes for them; the error
  // says what to drop.
  bool holds(const Tok& t, const Pattern& p, const std::vector<int>& ids) {
    unsigned lacks = 0;  // bit f: field f
    for (size_t i = 0; i < p.ev.size(); ++i)
      for (int f = kNote; f < kFieldCount; ++f)
        if (written(p.ev[i], f) && !has(tracks_[static_cast<size_t>(ids[i % ids.size()])], f)) lacks |= 1u << f;
    if (!lacks) return true;
    const std::string to(t.s), names = fields_in(lacks);
    return err(t, "track '" + to + "' has no " + names + " field, which this pattern writes" +
                      (lacks & 1u ? "" : " (leave it out: 'drop " + names + " to " + to + "')")), false;
  }
  static std::string fields_in(unsigned mask) {
    std::string out;
    for (int f = kNote; f < kFieldCount; ++f)
      if ((mask >> f) & 1u) out += (out.empty() ? "" : ",") + std::string(kFields[f]);
    return out;
  }

  // `drop <field>[,<field>...]`: every track of the pattern without those values.
  void drop(const Tok& t, Pattern& p) {
    for (size_t at = 0; at <= t.s.size();) {
      const size_t comma = std::min(t.s.find(',', at), t.s.size());
      const Tok n{t.s.substr(at, comma - at), t.col + static_cast<int>(at)};
      const int f = static_cast<int>(std::find(std::begin(kFields) + 1, std::end(kFields), n.s) - std::begin(kFields));
      if (f == kFieldCount) return err(n, "'drop' takes value fields: vel, cva, cvb, cvd, cve, cvf, cvg, cvh (drop cva,cvb)");
      if (std::none_of(p.tracks.begin(), p.tracks.end(), [&](int id) { return has(tracks_[static_cast<size_t>(id)], f); }))
        return err(n, "no track of this pattern has a " + std::string(n.s) + " field");
      for (Event& e : p.ev) wipe(e, f);
      at = comma + 1;
    }
  }

  // Whether event `e` of track `from` can play on track `to`.
  bool accepts(const Tok& t, const Event& e, const Track& from, const Track& to) {
    for (int f = kNote; f < kFieldCount; ++f)
      if (e.tone[f] && to.src != from.src)
        return err(t, "this pattern uses chord tones, so track '" + to.name + "' needs the same source as '" + from.name +
                          "' (from " + tracks_[static_cast<size_t>(from.src[0])].name + ")"), false;
    return true;
  }

  // `len N`: every note sounds N rows.
  void relength(const Tok& t, Pattern& p) {
    int n = 0;
    if (!to_int(t.s, 1, kMaxLen, n)) return err(t, "len must be a row count in 1..4096");
    for (Event& e : p.ev) e.len = static_cast<std::int16_t>(n);
  }

  // `rows A..B`: those rows alone, B included.
  void excerpt(const Tok& t, Pattern& p) {
    const size_t dots = std::min(t.s.find(".."), t.s.size());
    int a = 0, b = 0;
    if (dots == t.s.size()) return err(t, "rows needs a first and a last row (rows 4..7, rows 2:00..2:15)");
    const char* const more = "; 'pad N' first adds empty rows, 'rep N' repeats the pattern";
    if (!to_row({t.s.substr(0, dots), t.col}, p, a, more)) return;
    if (!to_row({t.s.substr(dots + 2), t.col + static_cast<int>(dots) + 2}, p, b, more)) return;
    if (a > b || b >= p.rows)
      return err(t, "rows must rise within pattern '" + p.name + "' (0.." + std::to_string(p.rows - 1) + ")" + (a > b ? "" : more));
    const auto w = static_cast<std::ptrdiff_t>(p.tracks.size());
    p.ev = std::vector<Event>(p.ev.begin() + a * w, p.ev.begin() + (b + 1) * w);
    for (auto e = p.ev.end() - w; e != p.ev.end(); ++e) e->slope = 0;  // where it led is cut
    p.rows = b - a + 1;
    p.bars = whole_bars(p.bars, a, p.rows);
  }

  // The bars from the one that holds row `a` on, if they fill `rows` exactly.
  static std::vector<int> whole_bars(const std::vector<int>& bars, int a, int rows) {
    std::vector<int> out;
    int end = 0;
    for (const int n : bars) {
      end += n;
      if (end <= a || rows <= 0) continue;
      out.push_back(n);
      rows -= n;
    }
    return rows ? std::vector<int>{} : out;
  }

  // `rep N`: N times end to end.
  void replay(const Tok& t, Pattern& p) {
    int n = 0;
    if (!to_int(t.s, 1, kTrkMaxPatternRows, n) || p.rows * n > kTrkMaxPatternRows)
      return err(t, "rep must be how many times the pattern plays, for at most 1024 rows in all (it has " + std::to_string(p.rows) + ")");
    const std::vector<Event> ev = p.ev;
    const std::vector<int> bars = p.bars;
    for (int i = 1; i < n; ++i) {
      p.ev.insert(p.ev.end(), ev.begin(), ev.end());
      p.bars.insert(p.bars.end(), bars.begin(), bars.end());
    }
    p.rows *= n;
  }

  // `pad N` or `pad 4x16`: empty rows at the end, up to that length. A plain
  // N goes on in bars like the last one.
  void pad(const Tok& t, Pattern& p) {
    Pattern to{};
    if (!size(t, to)) return;
    if (to.rows < p.rows)
      return err(t, "pad is the length to reach, and the pattern already has " + std::to_string(p.rows) + " rows ('rows A..B' shortens)");
    p.ev.resize(static_cast<size_t>(to.rows) * p.tracks.size());
    if (!to.bars.empty()) p.bars = to.bars;
    else if (const int bar = p.bars.empty() ? 0 : p.bars.back())
      for (int left = to.rows - p.rows; left > 0; left -= bar) p.bars.push_back(std::min(left, bar));
    p.rows = to.rows;
  }

  // `only <track>[,<track>...]`: drops the other tracks.
  void only(const Tok& t, Pattern& p) {
    const std::vector<int> ids = named_tracks(t, "");
    std::vector<Event> ev;
    std::vector<size_t> cols;
    for (const int id : ids) {
      const auto at = std::find(p.tracks.begin(), p.tracks.end(), id);
      if (at == p.tracks.end())
        return err(t, "track '" + tracks_[static_cast<size_t>(id)].name + "' is not in pattern '" + p.name + "'");
      cols.push_back(static_cast<size_t>(at - p.tracks.begin()));
    }
    for (size_t r = 0; r < p.ev.size() && !cols.empty(); r += p.tracks.size())
      for (const size_t c : cols) ev.push_back(p.ev[r + c]);
    p.tracks = ids;
    p.ev = std::move(ev);
  }

  // `inv <note>`: pitches mirrored about that note, by scale steps if the
  // pattern has a key, else by semitones.
  void invert(const Tok& t, Pattern& p) {
    float axis = 0.0f;
    if (!to_value(t.s, axis)) return err(t, "inv needs the note to mirror about (inv E4)");
    const Key* k = p.key < 0 ? nullptr : &keys_[static_cast<size_t>(p.key)];
    repitch(t, p, [&](float v) {
      return k ? v + scale_move(v, 2 * (degree_of(axis, *k) - degree_of(v, *k)), *k) : 2.0f * axis - v;
    });
  }

  // `rekey`: each scale note becomes the same step of the key now in force,
  // whose root is taken at its nearest to the old one. A note outside the old
  // scale that the new one has (a minor tune's raised seventh, going to major)
  // stays as far from the root.
  void rekey(const Tok& t, Pattern& p) {
    const int now = static_cast<int>(keys_.size()) - 1;
    if (p.key < 0) return err(t, "'rekey' needs a key where the source was written and another here");
    const Key &a = keys_[static_cast<size_t>(p.key)], &b = keys_.back();
    if (a.scale.size() != b.scale.size()) return err(t, "'rekey' needs two scales with as many notes");
    const int rise = b.root - a.root, near = rise - 12 * floor_div(rise + 5, 12);
    const Key there{a.root, b.scale};
    const auto in = [](float v, const Key& k) {
      return std::abs(v * 12.0f - static_cast<float>(k.root + semis_of(degree_of(v, k), k))) < 0.02f;
    };
    repitch(t, p, [&](float v) {
      if (!in(v, a) && in(v, there)) return v + static_cast<float>(near) / 12.0f;
      const int d = degree_of(v, a);
      return v + static_cast<float>(near + semis_of(d, b) - semis_of(d, a)) / 12.0f;
    });
    p.key = now;
  }

  // Maps every pitch written in `p`; chord tones have none of their own.
  template <class Map>
  void repitch(const Tok& t, Pattern& p, Map to) {
    for (Event& e : p.ev)
      for (int f = kNote; f < kFieldCount; ++f) {
        if (e.tone[f]) return err(t, "'inv' and 'rekey' move written notes; this pattern uses chord tones, which follow their source");
        if ((e.pitch >> f) & 1u) e.v[f] = to(e.v[f]);
      }
  }

  // `stretch N`: N times as long, lengths included; bars keep their size, so
  // there are N for each, and ramps still take a step a row.
  void stretch(const Tok& t, Pattern& p) {
    int n = 0;
    if (!to_int(t.s, 2, 16, n) || p.rows * n > kTrkMaxPatternRows)
      return err(t, "stretch must be 2..16, for at most 1024 rows");
    const size_t w = p.tracks.size(), by = static_cast<size_t>(n);
    std::vector<Event> ev(p.ev.size() * by);
    for (size_t i = 0; i < p.ev.size(); ++i) {
      Event& e = ev[i / w * by * w + i % w] = p.ev[i];
      e.len = static_cast<std::int16_t>(std::min(e.len * n, kMaxLen));
      const Event& to = p.ev[(i + w) % p.ev.size()];
      for (int f = kVel; f < kFieldCount; ++f)
        if (((e.slope & to.set) >> f) & 1u && !to.tone[f]) slope(&e, to, w, by, f);
    }
    p.ev = std::move(ev);
    p.rows *= n;
    std::vector<int> bars;
    for (const int bar : p.bars) bars.insert(bars.end(), by, bar);
    p.bars = std::move(bars);
  }

  // `vel G`: every velocity times G; a note with none written counts as 1.
  void soften(const Tok& t, Pattern& p) {
    float g = 0.0f;
    if (!to_unit(t.s, g)) return err(t, "vel must scale by a number in 0..1 (vel .5)");
    const size_t w = p.tracks.size();
    bool any = false;
    for (size_t i = 0; i < p.ev.size(); ++i) {
      Event& e = p.ev[i];
      if (!has(tracks_[static_cast<size_t>(p.tracks[i % w])], kVel)) continue;
      any = true;
      if (written(e, kVel)) {
        e.v[kVel] *= g;
      } else if (sounds(e)) {
        e.v[kVel] = g;
        e.set = static_cast<Bits>(e.set | (1u << kVel));
      }
    }
    if (!any) err(t, "no track of this pattern has a vel field");
  }

  // [<row>] | <cell> | <cell> ...
  void row(const std::vector<Tok>& t) {
    if (pats_.empty()) return err(t[0], "row outside a pattern (start one with 'pattern <name> <rows>')");
    Pattern& p = pats_.back();
    size_t i = 0;
    int r = next_row_;
    if (t[0].s != "|") {
      if (!to_row(t[0], p, r)) return;
      if (r < next_row_) return err(t[0], "row labels must increase");
      if (t.size() < 2 || t[1].s != "|") return err(t[0], "expected '|' after the row number");
      i = 1;
    }
    if (r >= p.rows)
      return err(t[0], "row " + std::to_string(r) + " is outside pattern '" + p.name + "' (" +
                       std::to_string(p.rows) + " rows: 0.." + std::to_string(p.rows - 1) + ")");
    next_row_ = r + 1;
    cells(t, i, p, r);
  }

  // Splits the tokens after `from` (a '|') into cells and parses each.
  void cells(const std::vector<Tok>& t, size_t from, Pattern& p, int r) {
    size_t col = 0;
    for (size_t i = from; i < t.size() && out_.errors.empty();) {
      if (t[i].s != "|") return err(t[i], "expected '|' between cells");
      size_t end = i + 1;
      while (end < t.size() && t[end].s != "|" && t[end].s != "|:") ++end;
      if (end == i + 1 && end == t.size()) return;  // trailing '|'
      if (col == p.tracks.size())
        return err(t[i], "row has more cells than pattern '" + p.name + "' has tracks (" +
                         std::to_string(p.tracks.size()) + ")");
      cell(t, i + 1, end, tracks_[static_cast<size_t>(p.tracks[col])],
           p.ev[static_cast<size_t>(r) * p.tracks.size() + col]);
      ++col;
      i = end;
    }
  }

  void cell(const std::vector<Tok>& t, size_t from, size_t end, const Track& tr, Event& e) {
    if (end - from > tr.fields.size())
      return err(t[from + tr.fields.size()],
                 "cell has " + std::to_string(end - from) + " values; track '" + tr.name +
                     "' holds " + std::to_string(tr.fields.size()) + " (" + field_list(tr) + ")");
    for (size_t k = from; k < end && out_.errors.empty(); ++k) {
      const int f = tr.fields[k - from];
      if (is_empty(t[k].s)) continue;
      if (!claim(e, f)) return err(t[k], "track '" + tr.name + "' on this row is already written by a lane (put '.' in the lane at this row to write it here)");
      if (f == kNote) note(t[k], tr, e);
      else value(t[k], tr, f, e);
    }
  }

  static bool written(const Event& e, int f) { return f == kNote ? e.kind != Kind::None : (e.set >> f) & 1u; }

  // Makes field `f` of `e` free to write: false if this pattern wrote it
  // already. What came with a copy gives way.
  static bool claim(Event& e, int f) {
    if (!written(e, f)) return true;
    if (!((e.copied >> f) & 1u)) return false;
    wipe(e, f);
    if (f != kNote) return true;
    e.kind = Kind::None;
    e.delay = 0.0f;
    e.chance = 1.0f;
    e.ratchet = 1;
    return true;
  }

  // lane <track>[.<field>] <steps>: one character per row from row 0, spaces
  // ignored.
  void lane(const std::vector<Tok>& t) {
    if (pats_.empty()) return err(t[0], "lane outside a pattern (start one with 'pattern <name> <rows>')");
    if (t.size() < 3) return err(t[0], "lane needs a track and its steps ('lane kick x...x...')");
    Pattern& p = pats_.back();
    const size_t dot = std::min(t[1].s.find('.'), t[1].s.size());
    const std::string_view name = t[1].s.substr(0, dot);
    const int id = find_named(tracks_, name);
    const auto col = std::find(p.tracks.begin(), p.tracks.end(), id);
    if (col == p.tracks.end())
      return err(t[1], "track '" + std::string(name) + "' is not in pattern '" + p.name + "'" + hint(tracks_, name));
    int f = kNote;
    if (dot < t[1].s.size()) {
      const auto* field = std::find(std::begin(kFields) + 1, std::end(kFields), t[1].s.substr(dot + 1));
      f = static_cast<int>(field - std::begin(kFields));
      if (f >= kFieldCount || !has(tracks_[static_cast<size_t>(id)], f))
        return err(t[1], "'" + std::string(t[1].s) + "' is not a value field of track '" + std::string(name) + "' (vel, cva..cvh)");
    }
    int r = 0;
    for (size_t i = 2; i < t.size(); ++i)
      for (size_t k = 0; k < t[i].s.size() && out_.errors.empty(); ++k) {
        const Tok c{t[i].s.substr(k, 1), t[i].col + static_cast<int>(k)};
        if (r >= p.rows)
          return err(c, "lane is longer than pattern '" + p.name + "' (" + std::to_string(p.rows) + " rows)");
        Event& e = p.ev[static_cast<size_t>(r) * p.tracks.size() + static_cast<size_t>(col - p.tracks.begin())];
        if (f == kNote) step(c, r++, tracks_[static_cast<size_t>(id)], e);
        else digit(c, r++, f, e);
      }
  }

  // A slice number in one character: `0`-`9`, then `a`-`z` for 10..35.
  static bool to_slice(std::string_view s, float& v) {
    const size_t n = std::string_view("0123456789abcdefghijklmnopqrstuvwxyz").find(s);
    v = static_cast<float>(n);
    return s.size() == 1 && n != std::string_view::npos;
  }

  // One character of a value lane: `.` holds, `_` empties a copied field, `0`-`9` then `a`-`z` are 0..35;
  // in a vel lane `0`-`9` are ninths, as in a hit lane.
  void digit(const Tok& c, int r, int f, Event& e) {
    if (c.s[0] == '.') return;
    float n = 0.0f;
    if (c.s[0] != '_' && (!to_slice(c.s, n) || (f == kVel && n > 9.0f)))
      return err(c, "'" + std::string(c.s) + "' is not a value-lane step (. holds, _ empties, 0-9 then a-z for 0..35; vel takes 0-9, ninths)");
    if (!claim(e, f)) return err(c, "row " + std::to_string(r) + " of this field is already written");
    if (c.s[0] == '_') return;
    e.v[f] = n / (f == kVel ? 9.0f : 1.0f);
    e.set = static_cast<Bits>(e.set | (1u << f));
  }

  // One lane character: `.` rest, `x` hit, `1`-`9` hit at vel n/9, `0` off,
  // `_` empties a copied cell.
  void step(const Tok& c, int r, const Track& tr, Event& e) {
    const size_t kind = std::string_view(".0x123456789_").find(c.s[0]);
    if (kind == std::string_view::npos)
      return err(c, "'" + std::string(c.s) + "' is not a lane step (. rest, x hit, 1-9 hit at vel n/9, 0 off, _ empties)");
    const bool empties = c.s[0] == '_', vel = kind > 2 && !empties && has(tr, kVel);
    if (kind == 0) return;
    if (!claim(e, kNote) || (vel && !claim(e, kVel)))
      return err(c, "row " + std::to_string(r) + " of track '" + tr.name + "' is already written");
    if (empties) { e = {}; return; }
    e.line = line_;
    e.kind = kind == 1 ? Kind::Off : Kind::Hit;
    e.len = static_cast<std::int16_t>(tr.len);
    if (!vel) return;
    e.v[kVel] = static_cast<float>(kind - 2) / 9.0f;
    e.set = static_cast<Bits>(e.set | (1u << kVel));
  }

  void note(const Tok& t, const Track& tr, Event& e) {
    if (t.s == "_") { e = {}; return; }  // empties a cell that came with a copy
    e.len = static_cast<std::int16_t>(tr.len);
    e.line = line_;
    std::string_view s = t.s.substr(0, std::min(t.s.find_first_of(":@*?"), t.s.size()));
    if (!suffixes(t, s.size(), e)) return;
    head(t, s, tr, e);
    const bool hits = e.kind == Kind::Note || e.kind == Kind::Hit;
    if (e.kind != Kind::None && !hits && (e.ratchet > 1 || e.chance < 1.0f))
      err(t, "'" + std::string(t.s) + "': ratchets '*N' and chance '?P' go on notes and x, not on slurs or off");
  }

  // The note token before its suffixes.
  void head(const Tok& t, std::string_view s, const Track& tr, Event& e) {
    if (s == "off" || s == "===") { e.kind = Kind::Off; return; }
    if (s == "x") { e.kind = Kind::Hit; return; }
    const bool slur = !s.empty() && s[0] == '~';
    if (slur) s.remove_prefix(1);
    e.kind = slur ? Kind::Slur : Kind::Note;
    e.set = static_cast<Bits>(e.set | (1u << kNote));
    e.pitch = static_cast<Bits>(e.pitch | (1u << kNote));
    if (is_tone(s)) return tone(t, s, tr, kNote, e);
    if (to_value(s, e.v[kNote])) return;
    e.kind = Kind::None;
    if (t.s.find('#') != std::string_view::npos)
      return err(t, "'" + std::string(t.s) + "' is not a note (Cs4 for sharp, Bb3 for flat)");
    err(t, "'" + std::string(t.s) + "' is not a note (uppercase: C4, Cs4, Bb3), number, x, ~note, t1..t4 (with 'from'), off, _ or .");
  }

  // A note token's suffixes from `cut`, in any order: `:L` length in rows,
  // `@D` delay (a fraction of the row), `*N` ratchet hits, `?P` chance.
  bool suffixes(const Tok& t, size_t cut, Event& e) {
    while (cut < t.s.size()) {
      const size_t next = std::min(t.s.find_first_of(":@*?", cut + 1), t.s.size());
      const std::string_view arg = t.s.substr(cut + 1, next - cut - 1);
      if (!suffix(t.s[cut], arg, e)) return err(t.col + static_cast<int>(cut), bad_suffix(t.s[cut])), false;
      cut = next;
    }
    return true;
  }

  static bool suffix(char c, std::string_view arg, Event& e) {
    int n = 0;
    float v = 0.0f;
    if (c == ':') return to_int(arg, 1, kMaxLen, n) && (e.len = static_cast<std::int16_t>(n), true);
    if (c == '*') return to_int(arg, 1, kTrkMaxRatchet, e.ratchet);
    if (!to_unit(arg, v)) return false;
    if (c == '@') return v < 1.0f && (e.delay = v, true);
    return e.chance = v, true;
  }

  static std::string bad_suffix(char c) {
    if (c == ':') return "note length must be ':L' with L in 1..4096 rows (C4:2)";
    if (c == '*') return "ratchet must be '*N' with N in 1..16 hits in the row (x*3)";
    if (c == '@') return "delay must be '@D' with D a fraction of the row, 0 up to but not 1 (C4@.25)";
    return "chance must be '?P' with P in 0..1 (x?.5)";
  }

  // `t2+7` in field `f`: source tone 2 (its cva) up 7 semitones.
  void tone(const Tok& t, std::string_view s, const Track& tr, int f, Event& e) {
    const std::string name(s.substr(0, 2));
    const int k = s[1] - '0', from = (k - 1) / kTones, col = (k - 1) % kTones + 1;
    if (tr.src.empty())
      return err(t, "'" + name + "' is a chord tone, but track '" + tr.name +
                        "' has no source (declare 'track " + tr.name + " ... from <track>')");
    if (from >= static_cast<int>(tr.src.size()))
      return err(t, "'" + name + "' reads a second source; track '" + tr.name + "' has one, t1..t4 (declare 'from a,b')");
    const Track& src = tracks_[static_cast<size_t>(tr.src[static_cast<size_t>(from)])];
    const int sf = col == 1 ? kNote : col;  // t1 note, t2 cva, t3 cvb, t4 cvd
    if (!has(src, sf))
      return err(t, "'" + name + "' reads " + kFields[sf] + ", which track '" + src.name + "' does not hold");
    std::string_view off = s.substr(2);
    if (!off.empty() && off[0] == '+') off.remove_prefix(1);
    int n = 0;
    if (s.size() > 2 && !to_int(off, -48, 48, n))
      return err(t, "'" + std::string(s) + "' is not a chord tone (t1..t4 with an optional semitone offset: t1-12, t3+7)");
    e.tone[f] = static_cast<std::uint8_t>(k);
    e.v[f] = static_cast<float>(n) / 12.0f;
    e.set = static_cast<Bits>(e.set | (1u << f));
    e.pitch = static_cast<Bits>(e.pitch | (1u << f));
  }

  void value(const Tok& t, const Track& tr, int f, Event& e) {
    if (t.s == "_") return;  // empties a field that came with a copy
    if (f != kVel && is_tone(t.s)) return tone(t, t.s, tr, f, e);
    float v = 0.0f;
    const bool ramp = t.s.size() > 1 && t.s.back() == '>';
    const std::string_view s = t.s.substr(0, t.s.size() - ramp);
    if (!(f != kVel && to_slice(s, v)) && !to_value(s, v))
      return err(t, "'" + std::string(t.s) + "' is not a number or note name for " + kFields[f]);
    const Pattern& p = pats_.back();
    if (ramp) ramps_.push_back({pats_.size() - 1, static_cast<size_t>(&e - p.ev.data()), f, line_, t.col});
    // A note name in a vel slot is almost always fields written out of order.
    if (f == kVel && (std::isupper(static_cast<unsigned char>(t.s[0])) || !(v >= 0.0f && v <= 1.0f)))
      return err(t, "vel must be a number in 0..1 (a cell's values follow the track's field order)");
    e.v[f] = v;
    e.set = static_cast<Bits>(e.set | (1u << f));
    if (std::isupper(static_cast<unsigned char>(t.s[0]))) e.pitch = static_cast<Bits>(e.pitch | (1u << f));
  }

  // order <entry>...  with entry = layer[+layer...][*N], layer =
  // name[^N][>N][@R[!]][~][%N[:alt]], a group `(entry...)[^N][*N]`, or the loop mark
  // '|:'.
  void order(const std::vector<Tok>& t) {
    for (size_t i = 1; i < t.size() && out_.errors.empty(); ++i) {
      if (t[i].s == "|:") {
        if (loop_entry_ >= 0) return err(t[i], "only one loop point '|:'");
        loop_entry_ = static_cast<int>(entries_.size());
        loop_tok_ = {line_, t[i].col};
        continue;
      }
      grouped(t[i]);
    }
  }

  // An order token: an entry, with the `(` that open a group before it and
  // the `)`, `)^N` or `)*N` that close one after it.
  void grouped(Tok t) {
    while (!t.s.empty() && t.s[0] == '(') {
      open_.push_back({entries_.size(), line_, t.col});
      t = {t.s.substr(1), t.col + 1};
    }
    size_t close = std::min(t.s.find(')'), t.s.size());
    if (close > 0) entry({t.s.substr(0, close), t.col});
    while (close < t.s.size() && out_.errors.empty()) {
      const size_t next = std::min(t.s.find(')', close + 1), t.s.size());
      repeat({t.s.substr(close + 1, next - close - 1), t.col + static_cast<int>(close)});
      close = next;
    }
  }

  // Closes the innermost group; `times` is the text after its `)`.
  void repeat(const Tok& times) {
    if (open_.empty()) return err(times, "')' without a '('");
    const size_t first = open_.back().first, n = entries_.size() - first;
    open_.pop_back();
    int count = 1;
    if (n == 0) return err(times, "an empty group '()'");
    if (!group_marks(times, first, count)) return;
    if (loop_entry_ > static_cast<int>(first)) return err(times, "the loop point '|:' cannot be inside a group");
    if (n * static_cast<size_t>(count) > static_cast<size_t>(kTrkMaxRows)) return err(times, "song is longer than 65536 rows");
    for (size_t i = 0; i < n * static_cast<size_t>(count - 1); ++i) {
      entries_.push_back(Entry(entries_[first + i]));
      entry_lines_.push_back(int(entry_lines_[first + i]));
    }
  }

  // What follows a group's `)`: `*N` and `^N`, in any order. The transposition
  // adds to that of every entry from `first`, as a section's does.
  bool group_marks(const Tok& t, size_t first, int& count) {
    Spec by{t};
    for (size_t at = 0; at < t.s.size();) {
      const size_t next = std::min(t.s.find_first_of("*^", at + 1), t.s.size());
      const Tok arg{t.s.substr(at + 1, next - at - 1), t.col + static_cast<int>(at) + 2};
      if (t.s[at] == '^') transpose(arg, by);
      else if (t.s[at] != '*' || !to_int(arg.s, 1, 4096, count))
        return err(t, "a group repeats as ')*N' with N in 1..4096 and transposes as ')^N' or ')^Nd' ('(a b)^3*2')"), false;
      at = next;
    }
    for (size_t i = first; i < entries_.size(); ++i)
      for (Spec& sp : entries_[i].specs) {
        sp.outer += by.shift;
        sp.outer_steps += by.steps;
      }
    return out_.errors.empty();
  }

  void entry(const Tok& t) {
    Entry e;
    std::string_view s = t.s;
    const size_t star = s.find('*');
    if (star != std::string_view::npos) {
      if (!to_int(s.substr(star + 1), 1, 4096, e.repeat))
        return err(t.col + static_cast<int>(star), "repeat must be '*N' with N in 1..4096");
      s = s.substr(0, star);
    }
    group({s, t.col}, e.specs);
    entries_.push_back(std::move(e));
    entry_lines_.push_back(line_);
  }

  // section <name> <layers>
  void section(const std::vector<Tok>& t) {
    if (t.size() != 3) return err(t[0], "section needs a name and one layer group ('section verse a+b^2+c')");
    if (!is_name(t[1].s)) return err(t[1], "section name must be lowercase (a-z, 0-9, _)");
    if (taken(t[1])) return;
    sections_.push_back({std::string(t[1].s), {}, line_, false});
    group(t[2], sections_.back().specs);
    for (Spec& sp : sections_.back().specs) sp.in_section = true;
  }

  // Patterns and sections share one namespace.
  bool taken(const Tok& n) {
    if (find_named(pats_, n.s) < 0 && find_named(sections_, n.s) < 0) return false;
    return err(n, "duplicate name '" + std::string(n.s) + "' (patterns and sections share names)"), true;
  }

  // `a+b^2+c@8`: layers joined by '+'.
  void group(const Tok& t, std::vector<Spec>& out) {
    size_t at = 0;
    while (at <= t.s.size() && out_.errors.empty()) {
      const size_t plus = std::min(t.s.find('+', at), t.s.size());
      out.push_back(spec({t.s.substr(at, plus - at), t.col + static_cast<int>(at)}));
      at = plus + 1;
    }
  }

  // One layer: `name` with an optional `^N` transposition in semitones or
  // `^Nd` in scale steps,
  // `>N` rows later, `@R` start row, `!` solo mark, `~` free-running mark and `%N` or
  // `%N:alt`, in any order.
  Spec spec(const Tok& t) {
    size_t cut = std::min(t.s.find_first_of("^@~%!>"), t.s.size());
    Spec sp{{t.s.substr(0, cut), t.col}};
    while (cut < t.s.size() && out_.errors.empty()) {
      const size_t next = std::min(t.s.find_first_of("^@~%!>", cut + 1), t.s.size());
      const Tok arg{t.s.substr(cut + 1, next - cut - 1), t.col + static_cast<int>(cut) + 1};
      if (t.s[cut] == '@') sp.at = arg;
      else if (t.s[cut] == '~') sp.free = mark(arg, "'~' takes no value (a free-running layer is 'name~')");
      else if (t.s[cut] == '!') sp.solo = mark(arg, "'!' takes no value (a fill that silences what it covers is 'name@R!')");
      else if (t.s[cut] == '%') every(arg, sp);
      else if (t.s[cut] == '>') shifted(arg, sp);
      else transpose(arg, sp);
      cut = next;
    }
    if (sp.later && sp.at.col) err(sp.at.col - 1, "an '@' overlay starts where '@R' says; '>N' turns a looping layer (use another start row, or a 'rot N' copy)");
    return sp;
  }

  void shifted(const Tok& t, Spec& sp) {
    if (!to_int(t.s, -kTrkMaxPatternRows, kTrkMaxPatternRows, sp.later))
      err(t.col - 1, "'>N' plays a layer N rows later, wrapping round, N in -1024..1024 (riff>3, riff>-1)");
  }

  // The column of a mark that takes no value.
  int mark(const Tok& arg, const char* msg) {
    if (!arg.s.empty()) err(arg, msg);
    return arg.col - 1;
  }

  // `^N` semitones or `^Nd` scale steps; a layer may have both.
  void transpose(const Tok& t, Spec& sp) {
    const bool steps = t.s.ends_with('d');
    if (!to_int(t.s.substr(0, t.s.size() - steps), -48, 48, steps ? sp.steps : sp.shift))
      return err(t.col - 1, "transpose must be '^N' with N in -48..48 semitones, or '^Nd' scale steps");
    if (steps && keys_.empty()) err(t.col - 1, "'^Nd' moves by scale steps, so it needs a key ('key E minor' before the patterns)");
  }

  // `%N`: only on every Nth pass; `%N:alt`: pattern `alt` instead on those,
  // or silence if `alt` is `-`.
  void every(const Tok& t, Spec& sp) {
    const size_t colon = std::min(t.s.find(':'), t.s.size());
    if (!to_int(t.s.substr(0, colon), 2, 4096, sp.every))
      return err(t.col - 1, "'%N' plays a layer on every Nth pass, N in 2..4096 (fill@12%4, riff%4:back)");
    if (colon < t.s.size()) sp.alt = {t.s.substr(colon + 1), t.col + static_cast<int>(colon) + 1};
  }

  // Resolve the order list, then flatten it into song rows.
  void finish() {
    for (size_t i = 0; i < ramps_.size() && out_.errors.empty(); ++i) ramp(ramps_[i]);
    if (!out_.errors.empty()) return;
    if (!open_.empty()) {
      line_ = open_.back().line;
      return err(open_.back().col, "'(' is never closed");
    }
    if (entries_.empty()) {
      line_ = 1;
      return err(1, "no order list: nothing would play (add 'order <pattern>...')");
    }
    if (loop_entry_ == static_cast<int>(entries_.size())) {
      line_ = loop_tok_.first;
      return err(loop_tok_.second, "the loop point '|:' needs an order entry after it");
    }
    for (size_t i = 0; i < sections_.size() && out_.errors.empty(); ++i) {
      line_ = sections_[i].line;
      Entry e{sections_[i].specs, 1, {}};
      resolve(e);
    }
    for (size_t i = 0; i < entries_.size() && out_.errors.empty(); ++i) {
      line_ = entry_lines_[i];
      expand(entries_[i]);
      resolve(entries_[i]);
    }
    if (out_.errors.empty()) flatten();
    report_unused();
  }

  void report_unused() {
    for (const auto& p : pats_)
      if (!p.used) warn(p.line, "pattern '" + p.name + "' is never played");
    for (const auto& x : sections_)
      if (!x.used) warn(x.line, "section '" + x.name + "' is never played");
  }

  // Fills the rows between a ramp and the field's next value in its pattern;
  // with none there, leaves it for flatten to find in the song.
  void ramp(const Ramp& rp) {
    Pattern& p = pats_[rp.pat];
    const size_t w = p.tracks.size();
    size_t end = rp.cell + w;
    while (end < p.ev.size() && !written(p.ev[end], rp.f)) end += w;
    line_ = rp.line;
    if (end >= p.ev.size()) {
      Event& e = p.ev[rp.cell];
      e.ramp = static_cast<Bits>(e.ramp | (1u << rp.f));
      e.line = rp.line;
      e.col = rp.col;
      return;
    }
    if (p.ev[end].tone[rp.f]) return err(rp.col, "a ramp '>' glides to a number or note, not to a chord tone");
    slope(&p.ev[rp.cell], p.ev[end], w, (end - rp.cell) / w, rp.f);
  }

  // Splices each section into its layers; `verse^2` adds 2 to every one.
  void expand(Entry& e) {
    std::vector<Spec> out;
    for (const Spec& sp : e.specs) {
      const int id = find_named(sections_, sp.name.s);
      if (id < 0) {
        out.push_back(sp);
        continue;
      }
      sections_[static_cast<size_t>(id)].used = true;
      if (sp.at.col) return err(sp.at.col - 1, "a section cannot be an '@' overlay (overlay a pattern)");
      if (sp.free) return err(sp.free, "a section cannot be free-running '~' (mark its patterns 'name~' inside the section)");
      if (sp.every > 1) return err(sp.name, "a section cannot take '%' (put it on a pattern inside the section)");
      if (sp.later) return err(sp.name, "a section cannot take '>' (put it on a pattern inside the section)");
      for (Spec in : sections_[static_cast<size_t>(id)].specs) {
        in.outer += sp.shift + sp.outer;
        in.outer_steps += sp.steps + sp.outer_steps;
        in.name.col = sp.name.col;  // errors point at the section's use
        if (in.at.col) in.at.col = sp.name.col + 1;
        out.push_back(in);
      }
    }
    e.specs = std::move(out);
  }

  void resolve(Entry& e) {
    std::vector<int> owner(tracks_.size(), -1);
    for (const Spec& sp : e.specs) {
      const Tok& n = sp.name;
      const int id = find_named(pats_, n.s);
      if (id < 0) return err(n, "unknown pattern '" + std::string(n.s) + "'" + unknown(n.s));
      pats_[static_cast<size_t>(id)].used = true;
      if (sp.solo && !sp.at.col) return err(sp.solo, "'!' goes on an '@' overlay ('fill@8!')");
      Layer l{.id = id, .pat = id, .hit = id, .at = sp.free ? kFree : -1, .every = sp.every, .shift = sp.shift,
              .outer = sp.outer, .steps = sp.steps, .outer_steps = sp.outer_steps, .solo = sp.solo != 0};
      if (sp.free && !runs_free(e, sp)) return;
      if (sp.at.col ? !overlay(e, sp, l) : !(own(owner, n, id) && (sp.free || fits(e, n, id)))) return;
      e.layers.push_back(l);
      if (sp.every > 1 && !turns(e, sp, e.layers.back())) return;
      for (int* const pat : {&e.layers.back().pat, &e.layers.back().hit}) *pat = later_copy(*pat, sp.later);
    }
  }

  // The pattern `riff>3` plays: a `rot 3` copy of `id`, made once.
  int later_copy(int id, int n) {
    if (id < 0 || n == 0) return id;
    const std::string name = pats_[static_cast<size_t>(id)].name + ">" + std::to_string(n);
    if (const int had = find_named(pats_, name); had >= 0) return had;
    Pattern p = pats_[static_cast<size_t>(id)];
    settle(p);
    later(p, n);
    p.name = name;
    p.of = id;
    pats_.push_back(std::move(p));
    return static_cast<int>(pats_.size()) - 1;
  }

  // `%N`: silent between its turns, or with `:alt`, swapped for `alt` on them.
  // A section may be too short for a turn here and long enough elsewhere.
  bool turns(const Entry& e, const Spec& sp, Layer& l) {
    const Pattern& p = pats_[static_cast<size_t>(l.pat)];
    const int step = pats_[static_cast<size_t>(e.layers[0].id)].rows;
    if (l.at == -1) l.loops = (step + p.rows - 1) / p.rows;
    if (sp.every > l.loops * e.repeat && l.at != kFree && !sp.in_section)
      return err(sp.name, "'%" + std::to_string(sp.every) + "' never comes round: '" + p.name + "' plays " +
                              std::to_string(l.loops * e.repeat) + " time(s) in this entry"),
             false;
    if (!sp.alt.col) return l.pat = -1, true;
    if (sp.alt.s == "-") return l.hit = -1, true;
    l.hit = find_named(pats_, sp.alt.s);
    if (l.hit < 0) return err(sp.alt, "unknown pattern '" + std::string(sp.alt.s) + "'" + unknown(sp.alt.s)), false;
    Pattern& a = pats_[static_cast<size_t>(l.hit)];
    a.used = true;
    if (a.rows == p.rows && a.tracks == p.tracks) return l.at < 0 || whole(sp.alt, a, l.at, step);
    return err(sp.alt, "'" + a.name + "' cannot stand in for '" + p.name + "': it needs as many rows and the same tracks in the same order"), false;
  }

  // Why a layer name is not a pattern: a nested section, or a typo.
  std::string unknown(std::string_view n) const {
    if (find_named(sections_, n) >= 0) return " (a section holds patterns, not sections)";
    std::vector<std::string> names;
    for (const auto& p : pats_) names.push_back(p.name);
    for (const auto& x : sections_) names.push_back(x.name);
    return dsl::did_you_mean(n, names);
  }

  // Claims pattern `id`'s tracks for a looping layer.
  bool own(std::vector<int>& owner, const Tok& n, int id) {
    for (int tr : pats_[static_cast<size_t>(id)].tracks) {
      int& o = owner[static_cast<size_t>(tr)];
      if (o >= 0)
        return err(n, "layers '" + pats_[static_cast<size_t>(o)].name + "' and '" + std::string(n.s) +
                          "' both write track '" + tracks_[static_cast<size_t>(tr)].name +
                          "' (only an '@' overlay may share tracks)"),
               false;
      o = id;
    }
    return true;
  }

  // A looping layer longer than the step would lose its tail unheard.
  bool fits(const Entry& e, const Tok& n, int id) {
    if (e.layers.empty()) return true;
    const Pattern &first = pats_[static_cast<size_t>(e.layers[0].id)], &p = pats_[static_cast<size_t>(id)];
    if (p.rows <= first.rows) return true;
    return err(n, "layer '" + p.name + "' (" + std::to_string(p.rows) + " rows) is longer than the step (" +
                      std::to_string(first.rows) + " rows, set by '" + first.name +
                      "'); list the longest layer first"),
           false;
  }

  // `name~` loops on the song row, so it may outlast the step; it cannot set
  // the step's length or be a one-shot.
  bool runs_free(const Entry& e, const Spec& sp) {
    if (sp.at.col) return err(sp.free, "a layer is either free-running '~' or a one-shot '@' overlay, not both"), false;
    if (!e.layers.empty()) return true;
    return err(sp.free, "the first layer sets the step length; put a free-running '~' layer after it"), false;
  }

  // `name@R`: plays once from row R of the step, over the layers before it.
  bool overlay(const Entry& e, const Spec& sp, Layer& l) {
    if (e.layers.empty())
      return err(sp.at.col - 1, "the first layer sets the step length; put an '@' overlay after it"), false;
    const Pattern& first = pats_[static_cast<size_t>(e.layers[0].id)];
    if (!to_row(sp.at, first, l.at)) return false;
    if (l.at < first.rows) return whole(sp.name, pats_[static_cast<size_t>(l.id)], l.at, first.rows);
    return err(sp.at, "overlay start " + std::to_string(l.at) + " is past the step's end ('" + first.name +
                          "' has " + std::to_string(first.rows) + " rows: 0.." + std::to_string(first.rows - 1) + ")"),
           false;
  }

  // An overlay from row `at` may not lose notes past the step's `rows`;
  // empty rows may hang over.
  bool whole(const Tok& n, const Pattern& p, int at, int rows) {
    for (int r = std::min(rows - at, p.rows); r < p.rows; ++r)
      for (size_t c = 0; c < p.tracks.size(); ++c)
        if (!blank(p.ev[static_cast<size_t>(r) * p.tracks.size() + c]))
          return err(n, "overlay '" + p.name + "' runs past the step's end: its rows from " + std::to_string(rows - at) +
                            " would be cut (the step has " + std::to_string(rows) + " rows and it starts on " + std::to_string(at) +
                            "); start it earlier, or split it with 'rows A..B' and play the rest in the next step"),
                 false;
    return true;
  }

  // A row position written in pattern `p`'s terms; `more` ends the error for
  // one that is not there.
  bool to_row(const Tok& t, const Pattern& p, int& out, const std::string& more = "") {
    const size_t colon = t.s.find(':');
    if (colon == std::string_view::npos)
      return to_int(t.s, 0, 1 << 30, out) || (err(t, "row number must be a decimal integer or bar:row"), false);
    if (p.bars.empty())
      return err(t, "'" + std::string(t.s) + "' is bar:row, but pattern '" + p.name +
                        "' has no bars (declare 'pattern " + p.name + " BARSxROWS', e.g. 4x16)"),
             false;
    int b = 0, r = 0;
    const int bars = static_cast<int>(p.bars.size());
    const bool bar = to_int(t.s.substr(0, colon), 1, bars, b);
    const int rows = p.bars[bar ? static_cast<size_t>(b) - 1 : 0];
    if (bar && to_int(t.s.substr(colon + 1), 0, rows - 1, r))
      return out = std::accumulate(p.bars.begin(), p.bars.begin() + b - 1, r), true;
    return err(t, "'" + std::string(t.s) + "' is not a bar:row of pattern '" + p.name + "' (bars 1.." + std::to_string(bars) +
                      ", rows 0.." + std::to_string(rows - 1) + ")" + more),
           false;
  }

  // A pattern's length: `64` rows, `4x16` bars of rows, or bars of several
  // sizes joined by '+' (`3x14+18`).
  bool size(const Tok& t, Pattern& p) {
    const bool barred = t.s.find_first_of("x+") != std::string_view::npos;
    for (size_t at = 0; at <= t.s.size();) {
      const std::string_view term = t.s.substr(at, std::min(t.s.find('+', at), t.s.size()) - at);
      const size_t x = term.find('x');
      int bars = 1, rows = 0;
      const bool ok = (x == std::string_view::npos || to_int(term.substr(0, x), 1, kTrkMaxPatternRows, bars)) &&
                      to_int(term.substr(x + 1), 1, kTrkMaxPatternRows, rows);  // npos + 1: the whole term
      if (!ok || (p.rows += bars * rows) > kTrkMaxPatternRows)
        return err(t, "row count must be an integer in 1..1024, or bars BARSxROWS (4x16, 3x14+18) of at most 1024 rows"), false;
      if (barred) p.bars.insert(p.bars.end(), static_cast<size_t>(bars), rows);
      at += term.size() + 1;
    }
    return true;
  }

  void flatten() {
    TrkSong& song = out_.song;
    song.tracks = static_cast<int>(tracks_.size());
    long total = 0;
    for (size_t i = 0; i < entries_.size(); ++i) {
      if (static_cast<int>(i) == loop_entry_) song.loop = song.steps();
      const Entry& e = entries_[i];
      for (int k = 0; k < e.repeat; ++k) {
        song.step_start.push_back(static_cast<int>(total));
        const int id = playing(e.layers[0], k), of = id < 0 ? e.layers[0].id : pats_[static_cast<size_t>(id)].of;
        song.step_pattern.push_back(of < 0 ? id : of);
        total += pats_[static_cast<size_t>(e.layers[0].id)].rows;
        if (total > kTrkMaxRows) {
          line_ = entry_lines_[i];
          return err(e.specs[0].name.col, "song is longer than 65536 rows");
        }
      }
    }
    song.step_start.push_back(static_cast<int>(total));
    if (song.loop >= 0 && !loops_whole(total - song.step_start[static_cast<size_t>(song.loop)])) return;
    song.rows.resize(static_cast<size_t>(total) * tracks_.size());
    std::vector<Cue> cue(song.rows.size());
    int row = 0;
    for (const Entry& e : entries_)
      for (int k = 0; k < e.repeat; ++k) row = play(e, k, row, cue);
    // Track by track: a chord tone reads its source's finished rows.
    for (size_t tr = 0; tr < tracks_.size() && out_.errors.empty(); ++tr) {
      Voice v;
      for (row = 0; row < song.length(); ++row) tick(tr, cue[cell_at(row, tr)], row, v);
      leave(tr, v, true);
      untuned(tracks_[tr], v);
    }
  }
  size_t cell_at(int row, size_t tr) const { return static_cast<size_t>(row) * tracks_.size() + tr; }

  // A free layer's phase is the song row, and the loop jumps back `span`
  // rows, so the looped span must be whole cycles of every free layer in it.
  bool loops_whole(long span) {
    for (size_t i = static_cast<size_t>(loop_entry_); i < entries_.size(); ++i)
      for (size_t j = 0; j < entries_[i].layers.size(); ++j) {
        const Pattern& p = pats_[static_cast<size_t>(entries_[i].layers[j].id)];
        if (entries_[i].layers[j].at != kFree || span % p.rows == 0) continue;
        line_ = entry_lines_[i];
        const std::string n = std::to_string(p.rows), sp = std::to_string(span);
        return err(entries_[i].specs[j].name,
                   "free-running layer '" + p.name + "' (" + n + " rows) would jump phase at the loop: the span from '|:' to the end is " +
                       sp + " rows, not a multiple of " + n + "; make the looped span a multiple of " + n +
                       " rows, or the layer a length that divides " + sp),
               false;
      }
    return true;
  }

  // Finds what each track plays on one step's rows (the entry's repeat
  // `rep`) from song row `row`; returns the next step's row.
  int play(const Entry& e, int rep, int row, std::vector<Cue>& cue) const {
    const int len = pats_[static_cast<size_t>(e.layers[0].id)].rows;
    for (int r = 0; r < len; ++r, ++row)
      for (const Layer& l : e.layers) cues(l, rep, l.at == kFree ? row : r, &cue[cell_at(row, 0)]);
    return row;
  }

  // What layer `l` plays on step row `r` (song row, if free), per track, when
  // its entry is on repeat `rep`.
  // An overlay plays only within its span, and only its non-empty events
  // unless it is solo.
  void cues(const Layer& l, int rep, int r, Cue* cue) const {
    const int rows = pats_[static_cast<size_t>(l.id)].rows;
    const int pass = l.at == kFree ? r / rows : l.at < 0 ? rep * l.loops + r / rows : rep;
    const int id = playing(l, pass);
    if (id < 0) return;
    const Pattern& p = pats_[static_cast<size_t>(id)];
    const int pr = l.at < 0 ? r % p.rows : r - l.at;
    if (pr < 0 || pr >= p.rows) return;
    const size_t base = static_cast<size_t>(pr) * p.tracks.size();
    for (size_t c = 0; c < p.tracks.size(); ++c) {
      const Event& ev = p.ev[base + c];
      if (l.at < 0 || l.solo || !blank(ev)) cue[p.tracks[c]] = {&ev, &l, p.key, id};
    }
  }

  // Track `tr` on song row `row`: a note whose length ran out ends, then
  // the row's event applies.
  void tick(size_t tr, const Cue& c, int row, Voice& v) {
    v.s.retrig = false;
    v.s.delay = 0.0f;
    v.s.ratchet = 1;
    v.s.chance = 1.0f;
    if (v.off_at == row) v.s.on = false;
    if (c.e) {
      blind(*c.e, v);
      leave(tr, v, false);
      v.pat = c.pat;
      apply(c, tones(tr, row), v.s);
      glide(tr, *c.e, row, v);
      if (c.e->kind != Kind::None) {
        v.off_at = c.e->kind != Kind::Off && c.e->len > 0 ? row + c.e->len : -1;
        v.pitched = c.e->kind != Kind::Hit;
      }
    } else if (v.s.on && v.off_at < 0 && v.pitched) {
      ++v.rings;
    }
    out_.song.rows[cell_at(row, tr)] = v.s;
  }

  // Reports what track `tr` left hanging when a pattern takes it up again,
  // and at the song's end (`last`) a ramp that never found its next value.
  void leave(size_t tr, Voice& v, bool last) {
    if (v.rings >= kRingRows && !pats_[static_cast<size_t>(v.pat)].rang) {
      Pattern& p = pats_[static_cast<size_t>(v.pat)];
      p.rang = true;
      warn(p.line, "the last note of '" + p.name + "' on track '" + tracks_[tr].name + "' has no length and rings on for " +
                       std::to_string(v.rings) + " rows after the pattern stops (end it with 'off' or a length: C4:4, 'len 4')");
    }
    v.rings = 0;
    for (int f = kVel; f < kFieldCount && last; ++f)
      if (const Event* e = v.glide[f].e) {
        line_ = e->line;
        err(e->col, std::string("a ramp '>' glides to the next number or note written in its ") + kFields[f] + " field; none follows");
      }
  }

  // Notes an `x` that comes before any pitch of track `tr`.
  static void blind(const Event& e, Voice& v) {
    if (e.set & (1u << kNote)) v.tuned = true;
    else if (e.kind == Kind::Hit && !v.tuned && !v.blind) v.blind = e.line;
  }
  // Reports it at the song's end if the track has pitches; drums never do.
  void untuned(const Track& t, const Voice& v) {
    if (v.blind && (v.tuned || !t.src.empty()))
      warn(v.blind, "'x' on track '" + t.name + "' sounds before any pitch is written there, so it plays A3 (write the first note as a pitch: C3, or t1 with 'from')");
  }

  // Closes track `tr`'s open ramps on the values event `e` writes on `row`,
  // and opens those it starts.
  void glide(size_t tr, const Event& e, int row, Voice& v) {
    for (int f = kVel; f < kFieldCount; ++f) {
      if (!written(e, f)) continue;
      Glide& g = v.glide[f];
      const float to = field_of(v.s, f);
      for (int r = g.row + 1; g.e && r < row; ++r) {
        const float from = field_of(out_.song.rows[cell_at(g.row, tr)], f);
        field_of(out_.song.rows[cell_at(r, tr)], f) = from + (to - from) * static_cast<float>(r - g.row) / static_cast<float>(row - g.row);
      }
      g = {(e.ramp >> f) & 1u ? &e : nullptr, row};
    }
  }

  // What `t1`..`t8` read on `row` for track `tr`: [0] is 0, for no tone.
  std::array<float, 2 * kTones + 1> tones(size_t tr, int row) const {
    std::array<float, 2 * kTones + 1> t{};
    size_t at = 1;
    for (const int src : tracks_[tr].src) {
      const TrkRow& s = out_.song.rows[cell_at(row, static_cast<size_t>(src))];
      for (const float v : {s.voct, s.cva, s.cvb, s.cvd}) t[at++] = v;
    }
    return t;
  }

  // The layer's `^N` shifts the note and the cv values written as pitches;
  // chord tones add to the source track's resolved values on this row, so
  // an enclosing section's `^N` (already in the source) skips them.
  // Scale steps count in the key as written, before any semitone shift, so
  // a section's key change carries its scale along.
  void apply(const Cue& c, const std::array<float, 2 * kTones + 1>& tones, TrkRow& s) const {
    const Event& e = *c.e;
    const Layer& l = *c.l;
    const float own = static_cast<float>(l.shift) / 12.0f, all = own + static_cast<float>(l.outer) / 12.0f;
    const auto up = [&](int f, float v) {
      if (!((e.pitch >> f) & 1u)) return 0.0f;
      const int steps = l.steps + (e.tone[f] ? 0 : l.outer_steps);
      const float base = e.tone[f] ? v - (all - own) : v;
      return (e.tone[f] ? own : all) + (steps ? scale_move(base, steps, keys_[static_cast<size_t>(c.key)]) : 0.0f);
    };
    const auto val = [&](int f) {
      const float v = tones[e.tone[f]] + e.v[f];
      return v + up(f, v);
    };
    if (e.kind == Kind::Note || e.kind == Kind::Slur) s.voct = val(kNote);
    if (sounds(e)) s.slide = e.kind == Kind::Slur;
    s.retrig = e.kind == Kind::Note || e.kind == Kind::Hit;
    if (e.kind != Kind::None) {
      s.on = e.kind != Kind::Off;
      s.delay = e.delay;
      s.ratchet = e.ratchet;
      s.chance = e.chance;
    }
    if (e.set & (1u << kVel)) s.vel = e.v[kVel];
    for (int f = kCva; f < kFieldCount; ++f)
      if (e.set & (1u << f)) field_of(s, f) = val(f);
  }

  static std::string field_list(const Track& t) {
    std::vector<std::string> names;
    for (int f : t.fields) names.emplace_back(kFields[f]);
    return dsl::join(names);
  }

  TrkParse out_;
  int line_ = 0, next_row_ = 0, loop_entry_ = -1;
  std::pair<int, int> loop_tok_{0, 0};
  struct Open { size_t first; int line, col; };
  std::vector<Open> open_;  // the order list's unclosed groups
  std::vector<Track> tracks_;
  std::vector<Key> keys_;
  std::vector<Pattern> pats_;
  std::vector<Entry> entries_;
  std::vector<int> entry_lines_;
  std::vector<Section> sections_;
  std::vector<Ramp> ramps_;
};

}  // namespace

TrkParse parse_trk(std::string_view text) { return Parser().run(text); }

}  // namespace ms::io

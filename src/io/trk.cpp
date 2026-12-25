#include "io/trk.h"
// Layout conventions borrowed from tracker text formats (concept only, see
// docs/attribution.md): `|`-prefixed cells from the OpenMPT/ModPlug pattern
// clipboard with dotted empty fields, `---`/`===` (tracker folklore, source
// unresolved), and the order list with a restart position. The `@D`, `*N`
// and `?P` note suffixes echo tracker delay/retrigger/maybe effects (concept
// only, source unresolved).
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <set>
#include <string>
#include <utility>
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
// `late`: rows everything on the track sounds late; negative is early.
struct Track { std::string name; std::vector<int> fields; float len = 0.0f; std::vector<int> src = {}; float late = 0.0f; int line = 0; };

bool has(const Track& t, int f) { return std::count(t.fields.begin(), t.fields.end(), f) > 0; }

// `t1`..`t8`, optionally offset: a chord tone of a source track. `n1`..`n8`:
// the same of its next chord. Bare `t` or `n`: the first source's whole chord.
bool is_tone(std::string_view s) {
  return !s.empty() && (s[0] == 't' || s[0] == 'n') &&
         (s.size() == 1 || std::string_view("12345678+-").find(s[1]) != std::string_view::npos);
}
// What the tone codes 1.. of `Event::tone` read on a row; [0] is 0, for none.
using Tones = std::array<float, 4 * kTones + 1>;
// One cell as written: a note event plus the value fields it sets (bit f of
// `set` for v[f]); bit f of `pitch` marks a cv value written as a note name,
// which an order-list `^N` transposes along with the note. `len` is the
// note's length in rows (`C4:3`, else the track's); 0 holds. `tone[f]` 1..8
// (`t`) or 9..16 (`n`, the next chord's) makes v[f] an offset from a source
// track's note, cva, cvb or cvd.
// `delay`, `ratchet` and `chance` are the note's `@D`, `*N` and `?P`.
// `acc[f]`: how a pitch was written, -1 with an `s`, 1 with a `b`, else 0.
// `tuplet` holds the notes of `C4,D4,E4`, spread over `len`; v[kNote] is then
// the last pitch among them, the one held after it.
// Bit f of `copied`: the field came with a copied pattern, so a cell written
// here may replace it. Bit f of `ramp`: v[f] glides to the song's next value;
// of `slope`: it is one row of a ramp that goes on to the next row's value.
struct Event {
  Kind kind = Kind::None;
  Bits set = 0, pitch = 0, copied = 0, ramp = 0, slope = 0;
  float len = 0.0f;
  std::uint8_t tone[kFieldCount] = {};
  std::int8_t acc[kFieldCount] = {};
  float v[kFieldCount] = {};
  float delay = 0.0f, chance = 1.0f;
  int ratchet = 1;
  int line = 0, col = 0;  // the cell's; with a ramp, the last ramp's
  Tok word{{}, 0};        // the note as written, and its line, for warnings
  int word_line = 0;
  std::vector<Event> tuplet = {};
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
    to.acc[f] = from.acc[f];
    to.set = static_cast<Bits>(to.set | bit);
    to.pitch = static_cast<Bits>((to.pitch & ~bit) | (from.pitch & bit));
  }
}

// Turns a tuplet round: each note keeps the parts it holds (`C4,.`), and a
// slur still joins the same two. `slurred`: the first note is joined on.
void flip(std::vector<Event>& t, bool slurred) {
  std::reverse(t.begin(), t.end());
  for (auto i = t.begin(); i != t.end();) {
    const auto e = std::find_if(i, t.end(), [](const Event& x) { return x.kind != Kind::None; });
    if (e == t.end()) return;
    const bool was = e->kind == Kind::Slur;
    if (sounds(*e)) e->kind = slurred ? Kind::Slur : attack(*e);
    slurred = was;
    std::rotate(i, e, e + 1);
    i = e + 1;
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
  bool moved = false;     // some layer transposes it
  bool cut = false, led = false;  // a pickup that fell before the song, or sounded whole
  int up = 0;             // semitones its `^N`s moved it from that key
  int of = -1;            // the pattern this is a `name>N` of; -1: written in the file
};
// `key E minor`: the root in semitones from A, and the scale's semitones
// above it, rising from 0.
struct Key { int root = 0; std::vector<int> scale; };
struct Scale { std::string_view name, semis; };
const std::vector<Scale> kScales = {
    {"major", "0 2 4 5 7 9 11"},      {"minor", "0 2 3 5 7 8 10"},  {"dorian", "0 2 3 5 7 9 10"},
    {"phrygian", "0 1 3 5 7 8 10"},   {"lydian", "0 2 4 6 7 9 11"}, {"mixolydian", "0 2 4 5 7 9 10"},
    {"locrian", "0 1 3 5 6 8 10"}};

// Chord names, in semitones above the root. A track holds four notes, so
// larger chords leave out the fifth.
struct Chord { std::string_view name; std::vector<int> semis; };
const std::vector<Chord> kChords = {
    {"maj", {0, 4, 7}},          {"m", {0, 3, 7}},          {"dim", {0, 3, 6}},      {"aug", {0, 4, 8}},
    {"sus2", {0, 2, 7}},         {"sus4", {0, 5, 7}},       {"pow", {0, 7}},         {"maj6", {0, 4, 7, 9}},
    {"m6", {0, 3, 7, 9}},        {"dom7", {0, 4, 7, 10}},   {"maj7", {0, 4, 7, 11}}, {"m7", {0, 3, 7, 10}},
    {"mmaj7", {0, 3, 7, 11}},    {"m7b5", {0, 3, 6, 10}},   {"dim7", {0, 3, 6, 9}},  {"dom7sus4", {0, 5, 7, 10}},
    {"dom7b9", {0, 4, 10, 13}},  {"dom7s9", {0, 4, 10, 15}}, {"add9", {0, 4, 7, 14}}, {"dom9", {0, 4, 10, 14}},
    {"maj9", {0, 4, 11, 14}},    {"m9", {0, 3, 10, 14}},    {"dom13", {0, 4, 10, 21}}};

int floor_div(int a, int b) { return (a - ((a % b) + b) % b) / b; }

// Where pitch `v` (v/oct) sits in the scale of `k`, counted in its notes from
// the root; a semitone between two of them counts as the lower. Cents round
// away, so a note tuned a little flat is still that note.
int degree_of(float v, const Key& k) {
  const int semi = static_cast<int>(std::floor(v * 12.0f + 0.51f)) - k.root;  // .01: rounding
  const int octave = floor_div(semi, 12);
  const auto above = std::upper_bound(k.scale.begin(), k.scale.end(), semi - 12 * octave);
  return octave * static_cast<int>(k.scale.size()) + static_cast<int>(above - k.scale.begin()) - 1;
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
// Whether pitch `v` is spelled with a flat in key `k` moved up `shift`
// semitones: a sharp up to eight fifths above the root of the major key (of
// the relative one if `k` is minor), else a flat. So C major and A minor
// have Fs Cs Gs but Bb Eb, and D minor has Bb and Cs.
bool flat_in(float v, const Key& k, int shift) {
  const auto fifths = [](int semi, int from) { return (semi - 3) * 7 - 12 * floor_div((semi - 3) * 7 - from, 12); };  // from C
  const int minor = static_cast<int>(std::count(k.scale.begin(), k.scale.end(), 3));
  return fifths(static_cast<int>(std::lround(v * 12.0f)), 0) > fifths(k.root + 3 * minor + shift, -5) + 8;
}
// A layer as written in the order list (`name^N`), then resolved.
// `steps` is `^Nd` (scale steps; `outer_steps` a section's).
// `at` is the `@R` text (col 0: none). `outer` is a section's `^N`, which
// moves written pitches but not chord tones: those follow their source.
// `free` is the column of a `~` (0: none), `enter` its `N`, `solo` the column
// of a `!`. A group's `)^N` counts as a section's. `every` and `alt` are
// `%N:alt`.
struct Spec {
  Tok name;
  int shift = 0;
  Tok at{{}, 0};
  int outer = 0, free = 0, every = 1;
  Tok alt{{}, 0};
  bool in_section = false;
  int steps = 0, outer_steps = 0, solo = 0;
  Tok enter{{}, 0};
  int later = 0;  // `>N`
};
// `at`: the step row a one-shot overlay starts on; -1 loops within the
// step; kFree loops on the song row, so its phase carries across steps.
// `id` is the pattern it names. On its every `every`th pass it plays pattern
// `hit`, on the others `pat`; -1 is silence. `loops`: its passes per step.
// `solo`: an overlay that silences the layers under it for its length.
// `lead`: a pickup overlay starts this many rows before row `at` (0).
// `enter`: the row a `~N` layer comes in on (-1: none); a free layer plays
// row (song row + `phase`) of its loop.
constexpr int kFree = -2;
struct Layer {
  int id = 0, pat = 0, hit = 0;
  int at = -1, every = 1, loops = 1;
  int shift = 0, outer = 0, steps = 0, outer_steps = 0;
  bool solo = false;
  int lead = 0, enter = -1, phase = 0;
};
int playing(const Layer& l, int pass) { return (pass + 1) % l.every == 0 ? l.hit : l.pat; }
// `sections`: those it names, as `verse: `.
struct Entry { std::vector<Spec> specs; int repeat = 1; std::vector<Layer> layers; std::string sections = {}; };
// `section <name> <layers>`: a named layer group for the order list.
struct Section { std::string name; std::vector<Spec> specs; int line = 0; bool used = false; };
// A `.2>` ramp: field `f` of cell `cell` (row * width + column) in pattern
// `pat` glides to the field's next value; line/col locate the token.
struct Ramp { size_t pat, cell; int f, line, col; };
// The event a track plays on one row, and the layer and key it comes from.
struct Cue { const Event* e = nullptr; const Layer* l = nullptr; int key = -1; int pat = -1; };
// An overlay's event on song row `row`; no event: a solo overlay mutes the
// track there. `end`: the row after the overlay's last. `first`: a solo
// starts here, so what sounds under it ends.
struct Over { int row, end; bool first; Cue c; };
// What is heard on one row: the overlays from `live` to `end`, over the lower
// layers' event unless `drop`; `set` is the fields those overlays write.
struct Stack { size_t live, end; bool drop = false; Bits set = 0; };
// A ramp still looking for its next value: where it started (null: none).
struct Glide { const Event* e = nullptr; int row = 0; };
// A hit still to come from the note on song row `row`.
constexpr double kSame = 1e-4;  // rows: two times closer than this are one, whatever the rounding
struct Tail { int row; TrkHit h; double t() const { return row + static_cast<double>(h.time()); } };
// A track's state while flattening: the row so far, what its sounding note
// has yet to do (in time order), when its last change landed, open ramps per field, the last
// cue, the one that started the note, and for how many rows the note has been
// held since the last cue. `holds`: an `x` here is no plain drum hit. `cell`:
// how the values were written, `below` those of the lower layers alone.
// Bit f of `names`: the field holds a pitch. `stale`: a chord note left over
// from an earlier chord has been reported.
// Bit f of `held`: field f holds an overlay's value, not the lower layers';
// their notes take it back from row `until[f]` on. `low` is the pitch those
// layers held a row ago. `at` is the track's next overlay event.
struct Voice {
  TrkRow s;
  std::vector<Tail> tail = {};
  double last = -1.0;
  Glide glide[kFieldCount] = {};
  Cue cue = {}, note = {};
  int rings = 0;
  bool holds = false;
  TrkCell cell = {}, below = {};
  Bits names = 0;
  bool stale = false;
  Bits held = 0;
  int until[kFieldCount] = {};
  float low = 0.0f;
  size_t at = 0;
  bool tuned = false;  // a pitch has been heard
  int blind = 0;       // the line of an `x` heard before that (0: none)
};
float& field_of(TrkRow& s, int f) {
  float* const v[kFieldCount] = {&s.voct, &s.vel, &s.cva, &s.cvb, &s.cvd, &s.cve, &s.cvf, &s.cvg, &s.cvh};
  return *v[f];
}
// Whether two rows hold different chords, by more than rounding (1e-4: a
// tenth of a cent).
bool differ(const TrkRow& x, const TrkRow& y) {
  return std::max({std::abs(x.voct - y.voct), std::abs(x.cva - y.cva), std::abs(x.cvb - y.cvb), std::abs(x.cvd - y.cvd)}) > 1e-4f;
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
  for (const auto& x : items) names.emplace_back(x.name);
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

// A pitch offset in octaves, up to four: semitones `+7`, cents `-14c` or a
// frequency ratio `+5/4` (`-3/2`: that far below).
bool to_offset(std::string_view s, float& out) {
  if (s.size() < 2 || (s[0] != '+' && s[0] != '-') || !std::isdigit(static_cast<unsigned char>(s[1]))) return false;
  const float sign = s[0] == '-' ? -1.0f : 1.0f;
  s.remove_prefix(1);
  const size_t slash = s.find('/');
  int a = 0, b = 0;
  double cents = 0.0;
  if (slash != std::string_view::npos) {
    if (!to_int(s.substr(0, slash), 1, 65536, a) || !to_int(s.substr(slash + 1), 1, 65536, b)) return false;
    out = sign * std::log2(static_cast<float>(a) / static_cast<float>(b));
  } else if (s.back() == 'c') {
    if (dsl::scan_number(s, cents) != s.size() - 1) return false;
    out = sign * static_cast<float>(cents / 1200.0);
  } else {
    if (!to_int(s, 0, 48, a)) return false;
    out = sign * (static_cast<float>(a) / 12.0f);
  }
  return std::abs(out) <= 4.0f;
}

// A note name (always v/oct here), optionally offset, or a finite number
// within +/-1e6.
bool to_value(std::string_view s, float& out) {
  double d = 0.0;
  if (!s.empty() && s[0] >= 'A' && s[0] <= 'G') {
    const size_t cut = std::min(s.find_first_of("+-"), s.size());
    const std::string v(s.substr(0, cut));
    float off = 0.0f;
    if (!dsl::note_num(v.back() == 'v' ? v : v + "v", d) || (cut < s.size() && !to_offset(s.substr(cut), off))) return false;
    out = static_cast<float>(d) + off;
    return true;
  }
  const size_t n = dsl::scan_number(s, d);
  if (n == 0 || n != s.size() || !std::isfinite(d) || std::abs(d) > 1e6) return false;
  out = static_cast<float>(d);
  return true;
}

// The part of `s` after a note name that starts it (`m7` of `D3m7`), and that
// note's pitch; empty if `s` is not of that form.
std::string_view chord_part(std::string_view s, float& root) {
  const size_t cut = std::min(s.find_first_of("0123456789"), s.size()) + 1;
  if (cut >= s.size() || s[cut] == '+' || s[cut] == '-' || !std::isupper(static_cast<unsigned char>(s[0]))) return {};
  return to_value(s.substr(0, cut), root) ? s.substr(cut) : std::string_view{};
}

// The chord name that `n` is another way to write: `min7` m7, `M7` maj7, `7`
// dom7, `6` maj6; `n` itself if it is one, empty if neither.
std::string chord_alias(std::string_view n) {
  constexpr std::pair<std::string_view, const char*> kAlso[] = {{"", ""}, {"min", "m"}, {"M", "maj"}, {"", "dom"}, {"", "maj"}, {"5", "pow"}};
  for (const auto& [also, name] : kAlso)
    if (const std::string x = name + std::string(n.substr(std::min(also.size(), n.size()))); n.starts_with(also) && find_named(kChords, x) >= 0)
      return x;
  return {};
}

// The note, or note and chord name, that `s` is a common misspelling of:
// `c4`, `C#4`, `C-4`, `E♭3m7`, `Dm7` (no octave: 3). Empty if none.
std::string respelled(std::string_view s) {
  constexpr std::pair<std::string_view, const char*> kSigns[] = {{"♯", "s"}, {"#", "s"}, {"♭", "b"}};
  std::string n(s);
  for (const auto& [sign, letter] : kSigns)
    if (const size_t at = n.find(sign); at != std::string::npos) n.replace(at, sign.size(), letter);
  if (n.empty() || !std::isalpha(static_cast<unsigned char>(n[0]))) return {};
  if (const size_t dash = n.find('-'); dash < 3 && !std::isdigit(static_cast<unsigned char>(n[dash - 1]))) n.erase(dash, 1);
  n[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(n[0])));
  float v = 0.0f;
  for (const size_t octave : {size_t{0}, size_t{1}, size_t{2}}) {
    std::string x = n;
    if (octave) x.insert(std::min(octave, n.size()), "3");
    if (to_value(x, v)) return x;
    const std::string_view name = chord_part(x, v);
    if (const std::string known = chord_alias(name); !name.empty() && !known.empty()) return x.substr(0, x.size() - name.size()) + known;
  }
  return {};
}

// What is wrong with a token that starts in a way people write by mistake.
using Hints = std::initializer_list<std::pair<std::string_view, const char*>>;
std::string hint_at(std::string_view s, Hints hints) {
  for (const auto& [start, hint] : hints)
    if (s.starts_with(start)) return hint;
  return {};
}

// A plain number (no note name) in 0..1.
bool to_unit(std::string_view s, float& out) {
  return !s.empty() && !std::isupper(static_cast<unsigned char>(s[0])) && to_value(s, out) && out >= 0.0f && out <= 1.0f;
}

// A note length in rows: a plain number over 0.
bool to_len(std::string_view s, float& out) {
  return !s.empty() && !std::isupper(static_cast<unsigned char>(s[0])) && to_value(s, out) && out > 0.0f && out <= kMaxLen;
}

// Less than a row either way: a plain number.
bool to_late(std::string_view s, float& out) {
  return !s.empty() && !std::isupper(static_cast<unsigned char>(s[0])) && to_value(s, out) && std::abs(out) < 1.0f;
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
    for (const auto& t : tracks_) {
      out_.track_names.push_back(t.name);
      auto& fields = out_.track_fields.emplace_back();
      for (int f : t.fields) fields.emplace_back(kFields[f]);
      out_.track_lines.push_back(t.line);
      for (int id : t.src) out_.sources.insert(tracks_[static_cast<size_t>(id)].name);
    }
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
    for (const Tok& x : t)
      if (const size_t at = x.s.find("\xC2\xA0"); at != std::string_view::npos)
        return err(x.col + static_cast<int>(at), "a no-break space here (it looks like a space but is not one); type a plain space");
    for (const auto& [name, fn] : kDirectives)
      if (w == name) return (this->*fn)(t);
    if (w == "|" || std::isdigit(static_cast<unsigned char>(w[0]))) return row(t);
    err(t[0], "unknown directive '" + std::string(w) +
              "' (directives: track, key, pattern, lane, section, order; rows start with '|' or a row number)" + stray(w));
  }

  // What a line that starts with `w`, no directive, was likely meant as.
  std::string stray(std::string_view w) const {
    if (find_named(tracks_, w) >= 0) return " (a lane is 'lane " + std::string(w) + " x...x...')";
    if (const std::string why = hint_at(w, {{"\xEF\xBB\xBF", " (the file starts with an invisible byte order mark; save it as UTF-8 without one)"},
                                            {"//", " (comments start with '#')"}, {"--", " (comments start with '#')"}, {";", " (comments start with '#')"},
                                            {"tempo", " (a song has no tempo: the patch's clock sets it)"}, {"bpm", " (a song has no tempo: the patch's clock sets it)"}});
        !why.empty())
      return why;
    return dsl::did_you_mean(w, {"track", "key", "pattern", "lane", "section", "order"});
  }

  // Whether `t` can name a `what` (a track, pattern or section).
  bool named(const Tok& t, const std::string& what) {
    if (is_name(t.s)) return true;
    std::string like;
    for (const char c : t.s.substr(0, t.s.find_last_not_of(":,") + 1))
      like += c == '-' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return err(t, what + " name must be lowercase (a-z, 0-9, _) and start with a letter, not '" + std::string(t.s) + "'" +
                      (is_name(like) ? " (did you mean '" + like + "'?)" : "")),
           false;
  }
  // ` hint` for name `n`, unless it is several run together with commas.
  static std::string or_commas(std::string_view n, std::string hint) {
    return n.find(',') == std::string_view::npos ? hint : " (separate names with spaces, not commas)";
  }

  // track <name> <field>... [len <rows>] [late <rows>] [from <track>]
  void track(const std::vector<Tok>& t) {
    if (!pats_.empty()) return err(t[0], "tracks are declared before the first pattern");
    if (tracks_.size() == kTrkTracks) return err(t[0], "at most " + std::to_string(kTrkTracks) + " tracks");
    if (t.size() < 3) return err(t[0], std::string("track needs a name and fields (") + kFieldNames + ")");
    if (!named(t[1], "track")) return;
    if (find_named(tracks_, t[1].s) >= 0) return err(t[1], "duplicate track '" + std::string(t[1].s) + "'");
    Track tr{std::string(t[1].s), {}};
    for (size_t i = 2; i < t.size() && out_.errors.empty(); ++i) {
      if (t[i].s == "len" || t[i].s == "late" || t[i].s == "from") {
        option(t, i++, tr);
        continue;
      }
      const auto* f = std::find(std::begin(kFields), std::end(kFields), t[i].s);
      if (f == std::end(kFields))
        return err(t[i], "unknown field '" + std::string(t[i].s) + "' (fields: " + kFieldNames + ")" + field_hint(t[i].s, tr));
      const int id = static_cast<int>(f - std::begin(kFields));
      if (has(tr, id))
        return err(t[i], "field '" + std::string(t[i].s) + "' listed twice");
      tr.fields.push_back(id);
    }
    if (tr.fields.empty()) err(t[0], std::string("track needs a name and fields (") + kFieldNames + ")");
    tr.line = line_;
    tracks_.push_back(std::move(tr));
  }

  std::string field_hint(std::string_view n, const Track& tr) const {
    if (find_named(tracks_, n) >= 0 && !tr.src.empty()) return " (two sources are joined by a comma: 'from a,b')";
    if (const std::string why = hint_at(n, {{"cvc", " (did you mean 'cvd'?)"}, {"len", " (write 'len 1')"}, {"late", " (write 'late .1')"}}); !why.empty()) return why;
    return or_commas(n, dsl::did_you_mean(n, {std::begin(kFields), std::end(kFields)}));
  }

  // `len <rows>`, `late <rows>` or `from <track>` among a track's fields.
  void option(const std::vector<Tok>& t, size_t i, Track& tr) {
    if (i + 1 == t.size())
      return err(t[i], "'" + std::string(t[i].s) + "' needs a value ('len 1' rows, 'late .1' of a row, 'from <track>')");
    const Tok& v = t[i + 1];
    if (t[i].s == "len" ? tr.len != 0.0f : t[i].s == "late" ? tr.late != 0.0f : !tr.src.empty())
      return err(t[i], "'" + std::string(t[i].s) + "' is given twice" + (t[i].s == "from" ? " (two sources are joined by a comma: 'from a,b')" : ""));
    if (t[i].s == "len") {
      if (!to_len(v.s, tr.len)) err(v, kBadLen);
      return;
    }
    if (t[i].s == "late") {
      if (!to_late(v.s, tr.late)) err(v, kBadLate);
      return;
    }
    tr.src = named_tracks(v, " (a source track is declared earlier)");
    if (tr.src.size() > 2) return err(v, "a track reads chord tones from one or two tracks (from harm, from root,harm)");
    for (const int id : tr.src)
      if (const Track& src = tracks_[static_cast<size_t>(id)]; !has(src, kNote))
        err(v, "track '" + src.name + "' has no note field to read chord tones from");
  }

  static constexpr const char* kBadLen = "len must be a row count over 0 up to 4096 (len 2, len .5)";
  static constexpr const char* kBadLate = "late must be a fraction of a row between -1 and 1 (late .1, or late -.1 for early)";

  // Whether a note `delay` rows late stays within a row of its own on `tr`.
  bool near(const Tok& t, const Track& tr, float delay) {
    const float sum = tr.late + delay;
    if (std::abs(sum) < 1.0f) return true;
    return err(t, "this puts a note " + std::to_string(std::abs(sum)).substr(0, 4) + " rows " + (sum < 0 ? "early" : "late") +
                      " on track '" + tr.name + "' (track, copy and '@' add up); keep it under one row and write the note on the row before or after"),
           false;
  }

  // Adds the track `n` names to `ids`, which may not have it yet; `why` ends
  // the error for one that is not declared.
  bool add_track(const Tok& n, const std::string& why, std::vector<int>& ids) {
    const int id = find_named(tracks_, n.s);
    if (id < 0) return err(n, "unknown track '" + std::string(n.s) + "'" + why + or_commas(n.s, hint(tracks_, n.s))), false;
    if (std::count(ids.begin(), ids.end(), id)) return err(n, "track '" + std::string(n.s) + "' listed twice"), false;
    return ids.push_back(id), true;
  }

  // The tracks of a comma list (`a,b`), each once; empty after an error.
  std::vector<int> named_tracks(const Tok& t, const std::string& why) {
    std::vector<int> ids;
    for (size_t at = 0; at <= t.s.size();) {
      const size_t comma = std::min(t.s.find(',', at), t.s.size());
      const Tok n{t.s.substr(at, comma - at), t.col + static_cast<int>(at)};
      if (!add_track(n, why, ids)) return {};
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
      return err(t[1], "'" + std::string(t[1].s) + "' is not a key root (uppercase, no octave: E, Fs, Bb)" + root_hint(t[1].s));
    Key k{static_cast<int>(std::lround(root * 12.0)), {}};
    const int named = find_named(kScales, t[2].s);
    for (const Tok& n : named < 0 ? std::vector<Tok>(t.begin() + 2, t.end()) : tokenize(kScales[static_cast<size_t>(named)].semis)) {
      int semi = 0;
      if (!to_int(n.s, 0, 11, semi) || semi != (k.scale.empty() ? 0 : std::max(semi, k.scale.back() + 1)))
        return err(n, "'" + std::string(n.s) + "' does not fit: a scale is major, minor, dorian, phrygian, lydian, mixolydian, locrian, or rising semitones from 0 to 11 (harmonic minor: 0 2 3 5 7 8 11)" + hint(kScales, n.s));
      k.scale.push_back(semi);
    }
    if (named >= 0 && t.size() > 3) return err(t[3], "nothing follows a scale name");
    keys_.push_back(std::move(k));
  }

  static std::string root_hint(std::string_view n) {
    std::string like = respelled(n);
    like = like.substr(0, like.find_last_of("0123456789"));
    double root = 0.0;
    return dsl::note_num(like + "3v", root) ? " (did you mean '" + like + "'?)" : "";
  }

  // pattern <name> <rows|BARSxROWS[+...]> [<track>...]
  void pattern(const std::vector<Tok>& t) {
    if (tracks_.empty()) return err(t[0], "declare tracks before patterns ('track <name> <fields>')");
    if (t.size() < 3) return err(t[0], "pattern needs a name and a row count");
    if (!named(t[1], "pattern")) return;
    if (taken(t[1])) return;
    if (t[2].s == "=") return derive(t);
    if (find_named(pats_, t[2].s) >= 0) return err(t[2], "'" + std::string(t[2].s) + "' is not a row count; a copy is 'pattern " + std::string(t[1].s) + " = " + std::string(t[2].s) + " ...'");
    Pattern p{std::string(t[1].s), 0, {}, {}};
    if (!size(t[2], p)) return;
    p.key = static_cast<int>(keys_.size()) - 1;
    p.line = line_;
    for (size_t i = 3; i < t.size(); ++i)
      if (!add_track(t[i], "", p.tracks)) return;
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
      return err(t[3], "unknown pattern '" + std::string(from.name.s) + "' (a source pattern is declared earlier)" + source_hint(from.name.s));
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

  std::string source_hint(std::string_view n) const {
    if (find_named(sections_, n) >= 0) return " (that is a section, and a copy takes a pattern)";
    if (n.find_first_of("+*(") != std::string_view::npos) return " (operations follow the name, with spaces: 'riff rot 3 rep 2')";
    return hint(pats_, n);
  }

  // An operation with a value: t[i] is its name, t[i + 1] the value.
  void operation(const std::vector<Tok>& t, size_t i, Pattern& p) {
    using Op = void (Parser::*)(const Tok&, Pattern&);
    struct Row { std::string_view name; Op fn; const char* example; };
    static constexpr Row kOps[] = {
        {"rot", &Parser::rotate, "rot 3"}, {"late", &Parser::delay, "late .1"}, {"to", &Parser::retrack, "to <track>"},
        {"vel", &Parser::soften, "vel .5"}, {"len", &Parser::relength, "len 2"}, {"rows", &Parser::excerpt, "rows 4..7"},
        {"only", &Parser::only, "only <track>"}, {"inv", &Parser::invert, "inv E4"}, {"stretch", &Parser::stretch, "stretch 2"},
        {"rep", &Parser::replay, "rep 4"}, {"pad", &Parser::pad, "pad 32"}, {"drop", &Parser::drop, "drop vel"}};
    for (const auto& [name, fn, example] : kOps) {
      if (t[i].s != name) continue;
      if (i + 1 == t.size()) return err(t[i], "'" + std::string(name) + "' needs a value ('" + example + "')");
      return (this->*fn)(t[i + 1], p);
    }
    err(t[i], "unknown pattern operation '" + std::string(t[i].s) + "' (operations: rev, rekey, rot, late, to, vel, len, rows, only, inv, stretch, rep, pad, drop, ^N, ^Nd)" +
                  dsl::did_you_mean(t[i].s, {"rev", "rekey", "rot", "late", "to", "vel", "len", "rows", "only", "inv", "stretch", "rep", "pad", "drop"}));
  }

  // `^N`, `^Nd`: written pitches move as under the same mark in the order list.
  void move(const Tok& t, const Spec& by, Pattern& p) {
    if (t.s.find_first_of("@~!%>") != std::string_view::npos)
      return err(t, "a copy takes '^N' and '^Nd' only (theme^-12 rev); '@', '~', '!' and '%' go in the order list, and '>N' is 'rot N' here");
    p.up += by.shift;
    for (Event& e : p.ev)
      if (!move(e, by, p.key))
        return err(t, "'^Nd' on a copy moves written notes; this pattern uses chord tones (put it on the layer in the order list: 'name^2d', or offset them in semitones: '^3')");
  }
  // False if `e` would step a chord tone.
  bool move(Event& e, const Spec& by, int key) const {
    for (int f = kNote; f < kFieldCount; ++f) {
      if (!((e.pitch >> f) & 1u)) continue;
      if (by.steps && e.tone[f]) return false;
      e.acc[f] = 0;
      e.v[f] += static_cast<float>(by.shift) / 12.0f + (by.steps ? scale_move(e.v[f], by.steps, keys_[static_cast<size_t>(key)]) : 0.0f);
    }
    return std::all_of(e.tuplet.begin(), e.tuplet.end(), [&](Event& n) { return move(n, by, key); });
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
      Bits open = 0;  // fields on a ramp that leaves the pattern: they hold nothing yet
      for (size_t r = 0; r < h.size(); ++r) {
        Event& e = p.ev[r * w + c];
        open = static_cast<Bits>((open & ~e.set) | e.ramp);
        if (!sounds(e)) continue;
        spell(e, h[(r + h.size() - 1) % h.size()]);
        carry(e, h[r], kAllFields & ~(open & ~e.set));
        if (e.kind == Kind::Hit) e.kind = attack(e);
      }
    }
  }

  // Gives each `x` of a tuplet the pitch it holds; `was` came before it.
  static void spell(Event& e, Event was) {
    for (Event& n : e.tuplet) {
      if (n.kind == Kind::Hit) {
        carry(n, was, 1u << kNote);
        n.kind = attack(n);
      }
      carry(was, n, 1u << kNote);
    }
  }

  // `rev`: time runs backwards. Whole notes flip: each keeps its length and
  // starts on the first row of those it used to sound in.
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
        const size_t gap = next - r, len = e.len > 0 ? std::min(static_cast<size_t>(std::ceil(e.len)), gap) : gap;
        Event o = e;
        o.slope = 0;
        if (const float cut = static_cast<float>(gap) / e.len; cut < 1.0f && !o.tuplet.empty())  // the notes that sound
          o.tuplet.resize(static_cast<size_t>(std::ceil(static_cast<float>(o.tuplet.size()) * cut)));
        carry(o, h[r + len - 1], kAllFields);
        o.len = e.len > 0 ? std::min(e.len, static_cast<float>(gap)) : static_cast<float>(gap);
        o.kind = attack(o);
        const bool joined = slurred && o.len == static_cast<float>(gap);
        flip(o.tuplet, joined);
        if (joined) {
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

  // `late D`: everything D of a row later (earlier if negative), on top of
  // each cell's own `@`.
  void delay(const Tok& t, Pattern& p) {
    float d = 0.0f;
    if (!to_late(t.s, d)) return err(t, kBadLate);
    for (size_t i = 0; i < p.ev.size(); ++i) {
      Event& e = p.ev[i];
      if (blank(e)) continue;
      e.delay += d;
      if (!near(t, tracks_[static_cast<size_t>(p.tracks[i % p.tracks.size()])], e.delay)) return;
    }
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
    if (!blank(e) && !near(t, to, e.delay)) return false;
    for (const Event& n : e.tuplet)
      if (!accepts(t, n, from, to)) return false;
    for (int f = kNote; f < kFieldCount; ++f)
      if (e.tone[f] && to.src != from.src)
        return err(t, "this pattern uses chord tones, so track '" + to.name + "' needs the same source as '" + from.name +
                          "' (from " + tracks_[static_cast<size_t>(from.src[0])].name + ")"), false;
    return true;
  }

  // `len N`: every note sounds N rows.
  void relength(const Tok& t, Pattern& p) {
    float n = 0.0f;
    if (!to_len(t.s, n)) return err(t, kBadLen);
    for (Event& e : p.ev) e.len = n;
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
    for (size_t i = 0; i < ev.size(); ++i)
      for (int f = kVel; f < kFieldCount; ++f)
        if ((ev[i].ramp >> f) & 1u) join(p, i, ev.size(), f);
  }
  // The ramp of cell `i`, field `f`, runs on out of a pattern of `size` cells:
  // if nothing else there writes the field, its repeats carry on that climb.
  static void join(Pattern& p, size_t i, size_t size, int f) {
    const size_t w = p.tracks.size();
    for (size_t r = i % w; r < size; r += w)
      if (r != i && written(p.ev[r], f)) return;
    for (size_t r = i + size; r < p.ev.size(); r += size) wipe(p.ev[r], f);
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
        return not_in(t, tracks_[static_cast<size_t>(id)].name, p);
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
    const auto move = [&](Event& e) {
      for (int f = kNote; f < kFieldCount; ++f) {
        if (e.tone[f]) return err(t, "'inv' and 'rekey' move written notes; this pattern uses chord tones, which follow their source");
        if ((e.pitch >> f) & 1u) e.v[f] = to(e.v[f]), e.acc[f] = 0;
      }
    };
    for (Event& e : p.ev) {
      move(e);
      for (Event& n : e.tuplet) move(n);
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
      if (e.ratchet == 1 || e.len >= 1.0f)  // else each hit's share of its slot
        e.len = std::min(e.len * static_cast<float>(n), static_cast<float>(kMaxLen));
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
      if (r < next_row_) return err(t[0], "row labels must increase, and row " + std::to_string(r) + " comes after row " + std::to_string(next_row_ - 1) + " in pattern '" + p.name + "'");
      if (t.size() < 2 || t[1].s != "|") return err(t[0], "expected '|' after the row number" + (t.size() < 2 ? "" : ", not '" + std::string(t[1].s) + "'") + " ('4 | C4')");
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
                         std::to_string(p.tracks.size()) + ": " + track_list(p) + ")");
      cell(t, i + 1, end, tracks_[static_cast<size_t>(p.tracks[col])],
           p.ev[static_cast<size_t>(r) * p.tracks.size() + col]);
      ++col;
      i = end;
    }
  }

  std::string track_list(const Pattern& p) const {
    std::vector<std::string> names;
    for (const int id : p.tracks) names.push_back(tracks_[static_cast<size_t>(id)].name);
    return dsl::join(names);
  }

  void cell(const std::vector<Tok>& t, size_t from, size_t end, const Track& tr, Event& e) {
    if (!e.ramp) e.line = line_;
    filled_ = 0;
    size_t k = from;
    for (const int f : tr.fields) {
      if (k == end || !out_.errors.empty()) return;
      if ((filled_ >> f) & 1u) continue;  // a chord wrote it
      const Tok& v = t[k++];
      if (is_empty(v.s)) continue;
      if (!claim(e, f)) return err(v, "track '" + tr.name + "' on this row is already written by a lane (put '.' in the lane at this row to write it here)");
      if (f == kNote) note(v, tr, e);
      else value(v, tr, f, e);
    }
    if (k == end) return;
    err(t[k], "cell has " + std::to_string(end - from) + " values; track '" + tr.name + "' holds " +
                  std::to_string(tr.fields.size()) + " (" + field_list(tr) + ")" +
                  (filled_ ? ", and the chord already fills its chord columns" : ""));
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
    e.tuplet.clear();
    return true;
  }

  // Track `name`, declared or not, is no track of `p`.
  void not_in(const Tok& t, std::string_view name, const Pattern& p) {
    err(t, "track '" + std::string(name) + "' is not in pattern '" + p.name + "' (tracks: " + track_list(p) + ")" +
               (find_named(tracks_, name) < 0 ? hint(tracks_, name) : ""));
  }

  // lane <track>[.<field>] <steps>: one character per row from row 0, spaces
  // ignored. `lane <track>@.1 <steps>`: a hit lane's track takes a note's
  // suffixes, for every hit.
  void lane(const std::vector<Tok>& t) {
    if (pats_.empty()) return err(t[0], "lane outside a pattern (start one with 'pattern <name> <rows>')");
    if (t.size() < 3) return err(t[0], "lane needs a track and its steps ('lane kick x...x...')");
    Pattern& p = pats_.back();
    const size_t cut = std::min(t[1].s.find_first_of(":@*?"), t[1].s.size());
    const std::string_view head = t[1].s.substr(0, cut), name = head.substr(0, std::min(head.find('.'), cut));
    const size_t dot = name.size();
    const int id = find_named(tracks_, name);
    const auto col = std::find(p.tracks.begin(), p.tracks.end(), id);
    if (col == p.tracks.end()) return not_in(t[1], name, p);
    int f = kNote;
    if (dot < cut) {
      const auto* field = std::find(std::begin(kFields) + 1, std::end(kFields), head.substr(dot + 1));
      f = static_cast<int>(field - std::begin(kFields));
      if (f >= kFieldCount || !has(tracks_[static_cast<size_t>(id)], f))
        return err(t[1], "'" + std::string(t[1].s) + "' is not a value field of track '" + std::string(name) + "' (it holds " + field_list(tracks_[static_cast<size_t>(id)]) + ")");
      if (cut < t[1].s.size()) return err(t[1].col + static_cast<int>(cut), "a value lane takes no suffix (put it on the hit lane: 'lane " + std::string(name) + "@.1 x...')");
    }
    Event hit;
    hit.len = tracks_[static_cast<size_t>(id)].len;
    if (!suffixes(t[1], cut, hit) || !near(t[1], tracks_[static_cast<size_t>(id)], hit.delay)) return;
    int r = 0;
    const size_t steps = std::accumulate(t.begin() + 2, t.end(), size_t{0}, [](size_t n, const Tok& x) { return n + x.s.size(); });
    for (size_t i = 2; i < t.size(); ++i)
      for (size_t k = 0; k < t[i].s.size() && out_.errors.empty(); ++k) {
        const Tok c{t[i].s.substr(k, 1), t[i].col + static_cast<int>(k)};
        if (r >= p.rows)
          return err(c, "lane is longer than pattern '" + p.name + "' (" + std::to_string(steps) + " steps for " + std::to_string(p.rows) + " rows)");
        Event& e = p.ev[static_cast<size_t>(r) * p.tracks.size() + static_cast<size_t>(col - p.tracks.begin())];
        if (f == kNote) step(c, r++, tracks_[static_cast<size_t>(id)], hit, e);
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
  // `_` empties a copied cell. `hit` has the lane's suffixes.
  void step(const Tok& c, int r, const Track& tr, const Event& hit, Event& e) {
    const size_t kind = std::string_view(".0x123456789_").find(c.s[0]);
    if (kind == std::string_view::npos)
      return err(c, "'" + std::string(c.s) + "' is not a lane step (. rest, x hit, 1-9 hit at vel n/9, 0 off, _ empties; spaces are ignored)");
    const bool empties = c.s[0] == '_', vel = kind > 2 && !empties && has(tr, kVel);
    if (kind == 0) return;
    if (!claim(e, kNote) || (vel && !claim(e, kVel)))
      return err(c, "row " + std::to_string(r) + " of track '" + tr.name + "' is already written");
    if (empties) { e = {}; return; }
    e.line = line_;
    e.word = c;
    e.word_line = line_;
    e.kind = kind == 1 ? Kind::Off : Kind::Hit;
    e.len = hit.len;
    e.delay = hit.delay;
    if (e.kind == Kind::Hit) {
      e.ratchet = hit.ratchet;
      e.chance = hit.chance;
    }
    if (!vel) return;
    e.v[kVel] = static_cast<float>(kind - 2) / 9.0f;
    e.set = static_cast<Bits>(e.set | (1u << kVel));
  }

  void note(const Tok& t, const Track& tr, Event& e) {
    if (t.s == "_") {  // empties a cell that came with a copy
      if (e.set & ~e.copied) return err(t, "'_' empties a copied cell, but this row writes a value there too");
      e = {};
      return;
    }
    e.word = t;
    e.word_line = line_;
    std::string_view s = t.s.substr(0, std::min(t.s.find_first_of(":@*?"), t.s.size()));
    const bool many = s.find(',') != std::string_view::npos;
    e.len = many ? 1.0f : tr.len;
    e.delay = 0.0f;  // a copy's `late`, if only values were here
    if (!suffixes(t, s.size(), e) || !near(t, tr, e.delay)) return;
    if (many) return tuplet({s, t.col}, tr, e);
    head(t, s, tr, e);
    const bool hits = e.kind == Kind::Note || e.kind == Kind::Hit;
    if (e.kind != Kind::None && !hits && (e.ratchet > 1 || e.chance < 1.0f))
      err(t, "'" + std::string(t.s) + "': ratchets '*N' and chance '?P' go on notes and x, not on slurs or off");
  }

  // `C4,D4,E4`: notes spread evenly over the cell's length, one row unless
  // it has a `:L`. `.` holds the note before it, `?P` rolls once for all.
  void tuplet(const Tok& t, const Track& tr, Event& e) {
    for (size_t at = 0; at <= t.s.size() && out_.errors.empty();) {
      const size_t comma = std::min(t.s.find(',', at), t.s.size());
      const Tok n{t.s.substr(at, comma - at), t.col + static_cast<int>(at)};
      if (n.s.empty()) return err(n, "a tuplet's notes are joined by single commas, no spaces ('C4,D4,E4:2'; '.' holds, 'off' rests)");
      Event& note = e.tuplet.emplace_back();
      if (!is_empty(n.s)) head(n, n.s, tr, note);
      if (note.set & ~(1u << kNote)) return err(n, "a tuplet holds single notes, not whole chords ('t1,t2,t3', 'D3,F3,A3')");
      carry(e, note, 1u << kNote);
      at = comma + 1;
    }
    e.kind = e.tuplet[0].kind == Kind::Slur ? Kind::Slur : attack(e);
    if (e.tuplet.size() > kTrkMaxRatchet) return err(t, "a tuplet holds at most 16 notes");
    if (e.ratchet > 1) err(t, "a tuplet takes no '*N' (write the hits out: x,x,x)");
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
    spelled(s, kNote, e);
    if (to_value(s, e.v[kNote])) return far(s, e.v[kNote], tr);
    if (chord(t, s, tr, e)) return;
    e.kind = Kind::None;
    err(t, "'" + std::string(t.s) + "' is not a note" + note_hint(s, slur));
  }

  // Warns, once a track, of a number in the note field past any pitch: v/oct
  // spans about -5..7 octaves, so it is a MIDI note number.
  void far(std::string_view s, float v, const Track& tr) {
    if (std::isupper(static_cast<unsigned char>(s[0])) || std::abs(v) <= 10.0f || !far_.insert(tr.name).second) return;
    warn(line_, "note '" + std::string(s) + "' on track '" + tr.name + "' is " + std::string(s) + " octaves from A3: a number is v/oct, not a MIDI note (write a name: C4)");
  }

  // What the note token `s`, which is none, was likely meant as; else all
  // that a note can be.
  static std::string note_hint(std::string_view s, bool slur) {
    if (const std::string near = respelled(s); !near.empty())
      return std::string(" (did you mean '") + (slur ? "~" : "") + near + "'? A note is uppercase, 's' sharp, 'b' flat, then its octave 0..9)";
    if (slur && (s.empty() || s == "x")) return " (a slur is '~' joined to its pitch: ~C4)";
    if (const std::string why = hint_at(s, {
            {"OFF", " (did you mean 'off'?)"}, {"Off", " (did you mean 'off'?)"}, {"noteoff", " (did you mean 'off'?)"}, {"=", " (did you mean 'off'?)"},
            {"^", " (did you mean 'off'?)"}, {"X", " (did you mean 'x'?)"}, {"r", " (an empty cell is '.')"}, {"_", " (an empty cell is '.')"},
            {"(", " (a tuplet has no brackets or spaces: C4,D4,E4:2)"}, {"[", " (a tuplet has no brackets or spaces: C4,D4,E4:2)"}}); !why.empty())
      return why;
    if (is_empty(s)) return " (an empty cell takes no suffix)";
    if (s.ends_with('>')) return " (a ramp '>' goes on a value, not on a note; '~D4' slurs to a pitch)";
    float v = 0.0f;
    if (to_value(s.substr(0, s.find_first_of("+-")), v)) return " (an offset is semitones C4+7, cents E4-14c or a ratio C4+5/4, up to four octaves)";
    if (s.find('#') != std::string_view::npos) return " (Cs4 for sharp, Bb3 for flat)";
    return " (uppercase: C4, Cs4, Bb3; offset: C4+7, E4-14c, C4+5/4; chord: C4maj), number, x, ~note, t1..t4 or n1..n4 (with 'from'), off, _ or .";
  }

  // Keeps the accidental that `s` in field `f` is written with.
  void spelled(std::string_view s, int f, Event& e) {
    const char mark = s.size() > 1 ? s[1] : '\0';
    e.acc[f] = static_cast<std::int8_t>((mark == 'b') - (mark == 's'));
    flats_ += e.acc[f];
  }

  // A note token's suffixes from `cut`, in any order: `:L` length in rows,
  // `@D` delay (a fraction of the row, negative early), `*N` ratchet hits, `?P` chance.
  bool suffixes(const Tok& t, size_t cut, Event& e) {
    while (cut < t.s.size()) {
      const size_t next = std::min(t.s.find_first_of(":@*?", cut + 1), t.s.size());
      const std::string_view arg = t.s.substr(cut + 1, next - cut - 1);
      if (arg.find(',') != std::string_view::npos)
        return err(t.col + static_cast<int>(cut), "a tuplet's suffixes come once, after its last note (C4,D4,E4:2@.1)"), false;
      if (!suffix(t.s[cut], arg, e)) return err(t.col + static_cast<int>(cut), "'" + std::string(t.s.substr(cut, next - cut)) + "': " + bad_suffix(t.s[cut])), false;
      if (const size_t again = t.s.find(t.s[cut], next); again != std::string_view::npos)
        return err(t.col + static_cast<int>(again), twice(t.s[cut])), false;
      cut = next;
    }
    return true;
  }

  static std::string twice(char mark) { return std::string("'") + mark + "' is given twice (write it once)"; }

  static bool suffix(char c, std::string_view arg, Event& e) {
    float v = 0.0f;
    if (c == ':') return to_len(arg, e.len);
    if (c == '*') return to_int(arg, 1, kTrkMaxRatchet, e.ratchet);
    if (c == '@') return to_late(arg, e.delay);
    if (!to_unit(arg, v)) return false;
    return e.chance = v, true;
  }

  static std::string bad_suffix(char c) {
    if (c == ':') return "note length must be ':L' with L over 0 up to 4096 rows (C4:2, C4:.5)";
    if (c == '*') return "ratchet must be '*N' with N in 1..16 hits in the row (x*3)";
    if (c == '@') return "delay must be '@D' with D a fraction of the row between -1 and 1 (C4@.25 late, C4@-.25 early)";
    return "chance must be '?P' with P in 0..1 (x?.5)";
  }

  // Writes pitch `v`, from tone `code` if not 0, to field `f`.
  static void pitch(Event& e, int f, float v, int code) {
    e.v[f] = v;
    e.tone[f] = static_cast<std::uint8_t>(code);
    e.set = static_cast<Bits>(e.set | (1u << f));
    e.pitch = static_cast<Bits>(e.pitch | (1u << f));
  }

  // The same for a column that the note token `t` fills with its chord.
  void fill(const Tok& t, Event& e, int f, float v, int code) {
    if (!claim(e, f)) return err(t, "'" + std::string(t.s) + "' writes a whole chord, but " + kFields[f] + " is already written on this row");
    pitch(e, f, v, code);
    filled_ = static_cast<Bits>(filled_ | (1u << f));
  }

  // `D3m7`: the root goes to the note field, the rest to cva, cvb and cvd.
  // Columns left over take the chord again an octave up, so that none keeps a
  // note of the chord before. False if `s` is not a note and a chord name.
  bool chord(const Tok& t, std::string_view s, const Track& tr, Event& e) {
    const std::string_view name = chord_part(s, e.v[kNote]);
    if (name.empty() || name[0] == '>' || name[0] == '#') return false;
    const int id = find_named(kChords, name);
    std::vector<std::string> known;
    for (const Chord& c : kChords) known.emplace_back(c.name);
    const std::string also = chord_alias(name);
    if (id < 0)
      return err(t, "'" + std::string(t.s) + "' is not a note, nor '" + std::string(name) + "' a chord name" +
                        (also.empty() ? hint(kChords, name) : " (did you mean '" + also + "'?)") +
                        " (chords: " + dsl::join(known) + ")"), true;
    const std::vector<int>& semis = kChords[static_cast<size_t>(id)].semis;
    size_t i = 1;
    for (int f = kCva; f <= kCvd; ++f) {
      if (!has(tr, f)) continue;
      const int up = semis[i % semis.size()] + 12 * static_cast<int>(i / semis.size());
      fill(t, e, f, e.v[kNote] + static_cast<float>(up) / 12.0f, 0);
      ++i;
    }
    if (i < semis.size())
      err(t, "'" + std::string(s) + "' has " + std::to_string(semis.size()) + " notes, but track '" + tr.name + "' has columns for " +
                 std::to_string(i) + " (a chord goes to note, cva, cvb, cvd)");
    return true;
  }

  // `t2+7` in field `f`: source tone 2 (its cva) up 7 semitones; `n2` the
  // same of the source's next chord; `t` or `n` the whole chord.
  void tone(const Tok& t, std::string_view s, const Track& tr, int f, Event& e) {
    const bool whole = s.size() == 1 || !std::isdigit(static_cast<unsigned char>(s[1]));
    const std::string name(s.substr(0, whole ? 1 : 2));
    const int k = whole ? 1 : s[1] - '0', from = (k - 1) / kTones, col = (k - 1) % kTones + 1;
    const int code = s[0] == 'n' ? 2 * kTones : 0;
    if (tr.src.empty())
      return err(t, "'" + name + "' is a chord tone, but track '" + tr.name +
                        "' has no source (declare 'track " + tr.name + " ... from <track>')");
    if (from >= static_cast<int>(tr.src.size()))
      return err(t, "'" + name + "' reads a second source; track '" + tr.name + "' has one, t1..t4 (declare 'from a,b')");
    const Track& src = tracks_[static_cast<size_t>(tr.src[static_cast<size_t>(from)])];
    const int sf = col == 1 ? kNote : col;  // t1 note, t2 cva, t3 cvb, t4 cvd
    if (!has(src, sf))
      return err(t, "'" + name + "' reads " + kFields[sf] + ", which track '" + src.name + "' does not hold");
    float off = 0.0f;
    if (s.size() > name.size() && !to_offset(s.substr(name.size()), off))
      return err(t, "'" + std::string(s) + "' is not a chord tone (t1..t4, n1..n4 of the next chord, or t, n for all of it, with an optional offset: t1-12, t3+7, t1+5/4, t2-14c)");
    if (whole && f != kNote) return err(t, "'" + name + "' writes a whole chord, so it goes in the note field (one note of it: " + name + "1.." + name + "4)");
    pitch(e, f, off, code + k);
    if (whole) rest(t, src, tr, code, off, e);
  }

  // The rest of the chord a bare `t` or `n` copies from `src`.
  void rest(const Tok& t, const Track& src, const Track& tr, int code, float off, Event& e) {
    const std::string name(1, code ? 'n' : 't');
    for (int c = kCva; c <= kCvd; ++c) {
      if (!has(src, c)) continue;
      if (!has(tr, c))
        return err(t, "'" + name + "' copies the chord of '" + src.name + "', but track '" + tr.name + "' has no " + kFields[c] +
                          " field for its " + name + std::to_string(c) + " (declare it, or write the tones you want)");
      fill(t, e, c, off, code + c);
    }
  }

  // Why `s` is no value for field `f`.
  static std::string value_hint(std::string_view s, int f) {
    float v = 0.0f;
    if (s[0] == '>') return " (a ramp's '>' goes after its value: .2>)";
    if (const size_t hash = s.find('#'); hash != std::string_view::npos && to_value(s.substr(0, hash), v)) return " (a comment needs a space before its '#')";
    if (s.find_first_of(":@*?") != std::string_view::npos) return " (length, delay, ratchet and chance go on the note: C4:2 .5)";
    if (!chord_part(s, v).empty()) return " (a chord name goes in the note field)";
    const std::string near = f == kVel ? "" : respelled(s);
    return near.empty() || !to_value(near, v) ? "" : " (did you mean '" + near + "'?)";
  }

  void value(const Tok& t, const Track& tr, int f, Event& e) {
    if (t.s == "_") return;  // empties a field that came with a copy
    if (f != kVel && is_tone(t.s)) return tone(t, t.s, tr, f, e);
    float v = 0.0f;
    const bool ramp = t.s.size() > 1 && t.s.back() == '>';
    const std::string_view s = t.s.substr(0, t.s.size() - ramp);
    const bool known = (f != kVel && to_slice(s, v)) || to_value(s, v);
    // A note name in a vel slot is almost always fields written out of order.
    if (f == kVel && !to_unit(s, v))
      return err(t, "vel must be a number in 0..1, not '" + std::string(t.s) + "'" +
                        (known ? " (a cell's values follow the track's field order: " + field_list(tr) + ")" : value_hint(t.s, f)));
    if (!known) return err(t, "'" + std::string(t.s) + "' is not a number or note name for " + kFields[f] + value_hint(t.s, f));
    const Pattern& p = pats_.back();
    if (ramp) ramps_.push_back({pats_.size() - 1, static_cast<size_t>(&e - p.ev.data()), f, line_, t.col});
    e.v[f] = v;
    spelled(t.s, f, e);
    e.set = static_cast<Bits>(e.set | (1u << f));
    if (std::isupper(static_cast<unsigned char>(t.s[0]))) e.pitch = static_cast<Bits>(e.pitch | (1u << f));
  }

  // order <entry>...  with entry = layer[+layer...][*N], layer =
  // name[^N][>N][@R[!]][~[N]][%N[:alt]], a group `(entry...)[^N][*N]`, or the loop mark
  // '|:'.
  void order(const std::vector<Tok>& t) {
    if (t.size() < 2) return err(t[0], "order needs entries ('order verse*2 chorus')");
    for (size_t i = 1; i < t.size() && out_.errors.empty(); ++i) {
      if (t[i].s == "|:") {
        if (!open_.empty()) return err(t[i], "the loop point '|:' cannot be inside a group");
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
    if (t.s.find('(') != std::string_view::npos || t.s.find('+', close) != std::string_view::npos)
      return err(t, "'(...)' groups whole order entries, so it cannot be a layer; write the layers out in each entry ('(a+x b+x)*2')");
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
      if (t.s.find('*', next) < t.s.size() && count > 1) return err(t, twice('*')), false;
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
      if (s.find('+', star) != std::string_view::npos)
        return err(t.col + static_cast<int>(star), "a repeat covers the whole layer group, so '*N' goes last ('a+b*2' plays a+b twice)");
      if (!to_int(s.substr(star + 1), 1, 4096, e.repeat))
        return err(t.col + static_cast<int>(star), "repeat must be '*N' after the name, with N in 1..4096 ('beat*4')");
      s = s.substr(0, star);
    }
    group({s, t.col}, e.specs);
    entries_.push_back(std::move(e));
    entry_lines_.push_back(line_);
  }

  // section <name> <layers>
  void section(const std::vector<Tok>& t) {
    if (t.size() != 3) return err(t[0], "section needs a name and one layer group ('section verse a+b^2+c')");
    if (!named(t[1], "section")) return;
    if (taken(t[1])) return;
    if (const size_t at = t[2].s.find_first_of("(*"); at != std::string_view::npos)
      return err(t[2].col + static_cast<int>(at), "a section is one layer group; repeats and '(...)' go in the order list ('order verse*2')");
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
      const Tok layer{t.s.substr(at, plus - at), t.col + static_cast<int>(at)};
      out.push_back(spec(layer));
      if (out.back().name.s.empty()) err(layer, "a pattern name is missing here; an entry has no spaces inside ('a+b*2', '(a b)*2')");
      at = plus + 1;
    }
  }

  // One layer: `name` with an optional `^N` transposition in semitones or
  // `^Nd` in scale steps,
  // `>N` rows later, `@R` start row (`@-R` before the step), `!` solo mark,
  // `~` or `~N` free-running mark and `%N` or `%N:alt`, in any order.
  Spec spec(const Tok& t) {
    size_t cut = std::min(t.s.find_first_of("^@~%!>"), t.s.size());
    Spec sp{{t.s.substr(0, cut), t.col}};
    while (cut < t.s.size() && out_.errors.empty()) {
      const size_t next = std::min(t.s.find_first_of("^@~%!>", cut + 1), t.s.size());
      const Tok arg{t.s.substr(cut + 1, next - cut - 1), t.col + static_cast<int>(cut) + 1};
      if (t.s[cut] == '@') sp.at = arg;
      else if (t.s[cut] == '~') sp.free = arg.col - 1, sp.enter = arg;
      else if (t.s[cut] == '!') sp.solo = mark(arg, "'!' takes no value (a fill that silences what it covers is 'name@R!')");
      else if (t.s[cut] == '%') every(arg, sp);
      else if (t.s[cut] == '>') shifted(arg, sp);
      else transpose(arg, sp);
      if (const size_t again = t.s.find(t.s[cut], next); again != std::string_view::npos && t.s[cut] != '^')
        err(t.col + static_cast<int>(again), twice(t.s[cut]));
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
    int& by = steps ? sp.steps : sp.shift;
    if (by != 0) return err(t.col - 1, twice('^'));
    if (!to_int(t.s.substr(0, t.s.size() - steps), -48, 48, by))
      return err(t.col - 1, "transpose must be '^N' with N in -48..48 semitones, or '^Nd' scale steps, not '^" + std::string(t.s) + "' (up: a^5, down: a^-12)");
    if (steps && keys_.empty()) err(t.col - 1, "'^Nd' moves by scale steps, so it needs a key ('key E minor' before the patterns)");
  }

  // `%N`: only on every Nth pass; `%N:alt`: pattern `alt` instead on those,
  // or silence if `alt` is `-`.
  void every(const Tok& t, Spec& sp) {
    const size_t colon = std::min(t.s.find(':'), t.s.size());
    if (!to_int(t.s.substr(0, colon), 2, 4096, sp.every))
      return err(t.col - 1, "'%N' plays a layer on every Nth pass, N in 2..4096 (fill@12%4, riff%4:back)");
    if (colon == t.s.size()) return;
    sp.alt = {t.s.substr(colon + 1), t.col + static_cast<int>(colon) + 1};
    if (sp.alt.s.empty()) err(sp.alt, "'%N:' needs the pattern to play instead, or '-' for silence (riff%4:back, riff%4:-)");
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
      else if (p.moved) mixed(p);
    for (const auto& x : sections_)
      if (!x.used) warn(x.line, "section '" + x.name + "' is never played");
  }

  // Reports a track (once) with a column of `p` written both as notes and as
  // numbers: transposing moves only the notes.
  void mixed(const Pattern& p) {
    const size_t w = p.tracks.size();
    for (size_t c = 0; c < w; ++c) {
      unsigned names = 0, numbers = 0;
      for (size_t i = c; i < p.ev.size(); i += w) {
        const Event& e = p.ev[i];
        names |= e.pitch;
        numbers |= e.set & ~e.pitch & ~(1u << kVel);
        const auto tr = static_cast<size_t>(p.tracks[c]);
        if (!(names & numbers) || (mixed_ >> tr) & 1u) continue;
        mixed_ |= 1u << tr;
        warn(e.line ? e.line : p.line, "'^' moves pattern '" + p.name + "', but track '" + tracks_[tr].name + "' writes " +
                         kFields[std::countr_zero(names & numbers)] +
                         " both as notes and as plain numbers, and only the notes move (write the pitch as a note: E4, E4-14c, C4+5/4)");
      }
    }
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
      e.sections += std::string(sp.name.s) + ": ";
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
      if (sp.free && !runs_free(e, sp, l)) return;
      if (sp.at.col ? !overlay(e, sp, l) : !(own(owner, n, id) && (sp.free || fits(e, n, id)))) return;
      e.layers.push_back(l);
      if (sp.every > 1 && !turns(e, sp, e.layers.back())) return;
      mark_moved(e.layers.back());
      for (int* const pat : {&e.layers.back().pat, &e.layers.back().hit}) *pat = later_copy(*pat, sp.later);
    }
  }

  void mark_moved(const Layer& l) {
    if (!l.shift && !l.outer && !l.steps && !l.outer_steps) return;
    for (const int i : {l.pat, l.hit})
      if (i >= 0) pats_[static_cast<size_t>(i)].moved = true;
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
    if (a.rows == p.rows && a.tracks == p.tracks) return l.at < 0 || whole(sp.alt, a, l.at - l.lead, step);
    return err(sp.alt, "'" + a.name + "' cannot stand in for '" + p.name + "': it needs as many rows and the same tracks in the same order"), false;
  }

  // Why a layer name is not a pattern: a nested section, or a typo.
  std::string unknown(std::string_view n) const {
    if (find_named(sections_, n) >= 0) return " (a section holds patterns, not sections)";
    int by = 0;
    if (const std::string why = hint_at(n, {{"[", " (a group is '(a b)*2')"}, {"|", " (entries are separated by spaces)"},
                                            {":", " (the song goes back to '|:' at its end by itself; ':|' is not written)"}}); !why.empty())
      return why;
    if (n[0] == 'x' && to_int(n.substr(1), 1, 4096, by)) return " (a repeat is 'name*" + std::string(n.substr(1)) + "')";
    const size_t minus = std::min(n.find('-'), n.size());
    if (find_named(pats_, n.substr(0, minus)) >= 0 && minus < n.size()) return " (to transpose, write '" + std::string(n.substr(0, minus)) + "^" + std::string(n.substr(minus)) + "')";
    std::vector<std::string> names;
    for (const auto& p : pats_) names.push_back(p.name);
    for (const auto& x : sections_) names.push_back(x.name);
    return or_commas(n, dsl::did_you_mean(n, names));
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
  // the step's length or be a one-shot. `name~N` comes in on its row N.
  bool runs_free(const Entry& e, const Spec& sp, Layer& l) {
    if (sp.at.col) return err(sp.free, "a layer is either free-running '~' or a one-shot '@' overlay, not both"), false;
    const Pattern& p = pats_[static_cast<size_t>(l.id)];
    if (!sp.enter.s.empty() && !to_row(sp.enter, p, l.enter)) return false;
    if (l.enter >= p.rows)
      return err(sp.enter, "'" + p.name + "' has no row " + std::to_string(l.enter) + " to come in on (0.." + std::to_string(p.rows - 1) + ")"), false;
    if (!e.layers.empty()) return true;
    return err(sp.free, "the first layer sets the step length; put a free-running '~' layer after it"), false;
  }

  // The pattern whose bars count a step's `@bar:row`: its first looping layer
  // with bars and the step's length, else the first.
  const Pattern& barred(const Entry& e) const {
    const Pattern& first = pats_[static_cast<size_t>(e.layers[0].id)];
    for (const Spec& sp : e.specs) {
      const int id = sp.at.col || sp.free ? -1 : find_named(pats_, sp.name.s);
      if (id < 0) continue;
      if (const Pattern& p = pats_[static_cast<size_t>(id)]; !p.bars.empty() && p.rows == first.rows) return p;
    }
    return first;
  }

  // `name@R`: plays once from row R of the step, over the layers before it;
  // `name@-R` starts R rows before the step.
  bool overlay(const Entry& e, const Spec& sp, Layer& l) {
    if (e.layers.empty())
      return err(sp.at.col - 1, "the first layer sets the step length; put an '@' overlay after it"), false;
    const Pattern& first = pats_[static_cast<size_t>(e.layers[0].id)];
    l.at = 0;
    if (sp.at.s.starts_with('-')) {
      if (!to_int(sp.at.s.substr(1), 1, kTrkMaxPatternRows, l.lead))
        return err(sp.at, "a pickup starts '@-R' rows before the step, R in 1..1024 ('pick@-4')"), false;
    } else if (!to_row(sp.at, barred(e), l.at)) {
      return false;
    }
    if (l.at < first.rows) return whole(sp.name, pats_[static_cast<size_t>(l.id)], l.at - l.lead, first.rows);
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
      return to_int(t.s, 0, 1 << 30, out) || (err(t, "row number must be a decimal integer or bar:row, not '" + std::string(t.s) + "'"), false);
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
        return err(t, "'" + std::string(t.s) + "': row count must be an integer in 1..1024, or bars BARSxROWS (4x16, 3x14+18) of at most 1024 rows"), false;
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
      phases(i, static_cast<int>(total));
      if (static_cast<int>(i) == loop_entry_) song.loop = song.steps();
      const Entry& e = entries_[i];
      for (int k = 0; k < e.repeat; ++k) {
        song.step_start.push_back(static_cast<int>(total));
        const int id = playing(e.layers[0], k), of = id < 0 ? e.layers[0].id : pats_[static_cast<size_t>(id)].of;
        song.step_pattern.push_back(of < 0 ? id : of);
        out_.step_sections.push_back(e.sections);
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
    out_.cells.resize(song.rows.size());
    std::vector<Cue> cue(song.rows.size());
    over_.resize(tracks_.size());
    int row = 0;
    for (const Entry& e : entries_)
      for (int k = 0; k < e.repeat; ++k) row = play(e, k, row, cue);
    if (!pickups(cue)) return;
    // Track by track: a chord tone reads its source's finished rows.
    for (size_t tr = 0; tr < tracks_.size() && out_.errors.empty(); ++tr) flatten(tr, cue);
    song.hit_start.push_back(static_cast<int>(song.hits.size()));
  }

  // Track `tr`: its rows, and the hits of each in time order. What a note
  // still does after an early change of the next row goes to that row.
  void flatten(size_t tr, const std::vector<Cue>& cue) {
    TrkSong& song = out_.song;
    const int wrap = song.loop < 0 ? -1 : song.step_start[static_cast<size_t>(song.loop)];
    Voice v;
    v.holds = holds(tr);
    ahead_.clear();
    for (const int src : tracks_[tr].src) ahead_.push_back(ahead(static_cast<size_t>(src), cue));
    under(tr, cue);
    for (int row = 0; row < song.length(); ++row) {
      song.hit_start.push_back(static_cast<int>(song.hits.size()));
      tick(tr, cue[cell_at(row, tr)], row, v);
      const int next = row + 1 < song.length() ? row + 1 : wrap;
      const Cue c = next < 0 ? Cue{} : struck(tr, cue, next);
      const float early = c.e ? std::min(0.0f, late(tr, c)) : 0.0f;
      drain(v, row, row + 1 + static_cast<double>(early));
      std::stable_sort(song.hits.begin() + song.hit_start.back(), song.hits.end(),
                       [](const TrkHit& a, const TrkHit& b) { return a.time() < b.time(); });
    }
    leave(tr, v, true);
    untuned(tracks_[tr], v);
  }
  size_t cell_at(int row, size_t tr) const { return static_cast<size_t>(row) * tracks_.size() + tr; }

  // For each row, the row of track `tr`'s next chord: its first later note
  // whose note, cva, cvb or cvd differ from now, going round the loop; the
  // row itself (or one that reads the same) if there is none. Only notes
  // count, since a ramp changes every row.
  std::vector<int> ahead(size_t tr, const std::vector<Cue>& cue) const {
    const TrkSong& song = out_.song;
    const int len = song.length(), loop = song.loop < 0 ? 0 : len - song.step_start[static_cast<size_t>(song.loop)];
    std::vector<int> next(static_cast<size_t>(len));
    int note = -1;  // the next row with a note
    for (int i = len + loop; i-- > 0;) {  // backwards, the looped rows twice
      const int r = i < len ? i : i - loop;
      next[static_cast<size_t>(r)] = note < 0 ? r : differ(song.rows[cell_at(note, tr)], song.rows[cell_at(r, tr)]) ? note : next[static_cast<size_t>(note)];
      if (const Event* e = struck(tr, cue, r).e; e && sounds(*e)) note = r;
    }
    return next;
  }

  // The `~N` layer of entry `i` that plays pattern `id`, or null.
  const Layer* entering(size_t i, int id) const {
    for (const Layer& l : entries_[i].layers)
      if (l.id == id && l.enter >= 0) return &l;
    return nullptr;
  }

  // Sets where entry `i`'s `~N` layers are in their loops: on row N at song
  // row `row`, where the entry starts, or carrying on from the entry before.
  void phases(size_t i, int row) {
    for (Layer& l : entries_[i].layers) {
      if (l.enter < 0) continue;
      const Layer* was = i > 0 ? entering(i - 1, l.id) : nullptr;
      l.phase = was ? was->phase : l.enter - row;
    }
  }

  // The looped part's free layers (entry, layer), each pattern once.
  std::vector<std::pair<size_t, size_t>> free_layers() const {
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t i = static_cast<size_t>(loop_entry_); i < entries_.size(); ++i)
      for (size_t j = 0; j < entries_[i].layers.size(); ++j) {
        const Layer& l = entries_[i].layers[j];
        if (l.at == kFree && (l.enter < 0 || carries(i, l)) &&
            std::none_of(out.begin(), out.end(), [&](const auto& o) { return entries_[o.first].layers[o.second].id == l.id; }))
          out.push_back({i, j});
      }
    return out;
  }

  // A free layer's phase is the song row, and the loop jumps back `span`
  // rows, so the looped span must be whole cycles of every free layer in it.
  bool loops_whole(long span) {
    std::string names;
    long whole = 1;
    const Tok* bad = nullptr;  // the first whose cycle does not fit
    const auto free = free_layers();
    for (const auto& [i, j] : free) {
      const Pattern& p = pats_[static_cast<size_t>(entries_[i].layers[j].id)];
      names += (names.empty() ? "'" : ", '") + p.name + "' (" + std::to_string(p.rows) + " rows)";
      if (whole <= kTrkMaxRows) whole = std::lcm(whole, static_cast<long>(p.rows));
      if (bad || span % p.rows == 0) continue;
      bad = &entries_[i].specs[j].name;
      line_ = entry_lines_[i];
    }
    if (!bad) return enters_whole();
    const std::string fix = whole > kTrkMaxRows
                                ? "no span within 65536 rows is whole loops of them all, so change a layer's length"
                                : "make it " + std::to_string(whole) + " rows or a multiple, the shortest that is whole loops of " + (free.size() > 1 ? "all" : "it");
    return err(*bad, (free.size() > 1 ? "free-running layers " : "free-running layer ") + names +
                         " would jump phase at the loop: the span from '|:' to the end is " + std::to_string(span) + " rows; " + fix),
           false;
  }

  // Whether `~N` layer `l` of entry `i` runs through the loop end to end.
  bool carries(size_t i, const Layer& l) const {
    const Layer *a = entering(static_cast<size_t>(loop_entry_), l.id), *z = entering(entries_.size() - 1, l.id);
    return a && z && i == static_cast<size_t>(loop_entry_) && a->phase == z->phase;
  }

  // A `~N` layer that rests in the loop: the step at '|:' must play it from
  // the row it is due on when the song comes round.
  bool enters_whole() {
    const TrkSong& song = out_.song;
    const Entry& e = entries_[static_cast<size_t>(loop_entry_)];
    for (size_t j = 0; j < e.layers.size(); ++j) {
      const Layer& l = e.layers[j];
      if (l.enter < 0) continue;
      const Pattern& p = pats_[static_cast<size_t>(l.id)];
      const Layer* last = entering(entries_.size() - 1, l.id);
      const int due = last ? (song.length() + last->phase) % p.rows : l.enter;
      const int now = (song.step_start[static_cast<size_t>(song.loop)] + l.phase) % p.rows;
      if (due == now) continue;
      line_ = entry_lines_[static_cast<size_t>(loop_entry_)];
      return err(e.specs[j].name, "free-running layer '" + p.name + "' would jump at the loop: when the song comes round it is due on its row " +
                                      std::to_string(due) + ", but the step at '|:' plays it from row " + std::to_string(now) +
                                      "; leave it out of the step before '|:' or of the last step, or change their lengths"),
             false;
    }
    return true;
  }

  // Finds what each track plays on one step's rows (the entry's repeat
  // `rep`) from song row `row`; returns the next step's row.
  int play(const Entry& e, int rep, int row, std::vector<Cue>& cue) {
    const int step = row, end = row + pats_[static_cast<size_t>(e.layers[0].id)].rows;
    for (; row < end; ++row)
      for (const Layer& l : e.layers)
        if (l.at < 0) cues(l, rep, l.at == kFree ? row + l.phase : row - step, &cue[cell_at(row, 0)]);
    for (const Layer& l : e.layers)
      if (l.at >= 0) lay(e, l, rep, step, {0, end}, cue);
    return end;
  }

  // What looping layer `l` plays on step row `r` (row of its run, if free),
  // per track, when its entry is on repeat `rep`.
  void cues(const Layer& l, int rep, int r, Cue* cue) const {
    const int rows = pats_[static_cast<size_t>(l.id)].rows;
    const int id = playing(l, l.at == kFree ? r / rows : rep * l.loops + r / rows);
    if (id < 0) return;
    const Pattern& p = pats_[static_cast<size_t>(id)];
    const size_t base = static_cast<size_t>(r % rows) * p.tracks.size();
    for (size_t c = 0; c < p.tracks.size(); ++c) cue[p.tracks[c]] = {&p.ev[base + c], &l, p.key, id};
  }

  // Lays overlay `l` of entry `e`, whose step starts on song row `step`, on
  // the song rows of `span`: only its non-empty events, unless it is solo.
  void lay(const Entry& e, const Layer& l, int rep, int step, std::pair<int, int> span, const std::vector<Cue>& cue) {
    const int id = playing(l, rep), start = step + l.at - l.lead;
    if (id < 0) return;
    const Pattern& p = pats_[static_cast<size_t>(id)];
    Pattern& named = pats_[static_cast<size_t>(l.id)];
    (start < span.first ? named.cut : named.led) = true;
    const int end = std::min(start + p.rows, span.second);
    for (int row = std::max(start, span.first); row < end; ++row) {
      const Event* ev = &p.ev[static_cast<size_t>(row - start) * p.tracks.size()];
      for (const int tr : p.tracks) {
        const Event& x = *ev++;
        const bool under_later = row >= step && cue[cell_at(row, static_cast<size_t>(tr))].l > &l;
        if (!under_later && (l.solo || !blank(x))) over_[static_cast<size_t>(tr)].push_back({row, end, row == start, {&x, &l, p.key, id}});
      }
      for (size_t tr = 0; tr < tracks_.size() && l.solo; ++tr)
        if (!plays(p, tr) && (row < step || below(e, l, tr))) over_[tr].push_back({row, end, row == start || row == step, {nullptr, &l}});
    }
  }

  static bool plays(const Pattern& p, size_t tr) { return std::count(p.tracks.begin(), p.tracks.end(), static_cast<int>(tr)) > 0; }

  // Whether a layer before `l` in its group plays track `tr`.
  bool below(const Entry& e, const Layer& l, size_t tr) const {
    return std::any_of(e.layers.data(), &l, [&](const Layer& x) { return plays(pats_[static_cast<size_t>(x.id)], tr); });
  }

  // Pickups into the loop's first step sound again before the wrap. Then
  // puts each track's overlay events in row order, a later step's on top.
  bool pickups(const std::vector<Cue>& cue) {
    const TrkSong& song = out_.song;
    if (song.loop >= 0) {
      const Entry& e = entries_[static_cast<size_t>(loop_entry_)];
      for (const Layer& l : e.layers)
        if (l.lead) lay(e, l, 0, song.length(), {song.step_start[static_cast<size_t>(song.loop)], song.length()}, cue);
    }
    for (auto& o : over_) std::stable_sort(o.begin(), o.end(), [](const Over& a, const Over& b) { return a.row < b.row; });
    for (size_t i = 0; i < entries_.size(); ++i)
      for (size_t j = 0; j < entries_[i].layers.size(); ++j) {
        const Layer& l = entries_[i].layers[j];
        const Pattern& p = pats_[static_cast<size_t>(l.id)];
        if (!l.lead || !p.cut || p.led) continue;
        line_ = entry_lines_[i];
        return err(entries_[i].specs[j].name, "pickup '" + p.name + "' starts " + std::to_string(l.lead) +
                                                  " rows before its step, but the song has fewer rows before it; put a step in front, or play '" +
                                                  p.name + "' as a step of its own"),
               false;
      }
    return true;
  }

  // How late track `tr` plays what `c` holds, in rows.
  float late(size_t tr, const Cue& c) const { return tracks_[tr].late + (c.e ? c.e->delay : 0.0f); }

  // Writes what track `v`'s last note still does before `until` into the
  // hits of song row `row`, and follows it.
  void drain(Voice& v, int row, double until) {
    size_t n = 0;
    for (; n < v.tail.size() && v.tail[n].t() < until - kSame; ++n) {
      TrkHit h = v.tail[n].h;
      h.at -= static_cast<float>(row - v.tail[n].row);
      v.s.voct = h.voct;
      v.s.on = h.on;
      v.s.slide = h.slide;
      out_.song.hits.push_back(h);
    }
    v.tail.erase(v.tail.begin(), v.tail.begin() + static_cast<std::ptrdiff_t>(n));
  }

  // Track `tr`'s values as the lower layers alone write them, ramps and all:
  // what an overlay's values go back to.
  void under(size_t tr, const std::vector<Cue>& cue) {
    Voice v;
    for (int row = 0; row < out_.song.length(); ++row) {
      const Cue& c = cue[cell_at(row, tr)];
      if (c.e) apply(c, tones(tr, row), v.s);
      out_.song.rows[cell_at(row, tr)] = v.s;
      if (c.e) glide(tr, *c.e, row, v);
    }
    land(tr, v, true);
  }

  // The overlay events on `row`, and whether they replace what is under them:
  // a note does, a solo's empty cell does, a value alone merges.
  Stack stack(size_t tr, const Cue& c, int row, size_t from) const {
    const std::vector<Over>& all = over_[tr];
    Stack st{from, from};
    bool noted = c.e && c.e->kind != Kind::None;
    for (; st.end < all.size() && all[st.end].row == row; ++st.end) {
      const Cue& o = all[st.end].c;
      const bool note = o.e && o.e->kind != Kind::None;
      if (o.e ? note || o.l->solo : noted) {
        st = {st.end, st.end, true};
        noted = false;
      }
      noted = noted || note;
      if (o.e) st.set = static_cast<Bits>(st.set | o.e->set);
    }
    return st;
  }

  // The one event of `st` over `c` that is a note, slur or off, if any.
  Cue striking(size_t tr, const Cue& c, const Stack& st) const {
    if (!st.drop && strikes(c)) return c;
    for (size_t i = st.live; i < st.end; ++i)
      if (strikes(over_[tr][i].c)) return over_[tr][i].c;
    return {};
  }
  // The same for any song row.
  Cue struck(size_t tr, const std::vector<Cue>& cue, int row) const {
    const auto from = std::lower_bound(over_[tr].begin(), over_[tr].end(), row, [](const Over& o, int r) { return o.row < r; });
    const Cue& c = cue[cell_at(row, tr)];
    return striking(tr, c, stack(tr, c, row, static_cast<size_t>(from - over_[tr].begin())));
  }

  // Gives each field no overlay holds the lower layers' value (`rows` still
  // has it). An overlay's hold ends where those write the field, or play a
  // note once the overlay is over: an `x` under it still takes its pitch. A
  // dropped event's own values stay unheard.
  static bool strikes(const Cue& c) { return c.e && c.e->kind != Kind::None; }
  static bool takes_back(const Cue& c, int f, int row, const Voice& v) {
    return c.e && (((c.e->set >> f) & 1u) || (sounds(*c.e) && row >= v.until[f]));
  }
  void values(size_t tr, const Cue& c, int row, const Stack& st, Voice& v) {
    for (int f = kNote; f < kFieldCount; ++f) {
      const auto bit = static_cast<Bits>(1u << f);
      const float to = field_of(out_.song.rows[cell_at(row, tr)], f);
      spell(c, f, to, tr, row, v.below);
      if (st.drop && c.e && (c.e->set & bit)) v.held |= bit;
      else if (!st.drop && !(st.set & bit) && takes_back(c, f, row, v)) v.held &= static_cast<Bits>(~bit);
      // A pitch moves with its note, maybe later than this row.
      if ((v.held & bit) || (f == kNote && (st.drop || !strikes(c)))) continue;
      respell(v.cell, v.below, f);
      if (v.glide[f].e) climb(tr, f, v.glide[f].row, row, to);
      v.glide[f] = {};
      field_of(v.s, f) = to;
    }
  }

  // Track `tr` plays the event of `c`.
  void sound(size_t tr, const Cue& c, int row, Voice& v) {
    const TrkRow was = v.s;
    v.cue = c;
    blind(*c.e, v);
    apply(c, tones(tr, row), v.s);
    kept(tr, *c.e, was, v);
    if (c.e->kind != Kind::None) v.note = c;
  }

  void overlaid(size_t tr, const Over& o, int row, Voice& v) {
    if (!o.c.e) return;
    sound(tr, o.c, row, v);
    glide(tr, *o.c.e, row, v);
    v.held = static_cast<Bits>(v.held | o.c.e->set);
    for (int f = kNote; f < kFieldCount; ++f)
      if ((o.c.e->set >> f) & 1u) {
        v.until[f] = o.end;
        spell(o.c, f, field_of(v.s, f), tr, row, v.cell);
      }
  }

  // Whether a solo overlay of `st` starts on this row.
  bool cuts(size_t tr, const Stack& st) const {
    const std::vector<Over>& all = over_[tr];
    return std::any_of(all.begin() + static_cast<std::ptrdiff_t>(st.live), all.begin() + static_cast<std::ptrdiff_t>(st.end),
                       [](const Over& o) { return o.first && o.c.l->solo; });
  }

  static bool same_values(TrkRow a, TrkRow b) {
    for (int f = kVel; f < kFieldCount; ++f)
      if (field_of(a, f) != field_of(b, f)) return false;
    return true;
  }

  // Whether anything but a note happens on this row, from the state `was` on.
  static bool moves(const Cue& c, const Stack& st, const TrkRow& was, const Voice& v) {
    return (c.e && !blank(*c.e)) || st.end > v.at || !same_values(was, v.s) ||
           std::any_of(std::begin(v.glide), std::end(v.glide), [](const Glide& g) { return g.e; });
  }

  // Follows the last note up to where row `row`'s change lands, its note `n`
  // or a solo's silence cutting the rest of it short; returns that point.
  float arrive(size_t tr, const Cue& c, Cue& n, const Stack& st, int row, Voice& v) {
    static const Event kCut{.kind = Kind::Off};
    v.s.retrig = false;
    v.s.delay = 0.0f;
    v.s.ratchet = 1;
    v.s.chance = 1.0f;
    const bool cut = !n.e && cuts(tr, st);
    if (cut) n.e = &kCut;
    const Cue by = n.e ? n : c.e || st.end == st.live ? c : over_[tr][st.end - 1].c;
    const float at = std::max(late(tr, by), static_cast<float>(v.last - row));
    drain(v, row, row + (n.e ? static_cast<double>(at) : 2 * kSame));
    if (n.e) v.tail.clear();
    v.s.on = v.s.on && !cut;
    return at;
  }

  // Track `tr` on song row `row`: what an earlier note still does up to here
  // (all of it before this row's own note, which cuts the rest short), then
  // the row's event and the overlays on it, never before the event ahead.
  void tick(size_t tr, const Cue& c, int row, Voice& v) {
    const Stack st = stack(tr, c, row, v.at);
    Cue n = striking(tr, c, st);
    const float at = arrive(tr, c, n, st, row, v);
    const float low = out_.song.rows[cell_at(row, tr)].voct;
    TrkRow was = v.s;
    if (c.e || st.end > v.at) {
      leave(tr, v, false);
      if (c.e && !st.drop) sound(tr, c, row, v);
    } else if (v.s.on && v.tail.empty()) {
      ++v.rings;
    }
    values(tr, c, row, st, v);
    for (size_t i = st.live; i < st.end; ++i) overlaid(tr, over_[tr][i], row, v);
    const bool changes = moves(c, st, was, v);
    if (n.e == c.e && !(v.held & 1u)) was.voct = v.low;  // the lower layers' own pitch
    if (n.e && !n.e->tuplet.empty()) spread(n, tones(tr, row), was, row, at, v);
    else if (n.e || changes) strike(n.e, row, at, v);
    v.at = st.end;
    v.low = low;
    out_.song.rows[cell_at(row, tr)] = v.s;
    out_.cells[cell_at(row, tr)] = v.cell;
  }

  // Notes how the value `val` that cue `c` writes to field `f`, if it does, is
  // to be printed.
  void spell(const Cue& c, int f, float val, size_t tr, int row, TrkCell& cell) const {
    if (!c.e || !((c.e->set >> f) & 1u)) return;
    const unsigned bit = 1u << f;
    respell(cell, {.set = static_cast<Bits>(bit), .pitch = c.e->pitch, .flat = static_cast<Bits>(flat(c, f, val, tr, row) ? bit : 0u)}, f);
  }
  static void respell(TrkCell& to, const TrkCell& from, int f) {
    const unsigned bit = 1u << f;
    const auto put = [&](Bits& x, Bits y) { x = static_cast<Bits>((x & ~bit) | (y & bit)); };
    put(to.set, from.set);
    put(to.pitch, from.pitch);
    put(to.flat, from.flat);
  }

  // Whether pitch `v` of field `f` is spelled with a flat: as written; if it
  // was moved, by the key its pattern was written in, moved by the same `^N`;
  // with no key, by the accidental written, else by the song's commoner one.
  bool flat(const Cue& c, int f, float v, size_t tr, int row) const {
    const Event& e = *c.e;
    if (const int k = e.tone[f] - 1; k >= 0) {  // a chord tone as it is: its source's
      const size_t i = static_cast<size_t>(k / kTones % 2), src = static_cast<size_t>(tracks_[tr].src[i]);
      const int sf = std::array{kNote, kCva, kCvb, kCvd}[static_cast<size_t>(k % kTones)];
      const int from = k < 2 * kTones ? row : ahead_[i][static_cast<size_t>(row)];
      if (v == tones(tr, row)[e.tone[f]]) return (out_.cells[cell_at(from, src)].flat >> sf) & 1u;
    }
    if (e.acc[f] && (c.key < 0 || v == e.v[f])) return e.acc[f] > 0;
    const int up = c.l->shift + c.l->outer + pats_[static_cast<size_t>(c.pat)].up;
    return c.key < 0 ? flats_ > 0 : flat_in(v, keys_[static_cast<size_t>(c.key)], up);
  }

  // The hit that puts a track in the state `s`, `at` into the row.
  static TrkHit hit(const TrkRow& s, float at) {
    return {.at = at, .voct = s.voct, .note = true, .art = s.retrig, .on = s.on, .slide = s.slide};
  }
  // The note of `h` runs out.
  static void release(int row, TrkHit h, Voice& v) {
    h.art = h.on = h.values = false;
    h.chance = -1.0f;
    v.tail.push_back({row, h});
  }

  // Lands row `row`'s change `at` into it, with note `e` if it has one: a
  // ratchet's further hits and the end of its length follow. A length under
  // a row is each ratchet hit's share of its own slot.
  void strike(const Event* e, int row, float at, Voice& v) {
    v.last = row + static_cast<double>(at);
    TrkHit h = hit(v.s, at);
    h.values = true;
    if (!e) h.note = h.art = false;
    else v.s.delay = at;
    if (e && h.art) h.chance = e->chance;
    out_.song.hits.push_back(h);
    if (!e) return;
    const bool each = e->ratchet > 1 && e->len > 0.0f && e->len < 1.0f;
    h.values = false;
    h.chance = -1.0f;
    h.rest = 1.0f - e->delay;
    h.slots = static_cast<std::uint8_t>(e->ratchet);
    for (int k = 0; k < e->ratchet; ++k) {
      h.slot = static_cast<float>(k);
      if (k > 0) v.tail.push_back({row, h});
      h.slot += e->len;
      if (each) release(row, h, v);
    }
    h.slot = 0.0f;
    h.at += e->len;
    if (!h.on || e->len <= 0.0f || each) return;
    const double end = row + static_cast<double>(h.time());  // a shifted ratchet may outrun it
    std::erase_if(v.tail, [&](const Tail& x) { return x.t() >= end - kSame; });
    release(row, h, v);
  }

  // Row `row`'s tuplet: its notes spread over its length, from `at` on. The
  // row's values land with the first, whose state before was `was`.
  void spread(const Cue& c, const Tones& tones, const TrkRow& was, int row, float at, Voice& v) {
    v.last = row + static_cast<double>(at);
    const std::vector<Event>& notes = c.e->tuplet;
    TrkRow s = was;
    float roll = c.e->chance;
    for (size_t k = 0; k < notes.size(); ++k) {
      s.retrig = false;
      if (notes[k].kind != Kind::None) apply({&notes[k], c.l, c.key, c.pat}, tones, s);
      else if (k > 0) continue;
      TrkHit h = hit(s, at + c.e->len * static_cast<float>(k) / static_cast<float>(notes.size()));
      if (s.retrig) h.chance = std::exchange(roll, -1.0f);
      h.values = k == 0;
      if (k > 0) { v.tail.push_back({row, h}); continue; }
      out_.song.hits.push_back(h);
      v.s.delay = at;
      v.s.voct = s.voct;
      v.s.on = s.on;
      v.s.slide = s.slide;
      v.s.retrig = s.retrig;
    }
    if (s.on) release(row, hit(s, at + c.e->len), v);
  }

  // Reports what track `tr` left hanging when a pattern takes it up again,
  // and at the song's end (`last`) lands the ramps still open.
  void leave(size_t tr, Voice& v, bool last) {
    if (v.rings >= kRingRows && (v.holds || v.note.e->kind != Kind::Hit)) rang(tr, v);
    v.rings = 0;
    if (last) land(tr, v, false);
  }

  // Whether an `x` on track `tr` may hold a sound, so that its length is
  // heard: a plain drum track writes no pitch, no cv (a slice, a chord) and
  // no length by hand. An `off` tells nothing: hats are choked with it.
  bool holds(size_t tr) const {
    const auto held = [](const Event& e) {
      return e.kind == Kind::Note || e.kind == Kind::Slur || e.set >> kCva || e.word.s.find(':') != std::string_view::npos;
    };
    for (const Pattern& p : pats_)
      for (size_t i = 0; i < p.ev.size(); ++i)
        if (p.tracks[i % p.tracks.size()] == static_cast<int>(tr) && held(p.ev[i])) return true;
    return false;
  }

  // The pattern row of the event `c` plays.
  int row_of(const Cue& c) const {
    const Pattern& p = pats_[static_cast<size_t>(c.pat)];
    return static_cast<int>(static_cast<size_t>(c.e - p.ev.data()) / p.tracks.size());
  }

  // The last row `c`'s pattern played, if the step's end kept it from a later
  // row that would have ended the note; else -1.
  int cut_after(const Cue& c) const {
    const Pattern& p = pats_[static_cast<size_t>(c.pat)];
    for (size_t i = static_cast<size_t>(c.e - p.ev.data()) + p.tracks.size(); i < p.ev.size(); i += p.tracks.size())
      if (p.ev[i].kind != Kind::None) return row_of(c);
    return -1;
  }

  // Warns of the note `v` left ringing, once per line of notes: those that
  // end together (a chord and its bass) are fixed together.
  void rang(size_t tr, const Voice& v) {
    const Event& e = *v.note.e;
    if (!rang_.insert(e.word_line).second) return;
    const int cut = cut_after(v.cue);
    const std::string stops = cut < 0 ? " rows after the pattern stops"
                                      : " rows after the step's end cuts '" + pats_[static_cast<size_t>(v.cue.pat)].name +
                                            "' short after row " + std::to_string(cut);
    out_.warnings.push_back({e.word_line, e.word.col,
                             "'" + std::string(e.word.s) + "' on row " + std::to_string(row_of(v.note)) + " of '" +
                                 pats_[static_cast<size_t>(v.note.pat)].name + "', track '" + tracks_[tr].name +
                                 "', has no length and rings on for " + std::to_string(v.rings) + stops +
                                 " (end it with 'off' or a length: " + (e.kind == Kind::Hit ? "x" : "C4") + ":4, 'len 4')",
                             {}});
  }

  // Ends the ramps still open at the song's end: on the next value an overlay
  // writes (`low`: the lower layers' ramps, which know nothing of those yet),
  // which then holds, or on the value the loop returns to.
  void land(size_t tr, Voice& v, bool low) {
    const TrkSong& song = out_.song;
    const int end = song.length(), back = song.loop < 0 ? end : song.step_start[static_cast<size_t>(song.loop)];
    for (int f = kVel; f < kFieldCount; ++f) {
      const Glide g = v.glide[f];
      if (!g.e) continue;
      const auto o = std::find_if(over_[tr].begin(), over_[tr].end(), [&](const Over& x) { return low && x.row > g.row && x.c.e && written(*x.c.e, f); });
      if (o != over_[tr].end()) {
        TrkRow s;
        apply(o->c, tones(tr, o->row), s);
        climb(tr, f, g.row, o->row, field_of(s, f));
        for (int r = o->row; r < end; ++r) field_of(out_.song.rows[cell_at(r, tr)], f) = field_of(s, f);
      } else if (g.row > back) {
        climb(tr, f, g.row, end, field_of(out_.song.rows[cell_at(back, tr)], f));
      } else {
        line_ = g.e->line;
        err(g.e->col, std::string("a ramp '>' glides to the next number or note written in its ") + kFields[f] + " field; none follows");
      }
    }
  }

  // Field `f` of track `tr` in a line from its value on row `from` to `to` on
  // row `end`, on the rows between.
  void climb(size_t tr, int f, int from, int end, float to) {
    const float a = field_of(out_.song.rows[cell_at(from, tr)], f);
    for (int r = from + 1; r < end; ++r)
      field_of(out_.song.rows[cell_at(r, tr)], f) = a + (to - a) * static_cast<float>(r - from) / static_cast<float>(end - from);
  }

  // Reports (once a track) a new chord, spelled in some of cva, cvb and cvd,
  // that leaves a later one holding a note of another chord. `was` is the
  // row before.
  void kept(size_t tr, const Event& e, const TrkRow& was, Voice& v) {
    constexpr unsigned kChordCols = 1u << kCva | 1u << kCvb | 1u << kCvd;
    const unsigned held = v.names & ~e.set, spelled = e.pitch & kChordCols;
    v.names = static_cast<Bits>(held | e.pitch);
    const unsigned left = held & kChordCols & ~(std::bit_ceil(spelled + 1) - 1);  // past the last one spelled
    if (v.stale || !spelled || !left || !differ(v.s, was) || !(e.set & (1u << kNote))) return;
    v.stale = true;
    const int f = std::countr_zero(left);
    warn(e.word_line, "this chord on track '" + tracks_[tr].name + "' leaves " + kFields[f] + " holding " + dsl::note_name(field_of(v.s, f)) +
                     " from an earlier chord (write its note too, or use a chord name, which fills every column: E3m)");
  }

  // Notes an `x` that comes before any pitch of track `tr`.
  static void blind(const Event& e, Voice& v) {
    if (e.set & (1u << kNote)) v.tuned = true;
    else if (e.kind == Kind::Hit && !v.tuned && !v.blind) v.blind = e.word_line;
  }
  // Reports it at the song's end if the track has pitches; drums never do.
  void untuned(const Track& t, const Voice& v) {
    if (v.blind && (v.tuned || !t.src.empty()))
      warn(v.blind, "'x' on track '" + t.name + "' sounds before any pitch is written there, so it plays A3 (write the first note as a pitch: C3, or t1 with 'from')");
  }

  // Closes track `tr`'s open ramps on the values event `e` writes on `row`,
  // and opens those it starts. A ramp that comes round to its own start (its
  // pattern loops) carries on, one climb over all the repeats.
  void glide(size_t tr, const Event& e, int row, Voice& v) {
    for (int f = kVel; f < kFieldCount; ++f) {
      if (!written(e, f)) continue;
      Glide& g = v.glide[f];
      const float to = field_of(v.s, f);
      if (g.e == &e && field_of(out_.song.rows[cell_at(g.row, tr)], f) == to) continue;
      if (g.e) climb(tr, f, g.row, row, to);
      g = {(e.ramp >> f) & 1u ? &e : nullptr, row};
    }
  }

  // What `t1`..`t8` read on `row` for track `tr`, then `n1`..`n8`.
  Tones tones(size_t tr, int row) const {
    Tones t{};
    for (size_t i = 0; i < ahead_.size(); ++i)
      for (const bool next : {false, true}) {
        const int r = next ? ahead_[i][static_cast<size_t>(row)] : row;
        const TrkRow& s = out_.song.rows[cell_at(r, static_cast<size_t>(tracks_[tr].src[i]))];
        size_t at = 1 + kTones * (i + 2 * next);
        for (const float v : {s.voct, s.cva, s.cvb, s.cvd}) t[at++] = v;
      }
    return t;
  }

  // The layer's `^N` shifts the note and the cv values written as pitches;
  // chord tones add to the source track's resolved values on this row, so
  // an enclosing section's `^N` (already in the source) skips them.
  // Scale steps count in the key as written, before any semitone shift, so
  // a section's key change carries its scale along.
  void apply(const Cue& c, const Tones& tones, TrkRow& s) const {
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
    if (e.kind != Kind::None) {
      s.retrig = e.kind == Kind::Note || e.kind == Kind::Hit;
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
  int flats_ = 0;  // `b`s written less `s`s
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
  std::set<std::string> far_;  // tracks whose out-of-range number has been reported
  std::set<int> rang_;  // lines whose ringing note has been reported
  Bits filled_ = 0;      // the columns this cell's note token wrote as a chord
  unsigned mixed_ = 0;   // tracks reported by mixed()
  std::vector<std::vector<int>> ahead_;  // ahead() of the current track's sources
  std::vector<std::vector<Over>> over_;  // per track, the overlays' events
};

}  // namespace

TrkParse parse_trk(std::string_view text) { return Parser().run(text); }

}  // namespace ms::io

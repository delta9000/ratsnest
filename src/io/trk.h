#pragma once
// The `.trk` song format read by the `tracker` module; see
// docs/superpowers/specs/2026-10-21-tracker-design.md. Parsing and flattening
// run off the audio thread; the result is plain arrays the module indexes.
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include "dsl/diag.h"

namespace ms::io {

constexpr int kTrkTracks = 16;        // output banks voct1..16, gate1..16, ...
constexpr int kTrkMaxRows = 65536;    // whole flattened song
constexpr int kTrkMaxPatternRows = 1024;
constexpr int kTrkMaxRatchet = 16;    // hits in one row (`x*4`)

// One track's resolved state on one row: the held values, whether a note
// sounds (after the row's own note or off, else as the row begins), and
// whether this row re-articulates it (new note or `x`). A tuplet's row shows
// its first note. The row's change lands `delay` (a fraction of the row, the
// track's `late` included; negative is early) after its clock edge; a
// re-articulation hits `ratchet` times across the rest of the row and sounds
// with probability `chance`. Those three are per row, never held.
struct TrkRow {
  float voct = 0.0f, vel = 1.0f, cva = 0.0f, cvb = 0.0f, cvd = 0.0f;
  float cve = 0.0f, cvf = 0.0f, cvg = 0.0f, cvh = 0.0f;
  float delay = 0.0f, chance = 1.0f;
  int ratchet = 1;
  bool on = false, retrig = false;
  bool slide = false;  // the sounding note was slurred into (`~D4`)
};

// One change inside a row: a note, an off, a ratchet's or tuplet's next hit,
// a length running out, or values alone. It lands `at` into its row, plus
// `slot` of the `slots` equal parts of `rest`, all in rows.
struct TrkHit {
  float at = 0.0f, slot = 0.0f, rest = 0.0f;
  float voct = 0.0f, chance = -1.0f;  // chance < 0: goes with the hit before
  std::uint8_t slots = 1;
  bool values = false;             // the row's own change: lands its vel, cva..
  bool note = false;               // sets voct, on and slide
  bool art = false, on = false, slide = false;  // art: re-articulates
  float time() const { return at + slot * rest / static_cast<float>(slots); }
};

struct TrkSong {
  int tracks = 0;
  std::vector<TrkRow> rows;      // song row * tracks + track
  // What each track plays, in time order: those of row r of track t are
  // hits[hit_at(r, t)] up to hits[hit_at(r + 1, t)]. A negative time is
  // early: it sounds in the row before.
  std::vector<TrkHit> hits;
  std::vector<int> hit_start;    // track * length + row, + total
  std::vector<int> step_start;   // first song row of each order step, + total
  std::vector<int> step_pattern; // file index of each step's first pattern
  int loop = -1;                 // step the song returns to; -1 = it ends
  int steps() const { return static_cast<int>(step_pattern.size()); }
  int length() const { return step_start.empty() ? 0 : step_start.back(); }
  int hit_at(int row, int t) const { return hit_start[static_cast<size_t>(t) * static_cast<size_t>(length()) + static_cast<size_t>(row)]; }
};

// How one track's values on one row were written, for printing (trk_list.h).
// Bit f is note, vel, cva, cvb, cvd, cve..cvh: `set` so far in the song, as a
// `pitch` rather than a number, and that pitch spelled with a `flat`.
struct TrkCell { std::uint16_t set = 0, pitch = 0, flat = 0; };

struct TrkParse {
  TrkSong song;
  std::vector<TrkCell> cells;  // one per song.rows
  std::vector<std::string> step_sections;  // those each step names, as `verse: `
  Diags errors;    // the first error, with line:col; file left empty
  Diags warnings;  // what is legal but probably not meant, without errors
  std::vector<std::string> track_names, pattern_names;
  std::vector<std::vector<std::string>> track_fields;  // as declared: note, vel, cva..
  std::vector<int> track_lines;   // where each is declared
  std::set<std::string> sources;  // the tracks others read chord tones `from`
  bool ok() const { return errors.empty(); }
};

TrkParse parse_trk(std::string_view text);

}  // namespace ms::io

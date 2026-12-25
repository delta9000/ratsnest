// The .trk song format: every syntax element, every diagnostic with
// line:col, and mutation fuzzing (rule 6: report, never crash or hang).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <doctest/doctest.h>
#include "dsl/lexer.h"
#include "io/trk.h"

using ms::io::parse_trk;
using ms::io::TrkRow;
using ms::io::TrkSong;

namespace {

TrkSong ok(const std::string& text) {
  auto r = parse_trk(text);
  INFO(text);
  REQUIRE_MESSAGE(r.ok(), (r.errors.empty() ? "" : r.errors[0].msg));
  return r.song;
}

const TrkRow& at(const TrkSong& s, int row, int track) {
  return s.rows[static_cast<size_t>(row * s.tracks + track)];
}

// The first error's line, col and message fragment.
void fails(const std::string& text, int line, int col, const std::string& msg) {
  auto r = parse_trk(text);
  INFO(text);
  REQUIRE(r.errors.size() == 1);
  CHECK(r.errors[0].line == line);
  CHECK(r.errors[0].col == col);
  CHECK_MESSAGE(r.errors[0].msg.find(msg) != std::string::npos, r.errors[0].msg);
  CHECK(r.song.length() == 0);
}

const char* kHead = "track a note vel cva cvb\n";

}  // namespace

TEST_CASE("trk: a minimal song flattens to one row per pattern row") {
  auto s = ok("track a note\npattern p 4\n| C4\norder p\n");
  CHECK(s.tracks == 1);
  CHECK(s.length() == 4);
  CHECK(s.steps() == 1);
  CHECK(s.loop == -1);
  CHECK(at(s, 0, 0).voct == doctest::Approx(0.25f));  // C4 is 3 semitones over A3
  CHECK(at(s, 0, 0).on);
  CHECK(at(s, 0, 0).retrig);
  CHECK(at(s, 3, 0).on);        // a note holds until changed
  CHECK_FALSE(at(s, 1, 0).retrig);
}

TEST_CASE("trk: note spellings are the DSL's, always v/oct") {
  auto s = ok(std::string(kHead) +
              "pattern p 6\n| A3\n| Cs4\n| Bb3\n| A4v\n| -0.5\n| .25\norder p\n");
  CHECK(at(s, 0, 0).voct == doctest::Approx(0.0f));
  CHECK(at(s, 1, 0).voct == doctest::Approx(4.0f / 12));
  CHECK(at(s, 2, 0).voct == doctest::Approx(1.0f / 12));
  CHECK(at(s, 3, 0).voct == doctest::Approx(1.0f));
  CHECK(at(s, 4, 0).voct == doctest::Approx(-0.5f));
  CHECK(at(s, 5, 0).voct == doctest::Approx(0.25f));
}

TEST_CASE("trk: empty cells, off, x, slur and held values") {
  auto s = ok(std::string(kHead) +
              "pattern p 8\n"
              "| D4 .5 1 C4\n"   // 0 note, vel, cva, cvb as a note name
              "| ...\n"          // 1 empty: everything holds
              "| ~E4\n"          // 2 slur: pitch moves, no re-articulation
              "| x . 2\n"        // 3 x: re-articulate at the held pitch
              "| ===\n"          // 4 off
              "| --- .9\n"       // 5 empty note, vel changes while off
              "| ~F4\n"          // 6 slur from silence starts a note
              "| off\n"
              "order p\n");
  CHECK(at(s, 1, 0).voct == doctest::Approx(5.0f / 12));
  CHECK(at(s, 1, 0).vel == doctest::Approx(0.5f));
  CHECK(at(s, 1, 0).cva == doctest::Approx(1.0f));
  CHECK(at(s, 1, 0).cvb == doctest::Approx(0.25f));
  CHECK(at(s, 1, 0).on);
  CHECK_FALSE(at(s, 1, 0).retrig);
  CHECK(at(s, 2, 0).voct == doctest::Approx(7.0f / 12));
  CHECK(at(s, 2, 0).on);
  CHECK_FALSE(at(s, 2, 0).retrig);
  CHECK(at(s, 3, 0).retrig);
  CHECK(at(s, 3, 0).voct == doctest::Approx(7.0f / 12));
  CHECK(at(s, 3, 0).cva == doctest::Approx(2.0f));
  CHECK_FALSE(at(s, 4, 0).on);
  CHECK(at(s, 5, 0).vel == doctest::Approx(0.9f));
  CHECK_FALSE(at(s, 5, 0).on);
  CHECK(at(s, 6, 0).on);
  CHECK_FALSE(at(s, 6, 0).retrig);
  CHECK_FALSE(at(s, 7, 0).on);
}

TEST_CASE("trk: defaults before anything is written") {
  auto s = ok(std::string(kHead) + "pattern p 1\norder p\n");
  CHECK(at(s, 0, 0).voct == 0.0f);
  CHECK(at(s, 0, 0).vel == 1.0f);
  CHECK(at(s, 0, 0).cva == 0.0f);
  CHECK(at(s, 0, 0).cvb == 0.0f);
  CHECK_FALSE(at(s, 0, 0).on);
}

TEST_CASE("trk: fields follow the track's declared order; trailing ones may be omitted") {
  auto s = ok("track k note\ntrack m cvb cva\n"
              "pattern p 2\n| x | 3 4\n| | 5\norder p\n");
  CHECK(s.tracks == 2);
  CHECK(at(s, 0, 0).on);
  CHECK(at(s, 0, 1).cvb == doctest::Approx(3.0f));
  CHECK(at(s, 0, 1).cva == doctest::Approx(4.0f));
  CHECK(at(s, 1, 1).cvb == doctest::Approx(5.0f));
  CHECK(at(s, 1, 1).cva == doctest::Approx(4.0f));
}

TEST_CASE("trk: row labels make sparse patterns; unlabelled rows follow on") {
  auto s = ok("track a cva\npattern p 8\n02 | 1\n| 2\n6 | 3\norder p\n");
  CHECK(at(s, 0, 0).cva == 0.0f);
  CHECK(at(s, 2, 0).cva == 1.0f);
  CHECK(at(s, 3, 0).cva == 2.0f);
  CHECK(at(s, 5, 0).cva == 2.0f);
  CHECK(at(s, 6, 0).cva == 3.0f);
  CHECK(at(s, 7, 0).cva == 3.0f);
}

TEST_CASE("trk: comments, blank lines, trailing bars and CRLF") {
  auto s = ok("# a song\r\n\r\ntrack a cva   # one lane\r\n"
              "pattern p 2 # two rows\r\n|1|# trailing bar then comment\r\n"
              "| 2 |\r\norder p # done\r\n");
  CHECK(at(s, 0, 0).cva == 1.0f);
  CHECK(at(s, 1, 0).cva == 2.0f);
}

TEST_CASE("trk: a pattern header picks and orders its tracks") {
  auto s = ok("track a cva\ntrack b cva\ntrack c cva\n"
              "pattern p 1 c a\n| 3 | 1\norder p\n");
  CHECK(at(s, 0, 0).cva == 1.0f);
  CHECK(at(s, 0, 1).cva == 0.0f);
  CHECK(at(s, 0, 2).cva == 3.0f);
}

TEST_CASE("trk: layers stack; the first sets the length, the rest loop") {
  auto s = ok("track k note\ntrack h cva\n"
              "pattern long 6 h\n| 1\n03 | 2\n"
              "pattern beat 2 k\n| x\n| off\n"
              "order long+beat\n");
  CHECK(s.length() == 6);
  CHECK(s.step_pattern[0] == 0);
  for (int r = 0; r < 6; ++r) {
    CAPTURE(r);
    CHECK(at(s, r, 0).on == (r % 2 == 0));
    CHECK(at(s, r, 0).retrig == (r % 2 == 0));
  }
  CHECK(at(s, 4, 1).cva == 2.0f);
}

TEST_CASE("trk: a looping layer longer than the step is an error, not a cut") {
  const std::string h = "track h note\ntrack m note\npattern harm 64 h\npattern mel 128 m\n";
  ok(h + "order mel+harm\n");  // longest first: harm loops twice
  fails(h + "order harm+mel\n", 5, 12,
        "layer 'mel' (128 rows) is longer than the step (64 rows, set by 'harm'); "
        "list the longest layer first");
  // A section is checked where it is defined.
  fails(h + "section v harm+mel\norder v\n", 5, 16, "layer 'mel' (128 rows)");
  // Overlays keep their own rule: they may run past the step and are cut.
  auto s = ok(h + "order harm+mel@60\n");
  CHECK(s.length() == 64);
}

TEST_CASE("trk: order lines accumulate, repeat, and mark a loop point") {
  auto s = ok("track a cva\npattern a1 2\n| 1\npattern b2 3\n| 2\n"
              "order a1*2\norder |: b2 a1*3\n");
  CHECK(s.steps() == 6);
  CHECK(s.loop == 2);
  CHECK(s.length() == 2 + 2 + 3 + 6);
  const std::vector<int> starts{0, 2, 4, 7, 9, 11, 13};
  CHECK(s.step_start == starts);
  const std::vector<int> pats{0, 0, 1, 0, 0, 0};
  CHECK(s.step_pattern == pats);
}

TEST_CASE("trk: empty tracks in a step hold, and state carries across steps") {
  auto s = ok("track a note cva\ntrack b cva\n"
              "pattern one 1 a\n| D4 7\npattern two 1 b\n| 9\norder one two\n");
  CHECK(at(s, 1, 0).on);  // track a not in `two`: its note holds
  CHECK(at(s, 1, 0).cva == 7.0f);
  CHECK_FALSE(at(s, 1, 0).retrig);
  CHECK(at(s, 1, 1).cva == 9.0f);
}

TEST_CASE("trk: diagnostics carry line and column") {
  const std::string h = "track a note vel\n";
  fails("trak a note\n", 1, 1, "unknown directive 'trak'");
  fails("track a note\n  C4\n", 2, 3, "unknown directive 'C4'");
  fails("track a note\n| C4\n", 2, 1, "row outside a pattern");
  fails("pattern p 4\n", 1, 1, "declare tracks before patterns");
  fails("track A note\n", 1, 7, "lowercase");
  fails("track a\n", 1, 1, "needs a name and fields");
  fails("track a note pitch\n", 1, 14, "unknown field 'pitch'");
  fails("track a note note\n", 1, 14, "listed twice");
  fails("track a note\ntrack a vel\n", 2, 7, "duplicate track 'a'");
  fails("track a note\npattern p 1\ntrack b note\n", 3, 1, "before the first pattern");
  std::string seventeen;
  for (char c = 'a'; c <= 'q'; ++c) seventeen += std::string("track ") + c + " cva\n";
  fails(seventeen, 17, 1, "at most 16 tracks");
  fails("track a note cvc\n", 1, 14, "(fields: note, vel, cva, cvb, cvd, cve");
  fails(h + "pattern p\n", 2, 1, "needs a name and a row count");
  fails(h + "pattern p 0\n", 2, 11, "1..1024");
  fails(h + "pattern p 2000\n", 2, 11, "1..1024");
  fails(h + "pattern p 4 b\n", 2, 13, "unknown track 'b'");
  fails(h + "pattern p 4 a a\n", 2, 15, "listed twice");
  fails(h + "pattern p 4\npattern p 4\n", 3, 9, "duplicate name 'p'");
  fails(h + "pattern p 4\n| C#4\n", 3, 3, "did you mean 'Cs4'");
  fails(h + "pattern p 4\n| H4\n", 3, 3, "is not a note");
  fails(h + "pattern p 4\n| ~\n", 3, 3, "is not a note");
  fails(h + "pattern p 4\n| C4 1.5\n", 3, 6, "vel must be a number in 0..1");
  fails(h + "pattern p 4\n| .6 C4\n", 3, 6, "follow the track's field order");
  fails(h + "pattern p 4\n| e4\n", 3, 3, "uppercase");
  fails(h + "pattern p 4\n| C4 loud\n", 3, 6, "vel must be a number in 0..1, not 'loud'");
  fails(h + "pattern p 4\n| C4 1 1\n", 3, 8, "cell has 3 values; track 'a' holds 2 (note, vel)");
  fails(h + "pattern p 4\n| C4 | D4\n", 3, 6, "more cells than pattern 'p' has tracks");
  fails(h + "pattern p 4\n04 | C4\n", 3, 1, "row 4 is outside pattern 'p'");
  fails(h + "pattern p 4\n| C4\n| C4\n| C4\n| C4\n| C4\n", 7, 1, "outside pattern 'p'");
  fails(h + "pattern p 4\n02 | C4\n01 | C4\n", 4, 1, "row labels must increase");
  fails(h + "pattern p 4\n02 C4\n", 3, 1, "expected '|' after the row number");
  fails(h + "pattern p 4\n| C4 |: D4\n", 3, 6, "expected '|' between cells");
  fails(h + "pattern p 4\n", 1, 1, "no order list");
  fails(h + "pattern p 4\norder q\n", 3, 7, "unknown pattern 'q'");
  fails(h + "pattern verse 4\norder vers\n", 3, 7, "did you mean 'verse'");
  fails(h + "pattern p 4\norder p*0\n", 3, 8, "with N in 1..4096");
  fails(h + "pattern p 4\norder p*x\n", 3, 8, "'*N'");
  fails(h + "pattern p 4\norder p |:\n", 3, 9, "needs an order entry after it");
  fails(h + "pattern p 4\norder |: p |: p\n", 3, 12, "only one loop point");
  fails(h + "pattern p 4\npattern q 4\norder p+q\n", 4, 9,
        "layers 'p' and 'q' both write track 'a'");
  fails(h + "pattern p 1024\norder p*65\n", 3, 7, "longer than 65536 rows");
}

TEST_CASE("trk: ^N in the order list transposes notes and note-name cvs") {
  auto s = ok("track a note cva cvb\ntrack b note\n"
              "pattern p 2 a\n| C4 E4 .5\n| 0\npattern q 1 b\n| A3\n"
              "order p^5 p^-2+q^12 p\n");
  CHECK(at(s, 0, 0).voct == doctest::Approx(8.0f / 12));   // C4 + 5
  CHECK(at(s, 0, 0).cva == doctest::Approx(12.0f / 12));   // E4 + 5: a pitch
  CHECK(at(s, 0, 0).cvb == doctest::Approx(0.5f));         // a level: untouched
  CHECK(at(s, 1, 0).voct == doctest::Approx(5.0f / 12));   // a numeric note moves too
  CHECK(at(s, 2, 0).voct == doctest::Approx(1.0f / 12));   // C4 - 2
  CHECK(at(s, 2, 0).cva == doctest::Approx(5.0f / 12));
  CHECK(at(s, 2, 1).voct == doctest::Approx(1.0f));        // q^12, layer-local
  CHECK(at(s, 4, 0).voct == doctest::Approx(0.25f));       // untransposed again
  fails("track a note\npattern p 1\norder p^49\n", 3, 8, "'^N' with N in -48..48");
  fails("track a note\npattern p 1\norder p^x*2\n", 3, 8, "'^N'");
  fails("track a note\npattern p 1\norder q^2\n", 3, 7, "unknown pattern 'q'");
}

TEST_CASE("trk: note length from the track default or the cell") {
  auto s = ok("track a note vel len 1\ntrack b note\n"
              "pattern p 8\n"
              "| C4 .5 | x:3\n"   // 0 a: one row; b: three rows
              "| .     | .\n"     // 1 a off by length
              "| ~D4:4 | C4:2\n"  // 2 a slur sounds 4 rows; b's next note cuts its length
              "| .\n"             // 3
              "| x:2\n"           // 4 a re-articulates before its length runs out
              "|\n|\n|\n"
              "order p\n");
  CHECK(at(s, 0, 0).on);
  CHECK_FALSE(at(s, 1, 0).on);
  CHECK(at(s, 1, 0).vel == doctest::Approx(0.5f));
  CHECK(at(s, 2, 0).on);
  CHECK_FALSE(at(s, 2, 0).retrig);
  CHECK(at(s, 3, 0).on);
  CHECK(at(s, 4, 0).retrig);
  CHECK(at(s, 5, 0).on);
  CHECK_FALSE(at(s, 6, 0).on);  // x:2 from row 4
  CHECK(at(s, 1, 1).on);
  CHECK(at(s, 2, 1).retrig);    // b: C4:2 at row 2 replaces x:3 (which ran to 3)
  CHECK(at(s, 3, 1).on);
  CHECK_FALSE(at(s, 4, 1).on);
  CHECK_FALSE(at(s, 7, 1).on);
}

TEST_CASE("trk: a looping layer's note length counts song rows") {
  // A 3-row loop under 4-row steps whose hit falls on layer row 2: the one
  // on step row 2 rings into the next step's first row.
  auto s = ok("track k note\ntrack h cva\n"
              "pattern long 4 h\n| 1\npattern hit 3 k\n02 | x:2\norder long+hit*2\n");
  const bool on[] = {0, 0, 1, 1, 0, 0, 1, 1};
  for (int r = 0; r < 8; ++r) {
    CAPTURE(r);
    CHECK(at(s, r, 0).on == on[r]);
  }
}

TEST_CASE("trk: note length diagnostics") {
  fails("track a note len\n", 1, 14, "'len' needs a value");
  fails("track a note len 0\n", 1, 18, "row count over 0 up to 4096");
  fails("track a len 2\n", 1, 1, "needs a name and fields");
  fails("track a note\npattern p 2\n| C4:0\n", 3, 5, "':L' with L over 0 up to 4096");
  fails("track a note\npattern p 2\n| C4:\n", 3, 5, "':L'");
  fails("track a note\npattern p 2\n| :3\n", 3, 3, "is not a note");
}

TEST_CASE("trk: @D delays, *N ratchets and ?P chance are per-row, in any order") {
  const TrkSong s = ok("track a note vel\npattern p 4\n| C4@.25 .5\n| x*3?.5\n| off@.5\n| ~D4:2@.1\norder p\n");
  CHECK(at(s, 0, 0).delay == doctest::Approx(0.25f));
  CHECK(at(s, 0, 0).ratchet == 1);
  CHECK(at(s, 0, 0).chance == 1.0f);
  CHECK(at(s, 1, 0).delay == 0.0f);  // not held
  CHECK(at(s, 1, 0).ratchet == 3);
  CHECK(at(s, 1, 0).chance == doctest::Approx(0.5f));
  CHECK(at(s, 1, 0).retrig);
  CHECK(at(s, 2, 0).delay == doctest::Approx(0.5f));  // a note cut
  CHECK_FALSE(at(s, 2, 0).on);
  CHECK(at(s, 3, 0).delay == doctest::Approx(0.1f));
  CHECK(at(s, 3, 0).voct == doctest::Approx(5.0f / 12));
  // An overlay carries its timing; an empty row has none.
  const TrkSong o = ok("track a note\npattern p 2\n| x@.5\npattern f 1\n| x*2\norder p+f@1\n");
  CHECK(at(o, 0, 0).delay == doctest::Approx(0.5f));
  CHECK(at(o, 1, 0).ratchet == 2);
  CHECK(at(o, 1, 0).delay == 0.0f);
}

TEST_CASE("trk: delay, ratchet and chance diagnostics") {
  fails("track a note\npattern p 2\n| C4@1\n", 3, 5, "'@D' with D a fraction");
  fails("track a note\npattern p 2\n| C4@C4\n", 3, 5, "'@D'");
  fails("track a note\npattern p 2\n| x@\n", 3, 4, "'@D'");
  fails("track a note\npattern p 2\n| x*17\n", 3, 4, "'*N' with N in 1..16");
  fails("track a note\npattern p 2\n| x*0\n", 3, 4, "'*N'");
  fails("track a note\npattern p 2\n| x?1.5\n", 3, 4, "'?P' with P in 0..1");
  fails("track a note\npattern p 2\n| ~C4*2\n", 3, 3, "not on slurs or off");
  fails("track a note\npattern p 2\n| off?.5\n", 3, 3, "not on slurs or off");
}

TEST_CASE("trk: chord tones from a source track follow its chords") {
  const std::string h =
      "track pad note cva cvb\ntrack arp note vel from pad\ntrack lvl cva cvb from pad\n"
      "pattern chords 4 pad\n| D3 F4 A3\n02 | Bb2 D4 F3\n"
      "pattern arp 2 arp lvl\n| t1+12 .8 | t3-12 .5\n| ~t2:1 | .25 t2\n";
  const float d3 = -7.0f / 12, f4 = 8.0f / 12, a3 = 0.0f, bb2 = -11.0f / 12, d4 = 5.0f / 12;
  auto s = ok(h + "order chords+arp chords^2+arp^-12\n");
  CHECK(at(s, 0, 1).voct == doctest::Approx(d3 + 1));
  CHECK(at(s, 0, 1).retrig);
  CHECK(at(s, 0, 1).vel == doctest::Approx(0.8f));
  CHECK(at(s, 0, 2).cva == doctest::Approx(a3 - 1));  // cva reads t3, an octave down
  CHECK(at(s, 0, 2).cvb == doctest::Approx(0.5f));
  CHECK(at(s, 1, 1).voct == doctest::Approx(f4));     // ~t2: slur to the third
  CHECK_FALSE(at(s, 1, 1).retrig);
  CHECK(at(s, 1, 2).cva == doctest::Approx(0.25f));   // a plain level
  CHECK(at(s, 1, 2).cvb == doctest::Approx(f4));
  CHECK(at(s, 2, 1).voct == doctest::Approx(bb2 + 1));  // the riff loops under the next chord
  CHECK(at(s, 2, 1).on);  // ~t2:1 ended on row 2, the new note starts there
  CHECK(at(s, 3, 1).voct == doctest::Approx(d4));
  // Step 2: the source moves up 2, the arp's own ^-12 adds on top.
  CHECK(at(s, 4, 1).voct == doctest::Approx(d3 + 2.0f / 12 + 1 - 1));
  CHECK(at(s, 4, 2).cva == doctest::Approx(a3 + 2.0f / 12 - 1 - 1));
  CHECK(at(s, 5, 2).cva == doctest::Approx(0.25f));  // levels never move
}

TEST_CASE("trk: cvd is a fourth value field, and t4 reads it") {
  // A four-note chord on one track: root, then cva, cvb, cvd as note names.
  auto s = ok("track pad note cva cvb cvd\ntrack arp note cvd from pad\n"
              "pattern c 1 pad\n| D3 F3 A3 C4\n"
              "pattern a 1 arp\n| t4-12 t4+7\n"
              "order c^2+a\n");
  const float c4 = 0.25f;
  CHECK(at(s, 0, 0).cvd == doctest::Approx(c4 + 2.0f / 12));  // ^2 moves a note-name cvd
  CHECK(at(s, 0, 1).voct == doctest::Approx(c4 + 2.0f / 12 - 1));
  CHECK(at(s, 0, 1).cvd == doctest::Approx(c4 + 9.0f / 12));
  // A ramped cvd and a numeric one: `1>` needs a later value, so an error.
  fails("track a cvd\npattern p 2\n| 1>\norder p\n", 3, 3, "a ramp '>' glides");
  s = ok("track a cvd\npattern p 3\n| 1>\n| .\n| 3\norder p\n");
  CHECK(at(s, 1, 0).cvd == doctest::Approx(2.0f));
}

TEST_CASE("trk: chord tone diagnostics") {
  const std::string h = "track pad note cva\n";
  fails(h + "track arp note from\n", 2, 16, "'from' needs a value");
  fails(h + "track arp note from pads\n", 2, 21, "did you mean 'pad'");
  fails(h + "track arp note from arp\n", 2, 21, "a source track is declared earlier");
  fails(h + "track lvl cva\ntrack arp note from lvl\n", 3, 21, "no note field");
  fails(h + "track arp note\npattern p 1 arp\n| t1\n", 4, 3, "has no source");
  fails(h + "track arp note from pad\npattern p 1 arp\n| t3\n", 4, 3, "reads cvb, which track 'pad'");
  fails(h + "track arp note from pad\npattern p 1 arp\n| t1+x\n", 4, 3, "t1-12, t3+7");
  fails(h + "track arp note from pad\npattern p 1 arp\n| t1+\n", 4, 3, "is not a chord tone");
  fails(h + "track arp note from pad\npattern p 1 arp\n| t1+49\n", 4, 3, "is not a chord tone");
  fails(h + "track arp note from pad\npattern p 1 arp\n| t4\n", 4, 3, "reads cvd, which track 'pad'");
  fails(h + "track arp note from pad\npattern p 1 arp\n| t5\n", 4, 3, "reads a second source");
  fails(h + "track arp note vel from pad\npattern p 1 arp\n| t1 t2\n", 4, 6, "vel must be a number in 0..1, not 't2'");
}

TEST_CASE("trk: an @R overlay plays once over the groove") {
  auto s = ok("track k note\ntrack h cva\n"
              "pattern bar 8 h\n| 1\n"
              "pattern groove 2 k\n| x\n| off\n"
              "pattern fill 3 k h\n| x | 5\n| x\n"
              "order bar+groove+fill@4^2 bar+fill^2@6\n");
  // Rows 0..3: the groove alone.
  CHECK(at(s, 2, 0).retrig);
  CHECK_FALSE(at(s, 3, 0).on);
  CHECK(at(s, 3, 1).cva == 1.0f);
  // Row 4: fill row 0 replaces the groove's x and writes h.
  CHECK(at(s, 4, 0).retrig);
  CHECK(at(s, 4, 1).cva == 5.0f);
  // Row 5: fill row 1 (x) overrides the groove's off.
  CHECK(at(s, 5, 0).on);
  CHECK(at(s, 5, 0).retrig);
  // Row 6: fill row 2 is empty, so the groove's x shows through; row 7 is
  // past the fill and the groove's off plays.
  CHECK(at(s, 6, 0).retrig);
  CHECK_FALSE(at(s, 7, 0).on);
  // Step 2: the fill starts on row 6 and does not loop back to row 0.
  CHECK_FALSE(at(s, 8, 0).on);
  CHECK(at(s, 14, 0).retrig);
  CHECK(at(s, 14, 1).cva == 5.0f);
}

TEST_CASE("trk: overlay diagnostics") {
  const std::string h = "track a note\npattern p 4\npattern q 2\n";
  fails(h + "order q@1+p\n", 4, 8, "the first layer sets the step length");
  fails(h + "order p+q@4\n", 4, 11, "past the step's end ('p' has 4 rows: 0..3)");
  fails(h + "order p+q@x\n", 4, 11, "decimal");
  fails(h + "order p+q^x@1\n", 4, 10, "'^N'");
  fails(h + "order p+q\n", 4, 9, "only an '@' overlay may share tracks");
}

TEST_CASE("trk: a '~' layer runs free across steps and sections") {
  // A 3-row figure over 4-row steps: its phase follows the song row, so it
  // never restarts at a step boundary; a plain loop layer does.
  auto s = ok("track k note\ntrack c cva\ntrack d cva\n"
              "pattern bar 4 k\n| x\n"
              "pattern three 3 c\n| 1\n| 2\n| 3\n"
              "pattern two 2 d\n| 7\n| 8\n"
              "pattern long 6 c\n| 10\n05 | 15\n"
              "section verse bar+three~^12\n"
              "order bar+three~+two bar+two+three~ verse\n"
              "order bar+long~*2\n");
  REQUIRE(s.length() == 20);
  for (int r = 0; r < 12; ++r) {
    CAPTURE(r);
    CHECK(at(s, r, 1).cva == static_cast<float>(r % 3 + 1));
    CHECK(at(s, r, 2).cva == (r < 8 ? static_cast<float>(r % 4 % 2 + 7) : 8.0f));
  }
  // Steps 3 and 4 (rows 12..19): a free layer longer than the step is fine.
  CHECK(at(s, 12, 1).cva == 10.0f);
  CHECK(at(s, 17, 1).cva == 15.0f);
  CHECK(at(s, 18, 1).cva == 10.0f);   // 18 % 6 = 0, mid-step
  // Spliced in by a section, the free layer keeps the song's phase (row 8
  // is 8 % 3 = 2), and its ^12 leaves numeric values alone.
  CHECK(at(s, 8, 1).cva == 3.0f);

  // docs/reference/tracker-format.md's example: a 7-row figure over 16-row bars.
  s = ok("track kick note\ntrack bell note\n"
         "pattern bar 16 kick\n| x\npattern seven 7 bell\n| C4\n"
         "section verse bar+seven~\norder verse*7 verse^5*7\n");
  REQUIRE(s.length() == 224);
  for (int r = 0; r < 224; ++r) CHECK(at(s, r, 1).retrig == (r % 7 == 0));
  CHECK(at(s, 112, 1).voct == doctest::Approx(at(s, 0, 1).voct + 5.0f / 12));
}

TEST_CASE("trk: free-running layer diagnostics") {
  const std::string h = "track a note\ntrack b cva\npattern p 4 a\npattern q 2 b\npattern r 2 a\n";
  fails(h + "order q~+p\n", 6, 8, "the first layer sets the step length; put a free-running '~' layer after it");
  fails(h + "order p+q~@1\n", 6, 10, "either free-running '~' or a one-shot");
  fails(h + "order p+q@1~\n", 6, 12, "either free-running '~' or a one-shot");
  fails(h + "order p+q~x\n", 6, 11, "row number must be");
  fails(h + "order p+r~\n", 6, 9, "only an '@' overlay may share tracks");
  fails(h + "section s q~\norder p\n", 6, 12, "the first layer sets the step length");
  // '~' marks patterns; on a section use it would be dropped, so it is an error.
  fails(h + "section s p+q~\norder p s~\n", 7, 10, "a section cannot be free-running '~'");
}

TEST_CASE("trk: a looped span must be whole cycles of its free layers") {
  const std::string h = "track a note\ntrack b cva\npattern p 4 a\npattern t 3 b\n| 1\n| 2\n| 3\n";
  // 12 looped rows = four cycles of t: the wrap lands on t's phase 0.
  const auto s = ok(h + "order |: p+t~*3\n");
  CHECK(s.loop == 0);
  ok(h + "order p+t~*2\n");          // no loop: the song ends
  ok(h + "order p+t~ |: p*3\n");     // the free layer is not in the loop
  fails(h + "order p+t~ |: p+t~*2\n", 8, 17,
        "free-running layer 't' (3 rows) would jump phase at the loop: the span from '|:' to the end is "
        "8 rows; make it 3 rows or a multiple");
  // Spliced by a section, the error points at the section's use.
  fails(h + "section v p+t~\norder |: v\n", 9, 10, "is 4 rows; make it 3 rows or a multiple");
}

TEST_CASE("trk: drum lanes write one row per character") {
  auto s = ok("track kick note\ntrack hat note vel len 1\ntrack bass note\n"
              "pattern beat 8\n"
              "lane kick x... x.0.\n"
              "lane hat  .9.x 3...\n"
              "| . | . | C2\n"
              "04 | . | . | D2\n"
              "order beat\n");
  const bool kick[] = {1, 1, 1, 1, 1, 1, 0, 0};
  for (int r = 0; r < 8; ++r) {
    CAPTURE(r);
    CHECK(at(s, r, 0).on == kick[r]);
    CHECK(at(s, r, 0).retrig == (r == 0 || r == 4));
  }
  CHECK(at(s, 1, 1).retrig);
  CHECK(at(s, 1, 1).vel == doctest::Approx(1.0f));
  CHECK_FALSE(at(s, 2, 1).on);  // len 1
  CHECK(at(s, 3, 1).vel == doctest::Approx(1.0f));  // x keeps the vel
  CHECK(at(s, 4, 1).vel == doctest::Approx(3.0f / 9));
  CHECK(at(s, 4, 2).voct == doctest::Approx(-19.0f / 12));  // rows and lanes mix
  // A digit on a track without vel is a plain hit; a lane cell fills an
  // empty row cell and vice versa.
  s = ok("track k note\ntrack v cva\npattern p 2\n| . | 3\nlane k 5\norder p\n");
  CHECK(at(s, 0, 0).retrig);
  CHECK(at(s, 0, 1).cva == 3.0f);
}

TEST_CASE("trk: lane diagnostics") {
  const std::string h = "track k note vel\ntrack b note\npattern p 4 k\n";
  fails("track k note\nlane k x\n", 2, 1, "lane outside a pattern");
  fails(h + "lane k\n", 4, 1, "lane needs a track and its steps");
  fails(h + "lane b x\n", 4, 6, "track 'b' is not in pattern 'p'");
  fails(h + "lane kk x\n", 4, 6, "did you mean 'k'");
  fails(h + "lane k x... x\n", 4, 13, "lane is longer than pattern 'p' (5 steps for 4 rows)");
  fails(h + "lane k x.o.\n", 4, 10, "'o' is not a lane step");
  fails(h + "| C4\nlane k x\n", 5, 8, "row 0 of track 'k' is already written");
  fails(h + "| . .5\nlane k 5\n", 5, 8, "already written");
  fails(h + "lane k 5\n| . .5\n", 5, 5, "already written by a lane");
  fails(h + "lane k x\n| C4\n", 5, 3, "already written by a lane");
}

TEST_CASE("trk: BARSxROWS patterns take bar:row labels and overlay starts") {
  auto s = ok("track a cva\ntrack k note\n"
              "pattern verse 4x16 a\n1:00 | 1\n2:4 | 2\n3:06 | 3\n40 | 4\n4:15 | 5\n"
              "pattern fill 2 k\n| x\n"
              "order verse+fill@4:08\n");
  CHECK(s.length() == 64);
  CHECK(at(s, 19, 0).cva == 1.0f);
  CHECK(at(s, 20, 0).cva == 2.0f);   // 2:4 = 16 + 4
  CHECK(at(s, 38, 0).cva == 3.0f);   // 3:06 = 32 + 6
  CHECK(at(s, 40, 0).cva == 4.0f);   // plain numbers still work
  CHECK(at(s, 63, 0).cva == 5.0f);
  CHECK_FALSE(at(s, 55, 1).on);
  CHECK(at(s, 56, 1).retrig);        // 4:08 = 48 + 8
}

TEST_CASE("trk: bar diagnostics") {
  const std::string h = "track a cva\n";
  fails(h + "pattern p 64\n2:00 | 1\n", 3, 1, "declare 'pattern p BARSxROWS'");
  fails(h + "pattern p 4x16\n5:00 | 1\n", 3, 1, "not a bar:row of pattern 'p' (bars 1..4, rows 0..15)");
  fails(h + "pattern p 4x16\n0:00 | 1\n", 3, 1, "bars 1..4");
  fails(h + "pattern p 4x16\n1:16 | 1\n", 3, 1, "rows 0..15");
  fails(h + "pattern p 4x16\n2:00 | 1\n1:15 | 1\n", 4, 1, "row labels must increase");
  fails(h + "pattern p 4x16\n2x | 1\n", 3, 1, "decimal integer or bar:row");
  fails(h + "pattern p 2x1000\n", 2, 11, "at most 1024 rows");
  fails(h + "pattern p 4x\n", 2, 11, "BARSxROWS");
  fails(h + "pattern p 64\npattern q 2\norder p+q@1:00\n", 4, 11, "declare 'pattern p BARSxROWS'");
}

TEST_CASE("trk: sections name layer groups; ^N moves all their layers") {
  auto s = ok("track a note\ntrack b note\ntrack c cva\n"
              "section verse p^2+q\n"  // patterns may come later
              "pattern p 4 a\n| C4\npattern q 2 b\n| A3\npattern f 1 c\n| 7\n"
              "order verse verse^-2+f@3 |: verse*2\n");
  CHECK(s.steps() == 4);
  CHECK(s.loop == 2);
  CHECK(s.step_pattern[0] == 0);
  CHECK(at(s, 0, 0).voct == doctest::Approx(5.0f / 12));
  CHECK(at(s, 2, 1).retrig);  // q loops inside the section's step
  CHECK(at(s, 4, 0).voct == doctest::Approx(3.0f / 12));
  CHECK(at(s, 4, 1).voct == doctest::Approx(-2.0f / 12));
  CHECK(at(s, 6, 2).cva == 0.0f);
  CHECK(at(s, 7, 2).cva == 7.0f);  // an overlay added to a section's group
  CHECK(at(s, 8, 0).voct == doctest::Approx(5.0f / 12));
  // A section's ^N moves a dependent's written pitches, but its chord tones
  // only once, through their source; the layer's own ^-12 still applies.
  s = ok("track h note\ntrack d note cva from h\nsection v c+r^-12\n"
         "pattern c 1 h\n| C4\npattern r 1 d\n| t1 E4\norder v^2\n");
  CHECK(at(s, 0, 1).voct == doctest::Approx(0.25f + 2.0f / 12 - 1));
  CHECK(at(s, 0, 1).cva == doctest::Approx(7.0f / 12 + 2.0f / 12 - 1));
}

TEST_CASE("trk: section diagnostics") {
  const std::string h = "track a note\ntrack b note\npattern p 4 a\npattern q 4 b\n";
  fails(h + "section\n", 5, 1, "section needs a name and one layer group");
  fails(h + "section v p q\n", 5, 1, "one layer group");
  fails(h + "section V p\n", 5, 9, "lowercase");
  fails(h + "section p q\n", 5, 9, "duplicate name 'p' (patterns and sections share names)");
  fails(h + "section v p\npattern v 2\n", 6, 9, "duplicate name 'v'");
  fails(h + "section v p+r\norder v\n", 5, 13, "unknown pattern 'r'");
  fails(h + "section v p+q\norder v^x\n", 6, 8, "'^N'");
  fails(h + "section verse p+q\norder vers\n", 6, 7, "did you mean 'verse'");
  fails(h + "section v p\nsection w v+q\norder w\n", 6, 11, "holds patterns, not sections");
  fails(h + "section v p\norder q+v@2\n", 6, 10, "a section cannot be an '@' overlay");
  fails(h + "section v p+q\norder v+p\n", 6, 9, "both write track 'a'");
  fails(h + "pattern r 2 a\nsection v r+q@1\norder p+v\n", 7, 9, "only an '@' overlay may share");
  fails(h + "pattern r 2 a\nsection v r+p@6\norder q+v\n", 6, 15, "past the step's end ('r' has 2 rows");
}

TEST_CASE("trk: a trailing '>' ramps a value to the next one in its field") {
  auto s = ok("track a note vel cva\ntrack b cvb\n"
              "pattern p 8\n"
              "| C4 .2> A3> | 1>\n"
              "02 | . . . | 3\n"
              "04 | . .6 A4 | 0\n"
              "| . . 2> \n"
              "07 | . . 4\n"
              "order p p^12\n");
  const float vel[] = {.2f, .3f, .4f, .5f, .6f, .6f, .6f, .6f};
  for (int r = 0; r < 8; ++r) {
    CAPTURE(r);
    CHECK(at(s, r, 0).vel == doctest::Approx(vel[r]));
  }
  CHECK(at(s, 2, 0).cva == doctest::Approx(0.5f));  // A3 to A4 over four rows
  CHECK(at(s, 1, 1).cvb == doctest::Approx(2.0f));
  CHECK(at(s, 3, 1).cvb == doctest::Approx(3.0f));  // the ramp ended at row 2
  CHECK(at(s, 6, 0).cva == doctest::Approx(3.0f));  // 2 to 4 over rows 5..7
  CHECK(at(s, 10, 0).cva == doctest::Approx(1.5f));  // a pitch ramp transposes
  CHECK(at(s, 14, 0).cva == doctest::Approx(3.0f));  // a level ramp does not
}

TEST_CASE("trk: ramp diagnostics") {
  fails("track a cva\npattern p 4\n| 1>\n| 2\npattern q 4\n| 1\n03 | 5>\norder p q\n", 7, 6,
        "a ramp '>' glides to the next number or note written in its cva field; none follows");
  fails("track a note vel\npattern p 4\n| C4 .5>\n| D4\norder p\n", 3, 6, "in its vel field");
  fails("track a note\npattern p 4\n| C4>\n", 3, 3, "is not a note");
  fails("track a cva\npattern p 4\n| >\n", 3, 3, "not a number or note name for cva");
  fails("track a note\ntrack b note cva from a\npattern p 4 b\n| . 1>\n| . t1\norder p\n", 4, 5,
        "not to a chord tone");
}

TEST_CASE("trk: the composing example from the design spec") {
  auto s = ok("# every composing feature in one song\n"
              "track harm note cva cvb\n"
              "track arp  note vel cva from harm len 1\n"
              "track kick note vel len 1\n"
              "pattern prog 2x16 harm\n"
              "1:00 | D3  F4 A3\n"
              "2:00 | Bb2 D4 F3\n"
              "pattern arp 8 arp\n"
              "| t1+12 .3> t3\n"
              "4 | ~t2+12:3 .7 t1-12\n"
              "pattern beat 16 kick\n"
              "lane kick 9..5 x..5 9..5 x.0.\n"
              "pattern fill 4 kick\n"
              "lane kick 9999\n"
              "section verse prog+arp+beat\n"
              "order verse*2 |: verse^5+fill@2:12 verse^-2\n");
  CHECK(s.steps() == 4);
  CHECK(s.loop == 2);
  CHECK(at(s, 2, 1).vel == doctest::Approx(0.5f));
  CHECK(at(s, 16, 1).voct == doctest::Approx(1.0f - 11.0f / 12));    // Bb2 + 12
  CHECK(at(s, 64 + 16, 1).voct == doctest::Approx(1.0f - 6.0f / 12)); // ^5
  CHECK(at(s, 64 + 29, 2).retrig);                                    // the fill
  CHECK(at(s, 96, 0).voct == doctest::Approx(-9.0f / 12));            // D3 - 2
}

TEST_CASE("trk: the longest song fits exactly") {
  auto s = ok("track a cva\npattern p 1024\norder p*64\n");
  CHECK(s.length() == 65536);
}

// Byte-level mutations of a realistic song: every result either parses or
// reports exactly one positioned error, and never crashes or hangs (the
// sanitizer build turns any memory error into a failure).
TEST_CASE("trk: mutation fuzz never crashes and always positions its error") {
  const std::string songs[] = {
      "# fuzz seed\ntrack kick note\ntrack bass note vel cva\ntrack harm note cva cvb\n"
      "pattern beat 4 kick\n00 | x\n02 | x\n"
      "pattern verse 8 bass harm\n00 | D2 .9 1 | D3 F4 A3\n| ~E2\n04 | off | Bb2 D4 F3\n"
      "order verse*2 |: verse+beat*3\n",
      "track harm note cva cvb\ntrack arp note vel cva from harm len 1\ntrack hat note vel\n"
      "section main chords+arp^-12\n"
      "pattern chords 2x4 harm\n1:00 | D3 F4 A3\n2:0 | Bb2 D4 F3\n"
      "pattern arp 4 arp\n| t1+12:2 .2> t2\n2 | ~t3 .8 C4\n"
      "pattern fill 2 hat\nlane hat 9.\n1 | x*3@.25?.5\n"
      "order main^2+fill@1:2 |: main+fill@3*2\n",
      "track r note\ntrack h note cva\ntrack b note cva vel from r,h\nkey C major\npattern c 8 r h\n| C2 | E4 G4>\n6 | . | . A4\n"
      "pattern t 8 b\n| t5 1 .5>\n4 | t1 . 1\nlane b.cva ..1.a.\npattern u = t rows 2..5 len 1 stretch 2\n3 | _\n"
      "pattern v = c only h inv E4 rekey\norder (c+t%2:-*2 c+u)*2 |: c+u@0! v\n",
      "track h note cva\ntrack a note vel late -.1 len .5 from h\npattern p 6\n| C4 E4 | t1,~D4,x,.,off:2@.3?.5 .4\n03 | . | x*4:.5\n"
      "lane a@-.2:1.5 ....x0\npattern q = p rev late .1 to h,a len 1.5\npattern r = q rev stretch 2\norder p |: q^2 r\n",
      "track a note vel cva\ntrack b note vel cva\nkey Fs 0 2 5 9\npattern p 8 a\n| C4:2 .8 1>\n3 | ~E4\n5 | off\n6 | x . 2\n"
      "pattern q = p rev rot 3\npattern e = q to b vel .5 rot -1\n4 | x\n"
      "section v p%2:q+e%3\norder v*4 p%2:q^5+e^-3d@0%2*2\n",
      "track h note cva cvb cvd\ntrack s note vel cva cvb cvd from h\nkey C major\npattern c 8 h\n| D3m7\n2 | G2dom7b9\n4 | E4-14c C4+5/4 C4-3/2 1\n"
      "pattern r 4 s\n| t+12 .8\n| n2-1 .5\n| ~n+5/4:1 .2\norder c+r |: c^2d+r\n",
      "track a note vel cva\ntrack b note cva\ntrack m cva\ntrack z note\npattern p 2x4 a m\n| C4 .5 1> | 0>\n5 | x | 1\n"
      "pattern t 1x3 b\n| E4 2\n| x\npattern f 3 a b\n| . .9 | G4 5>\n| D4\n| . . 3> | . 1\npattern l 8 z\n"
      "section v l+p+t~1:02+f@-2!\norder p*2 |: v+f@2:01*2 l v p+f@4!+f@4^2*3\n",
      "track a note vel cva\ntrack b note cva\nkey C minor\npattern p 2x3+2 a\n| C4 .5 a>\n1:2 | B4 . 2\n2:1 | x .5> 3>\n3:1 | . .2 1\n"
      "key C major\npattern q = p^2d^-1 rev stretch 2 rekey rep 2 ^3\nlane a ._x\nlane a.cva ._c\n"
      "pattern r = p drop vel to b pad 2x5 rows 2:0..2:4\n"
      "order ((q+r>2~ p>-3%2:p*2)^3*2 p)^-1d\n"};
  const char alphabet[] = "|#.-~x*+:0129 \nCsbvAoffpatternrackorder=^@>tlnesci?%vkyd()!_,/mj7";
  std::uint32_t rng = 0x2545F491u;
  auto next = [&] {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
  };
  for (const std::string& song : songs) {
    REQUIRE(parse_trk(song).ok());
    for (int i = 0; i < 4000; ++i) {
      std::string m = song;
      const int edits = 1 + static_cast<int>(next() % 4);
      for (int e = 0; e < edits; ++e) {
        const size_t pos = next() % (m.size() + 1);
        const char c = alphabet[next() % (sizeof(alphabet) - 1)];
        switch (next() % 3) {
          case 0: if (pos < m.size()) m[pos] = c; break;
          case 1: m.insert(pos, 1, c); break;
          default: if (pos < m.size()) m.erase(pos, 1); break;
        }
      }
      auto r = parse_trk(m);
      if (r.ok()) {
        CHECK(r.song.length() > 0);
        CHECK(r.song.rows.size() == static_cast<size_t>(r.song.length() * r.song.tracks));
        for (const TrkRow& row : r.song.rows) {
          REQUIRE((std::isfinite(row.voct) && std::isfinite(row.cva) && std::isfinite(row.cvb) && std::isfinite(row.cvd)));
          REQUIRE((std::abs(row.delay) < 1.0f && row.chance >= 0.0f && row.chance <= 1.0f));
          REQUIRE((row.ratchet >= 1 && row.ratchet <= ms::io::kTrkMaxRatchet));
        }
      } else {
        REQUIRE(r.errors.size() == 1);
        CHECK(r.errors[0].line >= 1);
        CHECK(r.errors[0].col >= 1);
      }
    }
  }
}

TEST_CASE("trk: hostile bytes and sizes") {
  CHECK_FALSE(parse_trk("").ok());
  CHECK_FALSE(parse_trk(std::string("\0\xff\x01|", 4)).ok());
  CHECK_FALSE(parse_trk(std::string(100000, '|')).ok());
  CHECK_FALSE(parse_trk("track a cva\npattern p 1\n| 1e400\norder p\n").ok());
  CHECK_FALSE(parse_trk("track a cva\npattern p 1\n| nan\norder p\n").ok());
  CHECK_FALSE(parse_trk("track a cva\npattern p 99999999999\n").ok());
  CHECK_FALSE(parse_trk("track a cva\npattern p 1\norder p*99999999999\n").ok());
  // A single huge line of empty cells is fine within one pattern width.
  CHECK(parse_trk("track a cva\npattern p 1\n|" + std::string(10000, '.') + "\norder p\n").ok());
}

// ---- patterns made from patterns: `pattern b = a rev rot 3 to t vel .5` ----

namespace {
// Track `t` of song rows [from, from + n) as onsets: "row:voct*12:vel" with
// '~' for a slur, and '/' where the gate drops.
std::string shape(const TrkSong& s, int t, int from, int n) {
  std::string out;
  bool on = false;
  for (int r = from; r < from + n; ++r) {
    const TrkRow& x = at(s, r, t);
    const bool moved = r > from && x.on && on && x.voct != at(s, r - 1, t).voct;
    if (x.retrig || moved)
      out += (out.empty() ? "" : " ") + std::string(x.retrig ? "" : "~") + std::to_string(r - from) + ":" +
             std::to_string(std::lround(x.voct * 12)) + ":" + std::to_string(std::lround(x.vel * 10));
    else if (on && !x.on) out += " " + std::to_string(r - from) + "/";
    on = x.on;
  }
  return out;
}
const char* kRiff = "track a note vel\ntrack b note vel\npattern riff 8 a\n";
}  // namespace

TEST_CASE("trk: rev flips whole notes, with the values they held") {
  // C4 for two rows, a rest, then E4 (at the held .8), an x on E4, G4.
  const std::string riff = std::string(kRiff) + "| C4:2 .8\n3 | E4\n4 | x .5\n6 | G4 .3\n";
  CHECK(shape(ok(riff + "order riff\n"), 0, 0, 8) == "0:3:8 2/ 3:7:8 4:7:5 6:10:3");
  auto s = ok(riff + "pattern back = riff rev\norder back\n");
  CHECK(s.length() == 8);
  CHECK(shape(s, 0, 0, 8) == "0:10:3 2:7:5 4:7:8 5/ 6:3:8");
  // Twice is the original, note for note.
  auto twice = ok(riff + "pattern back = riff rev rev\norder back\n");
  CHECK(shape(twice, 0, 0, 8) == "0:3:8 2/ 3:7:8 4:7:5 6:10:3");
}

TEST_CASE("trk: rev keeps slurs joined and off as a rest") {
  auto s = ok(std::string(kRiff) + "| A3\n2 | ~B3\n5 | off\npattern back = riff rev\norder back\n");
  CHECK(shape(s, 0, 0, 8) == "3:2:10 ~6:0:10");
}

TEST_CASE("trk: rev runs ramps and bare values backwards") {
  auto s = ok("track a cva\npattern up 5\n| 0>\n4 | 4\npattern down = up rev\norder up down\n");
  for (int r = 0; r < 5; ++r) CHECK(at(s, 5 + r, 0).cva == doctest::Approx(4.0f - static_cast<float>(r)));
  // A swell under one held note.
  auto n = ok("track a note cva\npattern p 4\n| A3 1\n| . 2\n3 | . 3\npattern q = p rev\norder q\n");
  CHECK(at(n, 0, 0).retrig);
  CHECK(at(n, 0, 0).cva == 3.0f);
  CHECK(at(n, 1, 0).cva == 2.0f);
  CHECK(at(n, 2, 0).cva == 2.0f);
  CHECK(at(n, 3, 0).cva == 1.0f);
  CHECK_FALSE(at(n, 3, 0).retrig);
}

TEST_CASE("trk: rot moves rows and wraps; a moved x keeps its pitch") {
  const std::string riff = std::string(kRiff) + "| C4:1 .8\n6 | x:1\n";
  CHECK(shape(ok(riff + "pattern r = riff rot 3\norder r\n"), 0, 0, 8) == "1:3:8 2/ 3:3:8 4/");
  CHECK(shape(ok(riff + "pattern r = riff rot -5\norder r\n"), 0, 0, 8) == "1:3:8 2/ 3:3:8 4/");
  CHECK(shape(ok(riff + "pattern r = riff rot 11\norder r\n"), 0, 0, 8) == "1:3:8 2/ 3:3:8 4/");
}

TEST_CASE("trk: to and vel make a quiet echo that layers and transposes") {
  auto s = ok(std::string(kRiff) + "| C4:1 .8\n2 | E4:1\n"
              "pattern echo = riff rot 3 to b vel .5\norder riff+echo^12\n");
  CHECK(shape(s, 0, 0, 8) == "0:3:8 1/ 2:7:8 3/");
  CHECK(shape(s, 1, 0, 8) == "3:15:4 4/ 5:19:4 6/");
  // A note with no velocity written counts as 1.
  auto x = ok(std::string(kRiff) + "| C4\npattern q = riff vel .5\norder q\n");
  CHECK(at(x, 0, 0).vel == 0.5f);
}

TEST_CASE("trk: a made pattern follows chord tones, is a source itself and takes rows") {
  auto s = ok("track h note cva\ntrack a note from h\ntrack b note from h\n"
              "pattern ch 4 h\n| C4 E4\n2 | D4 F4\n"
              "pattern p 4 a\n| t1\n| t2\npattern q = p rev\npattern r = q to b\n2 | off\norder ch+q+r\n");
  CHECK(at(s, 0, 1).voct == at(s, 0, 0).cva);   // t2 of the first chord
  CHECK(at(s, 3, 1).voct == at(s, 3, 0).voct);  // t1 of the second
  CHECK(at(s, 1, 2).on);
  CHECK_FALSE(at(s, 2, 2).on);                  // the row written on top
  CHECK(at(s, 3, 2).voct == at(s, 3, 0).voct);
}

TEST_CASE("trk: made-pattern diagnostics") {
  const std::string h = "track a note vel\ntrack b note\ntrack c note from a\ntrack d note\npattern p 4 a\n| C4 .5\n";
  fails(h + "pattern q =\n", 7, 11, "needs a source");
  fails(h + "pattern q = pp rev\n", 7, 13, "did you mean 'p'?");
  fails(h + "pattern q = p rve\n", 7, 15, "unknown pattern operation 'rve'");
  fails(h + "pattern q = p rot\n", 7, 15, "needs a value");
  fails(h + "pattern q = p rot x\n", 7, 19, "row count");
  fails(h + "pattern q = p to e\n", 7, 18, "unknown track");
  fails(h + "pattern q = p to b\n", 7, 18, "has no vel field");
  fails(h + "pattern q = p vel 2\n", 7, 19, "0..1");
  fails(h + "pattern p = p rev\n", 7, 9, "duplicate name");
  fails(h + "pattern q 4 a b\npattern r = q to a\n", 8, 18, "names a track for each");
  fails(h + "pattern q 4 b\n| C4\npattern r = q vel .5\n", 9, 19, "no track of this pattern has a vel");
  fails(h + "pattern q 4 c\n| t1\npattern r = q to d\n", 9, 18, "needs the same source as 'c'");
  fails(h + "pattern q 4 a\n| . .5>\npattern r = q rev\n", 9, 15, "cannot turn round a ramp");
}

// ---- `%N`: every Nth pass ----

TEST_CASE("trk: %N plays a layer on its every Nth pass, %N:alt swaps it") {
  const std::string h = "track a note\ntrack k note len 1\npattern p 2 a\n| A3\npattern q 2 a\n| B3\n"
                        "pattern beat 2 k\npattern hit 1 k\n| x\n";
  auto s = ok(h + "order p%2:q+beat+hit@1%3*6\n");
  CHECK(s.steps() == 6);
  for (int k = 0; k < 6; ++k) {
    CHECK(at(s, 2 * k, 0).voct == doctest::Approx(k % 2 == 1 ? 2.0f / 12 : 0.0f));
    CHECK(at(s, 2 * k + 1, 1).retrig == (k % 3 == 2));
    CHECK(s.step_pattern[static_cast<size_t>(k)] == (k % 2));
  }
  // In a section it counts the section's repeats, afresh in each entry.
  auto sec = ok(h + "section v p%2:q^12+beat\norder v*2 v v*2\n");
  const float want[] = {12, 14, 12, 12, 14};
  for (int k = 0; k < 5; ++k) CHECK(at(sec, 2 * k, 0).voct == doctest::Approx(want[k] / 12));
  // A layer shorter than the step counts its own loops, on across repeats.
  auto loops = ok(h + "pattern long 6 k\norder long+p%2:q*2\n");
  for (int k = 0; k < 6; ++k) CHECK(at(loops, 2 * k, 0).voct == doctest::Approx(k % 2 == 1 ? 2.0f / 12 : 0.0f));
  // Free-running layers count from the top of the song.
  auto free = ok(h + "pattern one 1 k\norder one*2 one+p~%2:q*4\n");
  const float run[] = {0, 0, 2, 2, 0, 0};
  for (int r = 2; r < 6; ++r) CHECK(at(free, r, 0).voct == doctest::Approx(run[r] / 12));
  // A silent first layer still sets the step's length.
  auto quiet = ok(h + "order p%2+beat*2\n");
  CHECK(quiet.length() == 4);
  CHECK_FALSE(at(quiet, 0, 0).on);
  CHECK(at(quiet, 2, 0).retrig);
}

TEST_CASE("trk: %N diagnostics") {
  const std::string h = "track a note\ntrack b note\npattern p 2 a\npattern q 4 a\npattern r 2 b\n";
  fails(h + "order p%1*4\n", 6, 8, "every Nth pass");
  fails(h + "order p%*4\n", 6, 8, "every Nth pass");
  fails(h + "order p%4*3\n", 6, 7, "never comes round");
  fails(h + "order p%2:z*2\n", 6, 11, "unknown pattern 'z'");
  fails(h + "order p%2:q*2\n", 6, 11, "cannot stand in for 'p'");
  fails(h + "order p%2:r*2\n", 6, 11, "cannot stand in for 'p'");
  fails(h + "section v p\norder v%2*2\n", 7, 7, "a section cannot take '%'");
}

// ---- `key` and `^Nd`: moves by scale steps ----

namespace {
// Track 0's pitch on row `r` in semitones from A3.
int semi(const TrkSong& s, int r, int t = 0) { return static_cast<int>(std::lround(at(s, r, t).voct * 12)); }
}  // namespace

TEST_CASE("trk: ^Nd moves through the key's scale, across octaves") {
  const std::string h = "track a note cva\nkey C major\npattern p 3 a\n| C4 E4\n| B4 .5\n| D3\n";
  auto s = ok(h + "order p p^2d p^-1d p^7d p^-8d p^2d^12\n");
  const int want[][3] = {{3, 14, -7}, {7, 17, -4}, {2, 12, -9}, {15, 26, 5}, {-10, 0, -21}, {19, 29, 8}};
  for (int k = 0; k < 6; ++k)
    for (int r = 0; r < 3; ++r) CHECK(semi(s, 3 * k + r) == want[k][r]);
  CHECK(std::lround(at(s, 3, 0).cva * 12) == 10);  // E4 -> G4, a cv note name
  CHECK(at(s, 4, 0).cva == 0.5f);                  // a number stays put
}

TEST_CASE("trk: a note outside the scale keeps its distance from the note below") {
  auto s = ok("track a note\nkey E minor\npattern p 2\n| Fs4\n| Gs4\norder p^1d\n");
  CHECK(semi(s, 0) == 10);  // F# -> G
  CHECK(semi(s, 1) == 13);  // G# is G + 1 -> A + 1
}

TEST_CASE("trk: keys can be spelled out, change between patterns, and follow a copy") {
  auto s = ok("track a note\nkey A 0 3 5 7 10\npattern p 1\n| C4\nkey Bb major\npattern q 1\n| D4\n"
              "pattern r = p rev\norder p^1d q^1d r^1d p^5d\n");
  CHECK(semi(s, 0) == 5);
  CHECK(semi(s, 1) == 6);  // D -> Eb in B flat
  CHECK(semi(s, 2) == 5);  // r is still in p's key
  CHECK(semi(s, 3) == 15);
}

TEST_CASE("trk: scale steps on chord tones and sections keep to the key change") {
  auto s = ok("track h note cva cvb\ntrack a note from h\nkey C major\n"
              "pattern ch 2 h\n| C4 E4 G4\npattern p 1 a\n| t2\n"
              "section v ch+p^2d\norder v v^2 v^1d\n");
  CHECK(semi(s, 0, 1) == 10);  // E -> G
  CHECK(semi(s, 2, 0) == 5);   // up a whole tone: D major
  CHECK(semi(s, 2, 1) == 12);  // F# -> A, not G + 2 by luck of C major
  CHECK(semi(s, 4, 0) == 5);   // v^1d: D minor in C major
  CHECK(std::lround(at(s, 4, 0).cva * 12) == 8);
  CHECK(semi(s, 4, 1) == 12);  // its third F, two steps up: A
}

TEST_CASE("trk: key diagnostics") {
  const std::string h = "track a note\n";
  fails(h + "pattern p 1\norder p^2d\n", 3, 8, "needs a key");
  fails(h + "pattern p 1\nkey C major\n", 3, 1, "before the first pattern");
  fails(h + "key C\n", 2, 1, "a root and a scale");
  fails(h + "key e minor\n", 2, 5, "not a key root");
  fails(h + "key E4 minor\n", 2, 5, "not a key root");
  fails(h + "key E minr\n", 2, 7, "a scale is major, minor");
  fails(h + "key E 0 3 3\n", 2, 11, "rising semitones");
  fails(h + "key E 2 3\n", 2, 7, "rising semitones");
  fails(h + "key E 0 12\n", 2, 9, "rising semitones");
  fails(h + "key E minor 3\n", 2, 13, "nothing follows");
  fails(h + "key E minor\npattern p 1\norder p^d\n", 4, 8, "'^Nd' scale steps");
}

// ---- developing a copy ----

namespace {
// The note track `t` sounds on each of rows [from, from + n): "C4 . - ..." with
// `.` for a held row and `-` for silence.
std::string line(const TrkSong& s, int t, int from, int n) {
  std::string out;
  for (int r = from; r < from + n; ++r) {
    const TrkRow& x = at(s, r, t);
    const bool starts = x.on && (x.retrig || r == 0 || !at(s, r - 1, t).on || at(s, r - 1, t).voct != x.voct);
    out += (r > from ? " " : "") + (starts ? ms::dsl::note_name(x.voct) : x.on ? "." : "-");
  }
  return out;
}
const std::string kTune = "track a note vel\ntrack b note vel\nkey C major\n"
                          "pattern p 8 a\n| C4 .5\n2 | E4\n4 | G4 .9\n6 | B4\n";
}  // namespace

TEST_CASE("trk: len sets the note lengths of a copy") {
  auto s = ok(kTune + "pattern q = p to b len 1\norder p+q\n");
  CHECK(line(s, 0, 0, 8) == "C4 . E4 . G4 . B4 .");
  CHECK(line(s, 1, 0, 8) == "C4 - E4 - G4 - B4 -");
}

TEST_CASE("trk: a cell written on a copy replaces it, and _ empties it") {
  auto s = ok(kTune + "pattern q = p\n2 | . .2\n4 | _\n6 | C5:1\norder q\n");
  CHECK(line(s, 0, 0, 8) == "C4 . E4 . . . C5 -");
  CHECK(at(s, 2, 0).vel == doctest::Approx(.2f));
  CHECK(at(s, 4, 0).vel == doctest::Approx(.2f));
  CHECK(at(s, 6, 0).vel == doctest::Approx(.9f));  // the copied note's own
  fails(kTune + "pattern q = p\nlane a x\n0 | C4\norder q\n", 11, 5, "already written");
}

TEST_CASE("trk: rows and only take a piece of a pattern") {
  auto s = ok(kTune + "pattern q = p rows 2..5\norder q q\n");
  CHECK(s.length() == 8);
  CHECK(line(s, 0, 0, 4) == "E4 . G4 .");
  CHECK(at(s, 0, 0).vel == doctest::Approx(.5f));
  auto k = ok("track a note\ntrack b note\ntrack c note\npattern p 2x4\n1:0 | C4 | D4 | E4\n2:0 | C5 | D5 | E5\n"
              "pattern q = p only c,a rows 2:0..2:3 to a,b\norder q\n");
  CHECK(line(k, 0, 0, 1) == "E5");
  CHECK(line(k, 1, 0, 1) == "C5");
  CHECK_FALSE(at(k, 0, 2).on);
  fails(kTune + "pattern q = p rows 5..2\n", 9, 20, "must rise");
  fails(kTune + "pattern q = p rows 5..8\n", 9, 20, "0..7");
  fails(kTune + "pattern q = p rows 5\n", 9, 20, "a first and a last row");
  fails(kTune + "pattern q = p only b\n", 9, 20, "is not in pattern");
}

TEST_CASE("trk: inv, rekey and stretch develop a theme") {
  auto s = ok(kTune + "pattern i = p inv C4\npattern s = p len 1 stretch 2\nkey C minor\npattern m = p rekey\n"
                      "key D dorian\npattern d = p rekey\norder i m d s\n");
  CHECK(line(s, 0, 0, 8) == "C4 . A3 . F3 . D3 .");
  CHECK(line(s, 0, 8, 8) == "C4 . Ds4 . G4 . As4 .");
  CHECK(line(s, 0, 16, 8) == "D4 . F4 . A4 . C5 .");
  CHECK(line(s, 0, 24, 16) == "C4 . - - E4 . - - G4 . - - B4 . - -");
  auto n = ok("track a note\npattern p 2\n| C4\n| E4\npattern i = p inv C4\norder i\n");
  CHECK(line(n, 0, 0, 2) == "C4 Gs3");  // no key: by semitones
  fails("track a note\npattern p 2\n| C4\npattern i = p rekey\n", 4, 15, "needs a key");
  fails(kTune + "key C 0 2 4\npattern i = p rekey\n", 10, 15, "as many notes");
  fails(kTune + "pattern i = p stretch 200\n", 9, 23, "2..16");
}

TEST_CASE("trk: a ramp crosses into the next pattern, and a chord tone reads it") {
  auto s = ok("track a vel cva\ntrack h note cva\ntrack t note from h\n"
              "pattern p 4 a\n| .2>\npattern q 4 a\n2 | .8\n"
              "pattern c 4 h\n| C4 A3>\npattern d 4 h\n| C4 A4\npattern r 1 t\n| t2\n"
              "order p+c+r q+d+r\n");
  for (int r = 0; r <= 6; ++r) CHECK(at(s, r, 0).vel == doctest::Approx(.2f + .1f * static_cast<float>(r)));
  CHECK(at(s, 7, 0).vel == doctest::Approx(.8f));
  CHECK(at(s, 2, 1).cva == doctest::Approx(.5f));
  CHECK(at(s, 2, 2).voct == doctest::Approx(.5f));
}

TEST_CASE("trk: an overlay whose notes would be cut is an error; empty rows may hang over") {
  const std::string h = "track a note\npattern p 8\n| C4\npattern q 4\n| D4\n2 | E4\n";
  CHECK(ok(h + "order p+q@5\n").length() == 8);
  fails(h + "order p+q@6\n", 7, 9, "its rows from 2 would be cut");
  fails(h + "pattern z 4\norder p+z@6%2:q*2\n", 8, 15, "runs past the step's end");
}

TEST_CASE("trk: a ! overlay silences the groove under its empty rows") {
  const std::string h = "track a note vel len 1\npattern p 4\nlane a 9999\npattern f 2\n| x .3\n";
  CHECK(at(ok(h + "order p+f@2\n"), 3, 0).on);
  auto s = ok(h + "order p+f@2!\n");
  CHECK(at(s, 1, 0).on);
  CHECK(at(s, 2, 0).on);
  CHECK_FALSE(at(s, 3, 0).on);
  CHECK(at(s, 3, 0).vel == doctest::Approx(.3f));
  fails(h + "order p!\n", 6, 8, "goes on an '@' overlay");
}

TEST_CASE("trk: %N:- drops a layer out on its every Nth pass") {
  auto s = ok("track a note len 1\ntrack b note\npattern l 8 b\npattern k 2 a\n| x\norder l+k%4:-\n");
  for (int r = 0; r < 8; ++r) CHECK(at(s, r, 0).on == (r % 2 == 0 && r != 6));
}

TEST_CASE("trk: a group in the order list repeats as one, and nests") {
  const std::string h = "track a note\npattern a 1\npattern b 1\npattern c 1\n";
  const auto order = [&](const std::string& o) {
    std::string got;
    for (int p : ok(h + o).step_pattern) got += static_cast<char>('a' + p);
    return got;
  };
  CHECK(order("order (a b)*2 c\n") == "ababc");
  CHECK(order("order ( a*2 (b c)*2 )*2\n") == "aabcbcaabcbc");
  CHECK(order("order (a\norder b)*3\n") == "ababab");
  CHECK(order("order a |: (b c)*2\n") == "abcbc");
  fails(h + "order (a b\n", 5, 7, "never closed");
  fails(h + "order a b)\n", 5, 10, "without a '('");
  fails(h + "order ()*2 a\n", 5, 8, "empty group");
  fails(h + "order (a |: b)*2\n", 5, 10, "loop point");
  fails(h + "order (|: a b)*2\n", 5, 8, "cannot be inside a group");
  fails(h + "order (a)x2\n", 5, 9, "')*N'");
  fails(h + "order (((a*4096)*4096)*4096)*4096\n", 5, 22, "65536");
}

TEST_CASE("trk: a value lane writes one field, a digit a row") {
  auto s = ok("track a note cva vel len 1\npattern p 8\nlane a x.x. ..x.\nlane a.cva 3.a. ..z.\nlane a.vel 9.3.\norder p\n");
  CHECK(at(s, 0, 0).cva == 3.0f);
  CHECK(at(s, 2, 0).cva == 10.0f);
  CHECK(at(s, 5, 0).cva == 10.0f);
  CHECK(at(s, 6, 0).cva == 35.0f);
  CHECK(at(s, 2, 0).vel == doctest::Approx(3.0f / 9));
  fails("track a note\npattern p 2\nlane a.cva 1\n", 3, 6, "not a value field");
  fails("track a note vel\npattern p 2\nlane a.vel a\n", 3, 12, "value-lane step");
}

TEST_CASE("trk: a track can read chord tones from two tracks") {
  auto s = ok("track r note\ntrack h note cva\ntrack b note from r,h\n"
              "pattern c 4 r h\n| C2 | E4 G4\npattern p 4 b\n| t1\n| t5\n| t6-12\norder c+p\n");
  CHECK(line(s, 2, 0, 4) == "C2 E4 G3 .");
  fails("track a note\ntrack b note\ntrack c note\ntrack d note from a,b,c\n", 4, 19, "one or two");
  fails("track a note\ntrack d note from a,z\n", 2, 21, "unknown track 'z'");
}

TEST_CASE("trk: warnings for what is never played and what rings on") {
  const auto w = [](const std::string& t) {
    auto r = parse_trk(t);
    REQUIRE(r.ok());
    return r.warnings;
  };
  const std::string h = "track a note\ntrack b note\npattern l 32 b\npattern p 4 a\n| C4\n";
  auto rings = w(h + "order p l\n");
  REQUIRE(rings.size() == 1);
  CHECK(rings[0].line == 5);
  CHECK(rings[0].col == 3);
  CHECK(rings[0].msg.find("rings on for 32 rows") != std::string::npos);
  CHECK(w(h + "2 | off\norder p l\n").empty());
  auto unused = w(h + "pattern q = p\nsection s l\norder p\n");
  REQUIRE(unused.size() == 2);
  CHECK(unused[0].msg.find("'q'") != std::string::npos);
  CHECK(unused[1].msg.find("section 's'") != std::string::npos);
}

namespace {
// Track `t`'s changes over the song, as "<time in rows><what>": a letter
// for a note's semitone over A3, `~` before a slur, `-` for a gate that falls,
// `=` for values alone.
std::string heard(const TrkSong& s, int t = 0) {
  std::string out;
  for (int r = 0; r < s.length(); ++r)
    for (int i = s.hit_at(r, t); i < s.hit_at(r + 1, t); ++i) {
      const ms::io::TrkHit& h = s.hits[static_cast<size_t>(i)];
      char b[32];
      std::snprintf(b, sizeof b, "%.4g", r + static_cast<double>(h.time()));
      const char note = static_cast<char>('a' + std::lround(h.voct * 12.0f));
      out += b + (!h.note ? "=" : !h.on ? "-" : (h.art ? "" : "~") + std::string(1, note)) + " ";
    }
  return out.empty() ? out : out.substr(0, out.size() - 1);
}
}  // namespace

TEST_CASE("trk: lengths are fractions of a row, counted from where the note starts") {
  CHECK(heard(ok("track a note len .5\npattern p 4\n| A3\n| B3:1.5\n|\n| A3@.25\norder p\n")) == "0a 0.5- 1c 2.5- 3.25a 3.75-");
  CHECK(heard(ok("track a note\npattern p 4\n| A3@.5:1\n|\n| A3@.5:2\n| B3@.25:.5\norder p\n")) == "0.5a 1.5- 2.5a 3.25c 3.75-");
  const TrkSong s = ok("track a note\npattern p 4\n| A3:1.5\n|\n|\n| x:.5\norder p\n");
  const bool on[] = {true, true, false, true};  // rows it sounds at the start of, or begins in
  for (int r = 0; r < 4; ++r) CHECK(at(s, r, 0).on == on[r]);
  CHECK(heard(ok("track a note\npattern p 2\n| A3\npattern q = p len .5 stretch 3\norder q\n")) == "0a 1.5-");
  fails("track a note\npattern p 2\n| C4:4096.5\n", 3, 5, "over 0 up to 4096");
  fails("track a note len -1\n", 1, 18, "over 0 up to 4096");
  fails("track a note\npattern p 2\n| x\npattern q = p len 0\n", 4, 19, "over 0 up to 4096");
}

TEST_CASE("trk: a negative @ and a track's or copy's late move everything, and add up") {
  const TrkSong s = ok("track a note\npattern p 3\n| A3\n| B3@-.25:.5\n| off@-.1\norder p\n");
  CHECK(heard(s) == "0a 0.75c 1.25- 1.9-");
  CHECK(at(s, 1, 0).delay == doctest::Approx(-0.25f));
  CHECK(heard(ok("track a note vel late .1 len 1\npattern p 4\n| A3@.2\n| . .5\n| x*2\norder p\n")) == "0.3a 1.1= 1.3- 2.1a 2.6a 3.1-");
  CHECK(heard(ok("track a note late -.1\npattern p 2\n| A3@.2\n| off\npattern q = p late .3\norder q\n")) == "0.4a 1.2-");
  CHECK(heard(ok("track a note\npattern p 2\n| A3\npattern q = p late .3\n1 | B3\norder q\n")) == "0.3a 1c");
  // A change never overtakes the one before it.
  CHECK(heard(ok("track a note\npattern p 2\n| A3@.75\n| B3@-.5\norder p\n")) == "0.75a 0.75c");
  // Ramps step late with their track.
  CHECK(heard(ok("track a vel late .25\npattern p 3\n| 0>\npattern q 1\n| 1\norder p q\n")) == "0.25= 1.25= 2.25= 3.25=");
  fails("track a note late 1\n", 1, 19, "between -1 and 1");
  fails("track a note late\n", 1, 14, "needs a value");
  fails("track a note late .5\npattern p 2\n| C4@.5\n", 3, 3, "1.00 rows late on track 'a'");
  fails("track a note\npattern p 2\n| C4@-.6\npattern q = p late -.6\n", 4, 20, "1.20 rows early");
  fails("track a note\ntrack b note late .5\npattern p 2 a\n| C4@.5\npattern q = p to b\n", 5, 18, "track 'b'");
  fails("track a note\npattern p 2\n| C4@-1\n", 3, 5, "between -1 and 1");
}

TEST_CASE("trk: a hit lane's track takes note suffixes for every hit") {
  const TrkSong s = ok("track a note vel\npattern p 4\nlane a@.1:.5?.7*2 x.90\norder p\n");
  CHECK(heard(s) == "0.1a 0.325- 0.55a 0.775- 2.1a 2.325- 2.55a 2.775- 3.1-");
  CHECK(at(s, 0, 0).chance == doctest::Approx(0.7f));
  CHECK(at(s, 2, 0).vel == 1.0f);
  CHECK(at(s, 3, 0).chance == 1.0f);
  const std::string p = "track a note vel\npattern p 4\n";
  fails(p + "lane a@2 x\n", 3, 7, "'@D'");
  fails(p + "lane a.vel@.1 9\n", 3, 11, "a value lane takes no suffix");
  fails(p + "lane b@.1 x\n", 3, 6, "track 'b' is not in pattern");
}

TEST_CASE("trk: a tuplet spreads its notes over the cell's length") {
  const std::string p = "track a note vel len .5\npattern p 4\n";
  const TrkSong s = ok(p + "| A3\n| C4,D4,E4:1.5@.25 .5\n| . .7\n| x\norder p\n");
  CHECK(heard(s) == "0a 0.5- 1.25d 1.75f 2= 2.25h 2.75- 3h 3.5-");
  CHECK(at(s, 1, 0).voct == doctest::Approx(0.25f));  // the row shows its first
  CHECK(at(s, 1, 0).retrig);
  CHECK(at(s, 2, 0).voct == doctest::Approx(5.0f / 12));
  CHECK(heard(ok(p + "| A3\n| x,x\norder p\n")) == "0a 0.5- 1a 1.5a 2-");
  CHECK(heard(ok(p + "| ~A3,.,B3,off\n| 0,~.25:2\n| B3\norder p\n")) == "0~a 0.5c 0.75- 1a 2c 2.5-");
  // One roll for the whole tuplet.
  const TrkSong c = ok(p + "| x,x,x?.5\norder p\n");
  CHECK(c.hits[0].chance == 0.5f);
  CHECK(c.hits[1].chance < 0.0f);
  // Chord tones, and every way a pitch moves.
  CHECK(heard(ok("track h note cva\ntrack a note from h\npattern p 1\n| A3 C4 | t1,t2+2\norder p^2\n"), 1) == "0e 0.5j");
  CHECK(heard(ok("key C major\n" + p + "| C4,E4\norder p^1d\n")) == "0f 0.5i 1-");
  CHECK(heard(ok(p + "| C4,E4\npattern q = p inv D4 late .25 stretch 2\norder q\n")) == "0.25h 1.25d 2.25-");
  const std::string made = p + "| A3\n| x,.,D4,~E4\n| x\npattern q = p rows 0..2 ";
  CHECK(heard(ok(made + "rev\norder q\n")) == "0h 0.5- 1h 1.25~f 1.5a 2a 2.5-");
  CHECK(heard(ok(made + "rows 1..2 rev\norder q\n")) == "0h 0.5- 1h 1.25~f 1.5a");
}

TEST_CASE("trk: tuplet diagnostics") {
  const std::string p = "track a note\npattern p 2\n";
  fails(p + "| C4,\n", 3, 6, "single commas");
  fails(p + "| C4,h\n", 3, 6, "'h' is not a note");
  fails(p + "| C4,t1\n", 3, 6, "has no source");
  fails(p + "| C4,D4*2\n", 3, 3, "no '*N'");
  fails(p + "| C4:2,D4\n", 3, 5, "after its last note");
  fails("track a note cva cvb\npattern p 2\n| C4,D3m\n", 3, 6, "not whole chords");
  fails(p + "| x,x,x,x,x,x,x,x,x,x,x,x,x,x,x,x,x\n", 3, 3, "at most 16");
}

TEST_CASE("trk: rev keeps short notes on their rows") {
  CHECK(heard(ok("track a note len .5\npattern p 4\n| A3\n| B3:1.5\npattern q = p rev\norder q\n")) == "1c 2.5- 3a 3.5-");
}

namespace {
// The chord (note, cva, cvb, cvd) of track `t` on `row`, as note names.
std::string chord(const TrkSong& s, int row, int t) {
  const auto n = [](float v) { return ms::dsl::note_name(v); };
  const TrkRow& r = at(s, row, t);
  return n(r.voct) + " " + n(r.cva) + " " + n(r.cvb) + " " + n(r.cvd);
}
std::vector<std::string> warned(const std::string& text) {
  auto r = parse_trk(text);
  REQUIRE_MESSAGE(r.ok(), (r.errors.empty() ? "" : r.errors[0].msg));
  std::vector<std::string> out;
  for (const auto& w : r.warnings) out.push_back(std::to_string(w.line) + ": " + w.msg);
  return out;
}
const std::string kHarm = "track h note vel cva cvb cvd cve\n";
}  // namespace

TEST_CASE("trk: a chord name fills note, cva, cvb and cvd") {
  const auto named = [](const std::string& c) { return chord(ok(kHarm + "pattern p 1\n| " + c + "\norder p\n"), 0, 0); };
  CHECK(named("D3m7") == "D3 F3 A3 C4");
  CHECK(named("G2dom7") == "G2 B2 D3 F3");
  CHECK(named("Bb2maj") == "As2 D3 F3 As3");  // a triad's root again on top
  CHECK(named("C3pow") == "C3 G3 C4 G4");
  CHECK(named("C3dom9") == "C3 E3 As3 D4");   // five notes: no fifth
  CHECK(named("C3m7b5") == "C3 Ds3 Fs3 As3");
  CHECK(named("Fs2dom7sus4") == "Fs2 B2 Cs3 E3");
  CHECK(chord(ok("track h note cva cvb\npattern p 1\n| E3m\norder p\n"), 0, 0) == "E3 G3 B3 A3");
}

TEST_CASE("trk: a chord name leaves the cell's other fields, takes suffixes, ^N and copies") {
  auto s = ok(kHarm + "key C major\npattern p 4\n| D3m7:2 .8 5\n| . .3\n| ~E3m7@.25 .5\npattern q = p\n0 | C3maj7\norder p p^2 p^1d q\n");
  CHECK(at(s, 0, 0).vel == doctest::Approx(.8f));
  CHECK(at(s, 0, 0).cve == 5.0f);
  CHECK(at(s, 1, 0).on);
  CHECK(at(s, 2, 0).slide);
  CHECK(at(s, 2, 0).delay == doctest::Approx(.25f));
  CHECK(chord(s, 1, 0) == "D3 F3 A3 C4");
  CHECK(chord(s, 4, 0) == "E3 G3 B3 D4");
  CHECK(chord(s, 8, 0) == "E3 G3 B3 D4");
  CHECK(chord(s, 12, 0) == "C3 E3 G3 B3");
  auto x = ok(kHarm + "pattern p 2\n| D3m7*2\n| x?.5\norder p\n");
  CHECK(at(x, 0, 0).ratchet == 2);
}

TEST_CASE("trk: chord name diagnostics") {
  const std::string h = kHarm + "pattern p 1\n";
  fails(h + "| D3min7\n", 3, 3, "did you mean 'm7'");
  fails(h + "| G27\n", 3, 3, "'7' a chord name (did you mean 'dom7'?)");
  fails(h + "| G2majj7\n", 3, 3, "did you mean 'maj7'");
  fails(h + "| D3m7+5\n", 3, 3, "'m7+5' a chord name");
  fails(h + "| C3 .5 D3m\n", 3, 9, "goes in the note field");
  fails(h + "| D3m7 .8 1 2\n", 3, 13, "already fills its chord columns");
  fails(h + "lane h.cva 1\n| D3m7\n", 4, 3, "but cva is already written");
  fails("track h note cva\npattern p 1\n| D3m\n", 3, 3, "3 notes, but track 'h' has columns for 2");
}

TEST_CASE("trk: a bare t copies the source's whole chord") {
  const std::string h = "track h note cva cvb cvd\ntrack s note vel cva cvb cvd len 1 from h\npattern c 4 h\n| D3m7\n"
                        "pattern r 4 s\n| t .8\n| t+12\n| ~t-12:2\n";
  auto s = ok(h + "order c+r c^2+r\n");
  CHECK(chord(s, 0, 1) == "D3 F3 A3 C4");
  CHECK(at(s, 0, 1).vel == doctest::Approx(.8f));
  CHECK(chord(s, 1, 1) == "D4 F4 A4 C5");
  CHECK(chord(s, 2, 1) == "D2 F2 A2 C3");
  CHECK(at(s, 2, 1).slide);
  CHECK(chord(s, 4, 1) == "E3 G3 B3 D4");
  fails("track h note cva cvb\ntrack s note cva from h\npattern r 1 s\n| t\n", 4, 3, "has no cvb field for its t3");
  fails(h + "| t1 .5 t\n", 9, 9, "goes in the note field");
  fails("track s note\npattern r 1 s\n| t\n", 3, 3, "has no source");
}

TEST_CASE("trk: n1..n4 and n read the source's next different chord") {
  const std::string h = "track h note cva cvb\ntrack b note cva cvb from h\npattern c 8 h\n| D3m\n2 | D3m\n4 | G3maj\n6 | ~G3m\n"
                        "pattern w 8 b\n| n1-1\n| n\n| n2\n4 | n2\n6 | n1\n";
  auto s = ok(h + "order c+w |: c^2+w\n");
  CHECK(line(s, 1, 0, 1) == "Fs3");
  CHECK(chord(s, 1, 1) == "G3 B3 D4 A3");
  CHECK(line(s, 1, 2, 1) == "B3");  // the repeated D3m is no change
  CHECK(line(s, 1, 4, 1) == "As3"); // a slur to a chord on the same root is
  CHECK(line(s, 1, 6, 1) == "E3");  // across the section, transposed
  CHECK(line(s, 1, 14, 1) == "E3"); // round the loop
  CHECK(line(ok(h + "order c+w\n"), 1, 6, 1) == "G3");  // no loop: the last chord stays
  auto r = ok("track h note cva\ntrack b note from h\npattern c 4 h\n| D3 1>\n2 | D3 3\n3 | E3 3\npattern w 4 b\n| n1\n2 | n1\norder c+w\n");
  CHECK(line(r, 1, 0, 1) == "D3");  // the ramp's rows are no chords
  CHECK(line(r, 1, 2, 1) == "E3");
  auto two = ok("track r note\ntrack h note cva\ntrack b note from r,h\npattern c 2 r h\n| C2 | E3 G3\n| . | F3 A3\npattern w 2 b\n| n6\norder c+w\n");
  CHECK(line(two, 2, 0, 1) == "A3");
  fails("track h note\ntrack b note from h\npattern w 1 b\n| n5\n", 4, 3, "second source");
  fails(h + "pattern i = w inv C4\norder c+i\n", 14, 19, "chord tones");
}

TEST_CASE("trk: pitches take cents, ratios and semitones") {
  const std::string h = "track h note cva cvb\ntrack b note cva from h\nkey C major\npattern c 1 h\n| C4 C4+5/4 C4-3/2\npattern d 1 h\n| E4-14c E4+7 C4+1.5c\n"
                        "pattern w 1 b\n| t1+5/4 t1-14c\n";
  auto s = ok(h + "pattern i = d inv C4\nkey D major\npattern k = d rekey\norder c+w c^2+w d^1d i k\n");
  const float c4 = .25f, e4 = 7.0f / 12, cent = 1.0f / 1200;
  CHECK(at(s, 0, 0).cva == doctest::Approx(c4 + std::log2(1.25f)));
  CHECK(at(s, 0, 0).cvb == doctest::Approx(c4 - std::log2(1.5f)));
  CHECK(at(s, 0, 1).voct == doctest::Approx(c4 + std::log2(1.25f)));
  CHECK(at(s, 0, 1).cva == doctest::Approx(c4 - 14 * cent));
  CHECK(at(s, 1, 0).cva == doctest::Approx(c4 + 2.0f / 12 + std::log2(1.25f)));
  CHECK(at(s, 2, 0).voct == doctest::Approx(e4 + 1.0f / 12 - 14 * cent));  // E to F, 14 cents flat
  CHECK(at(s, 2, 0).cva == doctest::Approx(c4 + 1.0f));
  CHECK(at(s, 2, 0).cvb == doctest::Approx(c4 + 2.0f / 12 + 1.5f * cent));
  CHECK(at(s, 3, 0).voct == doctest::Approx(-14 * cent));  // E mirrors to A, still 14 cents flat
  CHECK(at(s, 4, 0).voct == doctest::Approx(e4 + 2.0f / 12 - 14 * cent));
  for (const std::string bad : {"C4+", "C4-14x", "C4+5/0", "C4+-3", "C4+0/5", "C4+4801c", "C4+49", "C4+infc", "t1+-5", "t17", "t1+1/99"})
    fails(h + "pattern z 1 b\n| " + bad + "\n", 11, 3, "is not a ");
}

TEST_CASE("trk: a warning when ^ moves only the named pitches of a column") {
  const std::string h = "track h note cva cvb\npattern p 2\n| C3 E3 1\n| F3 .5 0\n";
  CHECK(warned(h + "order p\n").empty());
  const auto w = warned(h + "section v p\norder p^2 v^1\n");
  REQUIRE(w.size() == 1);
  CHECK(w[0].find("4: '^' moves pattern 'p', but track 'h' writes cva both") == 0);
}

TEST_CASE("trk: a warning for a chord note left over from an earlier chord") {
  const std::string h = "track h note cva cvb cvd\npattern p 4\n| D3m7\n";
  const auto w = warned(h + "| E3 G3 B3\n| F3 A3 C4\norder p\n");
  REQUIRE(w.size() == 1);
  CHECK(w[0].find("4: this chord on track 'h' leaves cvd holding C4") == 0);
  CHECK(warned(h + "| E3m\n| F3\n| D3 F3 A3 C4\norder p\n").empty());
  CHECK(warned(h + "| D3 F3 A3\norder p\n").empty());           // the same chord
  CHECK(warned(h + "| E3 G3 B3 .5\n| F3 A3 C4\norder p\n").empty());  // cvd holds a level
}

TEST_CASE("trk: an overlay's bare values merge onto the note under them") {
  const std::string h = "track a note vel cva cvb\npattern p 4\n| C4 .9 1 C4\n| D4 .8 2 D4\npattern o 2\n| .\n| . . 3\npattern n 1\n| . . . E4\n";
  auto s = ok(h + "order p+o@0+n@1^2\n");
  CHECK(at(s, 1, 0).retrig);
  CHECK(at(s, 1, 0).voct == doctest::Approx(5.0f / 12));
  CHECK(at(s, 1, 0).vel == doctest::Approx(.8f));
  CHECK(at(s, 1, 0).cva == 3.0f);
  CHECK(at(s, 1, 0).cvb == doctest::Approx(9.0f / 12));  // E4 with its own ^2
  // A note in the overlay replaces the whole event: D4's values go unheard.
  s = ok(h + "pattern x 1\n| G4\norder p+x@1\n");
  CHECK(at(s, 1, 0).voct == doctest::Approx(10.0f / 12));
  CHECK(at(s, 1, 0).vel == doctest::Approx(.9f));
  CHECK(at(s, 1, 0).cva == 1.0f);
}

TEST_CASE("trk: an overlay's values and pitch do not leak into the tune after it") {
  const std::string h = "track a note vel cva\npattern p 8\n| C4 .5 1\n6 | x\npattern f 2\n| E4 .9 9\n";
  auto s = ok(h + "order p+f@2\n");
  CHECK(at(s, 5, 0).cva == 9.0f);  // holds until the tune plays
  CHECK(at(s, 6, 0).voct == doctest::Approx(.25f));
  CHECK(at(s, 6, 0).vel == doctest::Approx(.5f));
  CHECK(at(s, 6, 0).cva == 1.0f);
  // What the tune wrote under the fill counts; what it never wrote is the default.
  s = ok("track a note cva cvb\npattern p 8\n| C4 1\n2 | D4 2\n6 | x\npattern f 2\n| E4 9 9\norder p+f@2\n");
  CHECK(at(s, 2, 0).cva == 9.0f);
  CHECK(at(s, 6, 0).voct == doctest::Approx(5.0f / 12));
  CHECK(at(s, 6, 0).cva == 2.0f);
  CHECK(at(s, 6, 0).cvb == 0.0f);
  // For its own length an overlay lends its pitch and values to an `x`.
  s = ok("track a note cva\npattern r 4\nlane a x.x.\npattern v 4\n| E4 5\norder r+v@0 r\n");
  CHECK(at(s, 2, 0).voct == doctest::Approx(7.0f / 12));
  CHECK(at(s, 2, 0).cva == 5.0f);
  CHECK(at(s, 4, 0).voct == 0.0f);
  CHECK(at(s, 4, 0).cva == 0.0f);
  // On a track without notes an overlay's value holds until the next one.
  s = ok("track a cva\npattern p 8\n| 1\npattern f 1\n| 9\norder p+f@2 p\n");
  CHECK(at(s, 7, 0).cva == 9.0f);
  CHECK(at(s, 8, 0).cva == 1.0f);
  // The tune's ramp runs on under a fill.
  s = ok("track a note cva\npattern p 8\n| C4 0>\n6 | x\npattern q 1\n| C4 8\npattern f 1\n| E4 9\norder p+f@3 q\n");
  CHECK(at(s, 2, 0).cva == doctest::Approx(2.0f));
  CHECK(at(s, 3, 0).cva == 9.0f);
  CHECK(at(s, 6, 0).cva == doctest::Approx(6.0f));
}

TEST_CASE("trk: a ramp may end on an overlay, and an overlay's ramp on the tune") {
  auto s = ok("track a cva\npattern p 8\n| 0>\npattern f 1\n| 4\norder p+f@4\n");
  CHECK(at(s, 2, 0).cva == doctest::Approx(2.0f));
  CHECK(at(s, 7, 0).cva == 4.0f);
  s = ok("track a note cva\npattern p 8\n| C4 1\n6 | x\npattern f 1\n| . 9>\norder p+f@2\n");
  CHECK(at(s, 4, 0).cva == doctest::Approx(5.0f));
  CHECK(at(s, 6, 0).cva == 1.0f);
}

TEST_CASE("trk: a ! overlay silences every track its group plays, and lets lanes run") {
  const std::string h = "track a note vel\ntrack b note\ntrack m cva\ntrack z note\n"
                        "pattern p 8 a b m\n| C4 .5 | C4 | 1\n| . | . | 2\n| . | . | 3\n| D4 | D4 | 4\n6 | . | x | 5\n"
                        "pattern q 8 z\n| C4\npattern f 2 a\n| E4\n";
  auto s = ok(h + "order q p+f@2!\n");
  CHECK(at(s, 9, 1).on);
  CHECK_FALSE(at(s, 10, 1).on);       // b rang; it ends where the fill starts
  CHECK_FALSE(at(s, 11, 1).on);       // and its D4 goes unheard
  CHECK_FALSE(at(s, 13, 1).on);       // silent until its next note
  CHECK(at(s, 14, 1).retrig);
  CHECK(at(s, 14, 1).voct == doctest::Approx(5.0f / 12));
  CHECK(at(s, 10, 2).cva == 3.0f);    // the value lane runs on
  CHECK(at(s, 11, 2).cva == 4.0f);
  CHECK(at(s, 11, 0).on);             // the fill's own note rings over its empty row
  CHECK(at(s, 11, 0).voct == doctest::Approx(7.0f / 12));
  CHECK(at(s, 10, 3).on);             // not in this group
  s = ok("track a note\ntrack b note len 1\npattern p 4 a\npattern t 1 b\n| x\npattern f 2 a\norder p+t~+f@1!\n");
  CHECK(at(s, 0, 1).on);
  CHECK_FALSE(at(s, 1, 1).on);
  CHECK_FALSE(at(s, 2, 1).on);
  CHECK(at(s, 3, 1).on);
}

TEST_CASE("trk: a ramp that meets its own start is one ramp over the repeats") {
  const std::string h = "track a vel\npattern up 4\n| .2>\npattern top 1\n| 1\n";
  auto s = ok(h + "order up*4 top\n");
  for (int r = 0; r <= 16; ++r) CHECK(at(s, r, 0).vel == doctest::Approx(.2f + .05f * static_cast<float>(r)));
  // Another value starts afresh.
  s = ok("track a cva\npattern up 4\n| A3>\npattern top 1\n| 3\norder up up^12 top\n");
  CHECK(at(s, 2, 0).cva == doctest::Approx(.5f));
  CHECK(at(s, 6, 0).cva == doctest::Approx(2.0f));
  fails(h + "order |: up*4\n", 3, 3, "none follows");
}

TEST_CASE("trk: a ramp open at the end of a loop lands on the loop's start") {
  const std::string h = "track a cva\npattern p 4\n| 8\npattern q 4\n| 0>\n";
  auto s = ok(h + "order |: p q\n");
  CHECK(at(s, 4, 0).cva == 0.0f);
  CHECK(at(s, 6, 0).cva == doctest::Approx(4.0f));
  CHECK(at(s, 7, 0).cva == doctest::Approx(6.0f));
  fails(h + "order p q\n", 5, 3, "none follows");
  fails(h + "pattern e 4\norder q |: e\n", 5, 3, "none follows");  // the loop never writes one
}

TEST_CASE("trk: a ~N layer comes in on its row N and runs across the steps that keep it") {
  const std::string h = "track a note\ntrack b cva\npattern p 4 a\npattern t 1x3 b\n| 1\n| 2\n| 3\n";
  const auto figure = [&](const std::string& order) {
    std::string got;
    const auto s = ok(h + order);
    for (int r = 0; r < s.length(); ++r) got += std::to_string(static_cast<int>(at(s, r, 1).cva));
    return got;
  };
  CHECK(figure("order p p+t~0 p+t~0 p p+t~1:01\n") == "0000123123122222" "2312");
  CHECK(figure("order p p+t~\n") == "00002312");
  CHECK(figure("order p |: p+t~0*3\n") == "0000123123123123");
  CHECK(figure("order |: p+t~0*2 p\n") == "123123122222");  // comes in afresh each time round
  fails(h + "order p+t~3\n", 8, 11, "'t' has no row 3 to come in on (0..2)");
  fails(h + "order p |: p+t~0*2\n", 8, 14, "8 rows; make it 3 rows or a multiple");
  fails(h + "order p+t~0 |: p+t~0 p\n", 8, 18, "due on its row 0, but the step at '|:' plays it from row 1");
  fails(h + "order |: p+t~0 p p+t~0\n", 8, 12, "due on its row 1, but the step at '|:' plays it from row 0");
}

TEST_CASE("trk: the loop check names every free layer and a span that fits them all") {
  const std::string h = "track a note\ntrack b cva\ntrack c cva\npattern p 4 a\npattern t 3 b\npattern u 5 c\n";
  fails(h + "order |: p+t~ p+u~\n", 7, 12,
        "free-running layers 't' (3 rows), 'u' (5 rows) would jump phase at the loop: the span from '|:' to the end is 8 rows; make it 15 rows");
  fails("track a note\ntrack b cva\ntrack c cva\npattern p 4 a\npattern t 1021 b\npattern u 1019 c\norder |: p+t~+u~\n", 7, 12,
        "no span within 65536 rows is whole loops of them all");
}

TEST_CASE("trk: a pickup starts before its step") {
  const std::string h = "track a note\ntrack b note\npattern p 4 a\n| A3\n| x\n| x\n| x\npattern k 3 a\n| C4\n| D4\n| E4\n";
  auto s = ok(h + "section v p+k@-2\norder v*2\n");
  CHECK(line(s, 0, 0, 8) == "E4 A3 C4 D4 E4 A3 A3 A3");  // no room before the first step
  s = ok(h + "order |: p+k@-2^12 p\n");
  CHECK(line(s, 0, 0, 8) == "E5 A3 A3 A3 A3 A3 C5 D5");  // before the wrap
  s = ok(h + "pattern g 8 a b\n| A3 | A3\norder g p+k@-2!\n");
  CHECK(at(s, 5, 1).on);
  CHECK_FALSE(at(s, 6, 1).on);
  s = ok(h + "order p+k@-2%2*4\n");
  CHECK(line(s, 0, 0, 8) == "A3 A3 C4 D4 E4 A3 A3 A3");
  CHECK(line(s, 0, 8, 8) == "A3 A3 C4 D4 E4 A3 A3 A3");
  fails(h + "order p+k@-2 p\n", 12, 9, "pickup 'k' starts 2 rows before its step, but the song has fewer rows before it");
  fails(h + "order p p+k@-0\n", 12, 13, "a pickup starts '@-R'");
  fails(h + "pattern l 8 a\n7 | x\norder p p+l@-2\n", 14, 11, "runs past the step's end");
}

TEST_CASE("trk: a repeat or a group inside a layer group says where it goes") {
  const std::string h = "track a note\ntrack b note\npattern p 4 a\npattern x 2 b\n";
  fails(h + "order p*2+x\n", 5, 8, "a repeat covers the whole layer group, so '*N' goes last");
  fails(h + "order (p p)+x\n", 5, 10, "'(...)' groups whole order entries");
  fails(h + "order p+(x\n", 5, 7, "'(...)' groups whole order entries");
  fails(h + "order (p p)*2+x\n", 5, 10, "'(...)' groups whole order entries");
  fails(h + "section v p*2+x\n", 5, 12, "a section is one layer group");
}

TEST_CASE("trk: @bar:row counts in the first layer that has bars and the step's length") {
  const std::string h = "track a cva\ntrack b note\ntrack c note\npattern tempo 8 a\npattern v 2x4 b\npattern w 1x4 b\npattern f 1 c\n| C4\n";
  CHECK(at(ok(h + "order tempo+v+f@2:01\n"), 5, 2).retrig);
  CHECK(at(ok(h + "order tempo+f@2:01+v\n"), 5, 2).retrig);
  fails(h + "order tempo+w+f@1:01\n", 9, 17, "pattern 'tempo' has no bars");
}

TEST_CASE("trk: overlays, solos and pickups land on time with shifted, short and tuplet notes") {
  const std::string h = "track a note vel\ntrack b note\npattern p 4\n| A3 | A3\n| B3@-.25 | .\n| . | .\n| A3:.5 | .\n";
  // A solo ends the tune's note on its row; an early note under it is not heard.
  auto s = ok(h + "pattern f 1 a\n| .\norder p+f@1!\n");
  CHECK(heard(s) == "0a 1- 3a 3.5-");
  CHECK(heard(s, 1) == "0a 1-");
  // An overlay's own early note cuts the note before it short.
  s = ok(h + "pattern f 1 a\n| D4@-.5\norder p+f@2\n");
  CHECK(heard(s) == "0a 0.75c 1.5f 3a 3.5-");
  // A bare value under a late track keeps the note it lands on.
  s = ok("track a note vel late .1\npattern p 2\n| A3 .5\n| B3 .6\npattern f 1\n| . .9\norder p+f@1\n");
  CHECK(heard(s) == "0.1a 1.1c");
  CHECK(at(s, 1, 0).vel == doctest::Approx(.9f));
  // A tuplet as a pickup, and the pitch its `x` finds after an overlay.
  s = ok(h + "pattern u 1 a\n| A3,B3,C4\norder p p+u@-1\n");
  CHECK(heard(s).find("3a 3.333c 3.667d 4a") != std::string::npos);
  s = ok("track a note\npattern p 3\n| A3\n| .\n| x,x\npattern f 1\n| D4:.5\norder p+f@1\n");
  CHECK(heard(s) == "0a 1f 1.5- 2a 2.5a");
}

TEST_CASE("trk: the next chord counts one an overlay plays") {
  auto s = ok("track h note cva\ntrack b note from h\npattern c 4 h\n| D3 F3\npattern o 1 h\n| G3 B3\npattern w 4 b\n| n1\norder c+o@2+w\n");
  CHECK(line(s, 1, 0, 1) == "G3");
}

namespace {
// Two songs that must sound the same, row for row.
void same(const std::string& a, const std::string& b) {
  const TrkSong x = ok(a), y = ok(b);
  INFO(a << "---\n" << b);
  REQUIRE(x.rows.size() == y.rows.size());
  CHECK(x.step_pattern.size() == y.step_pattern.size());
  for (size_t i = 0; i < x.rows.size(); ++i) {
    INFO("row " << i / static_cast<size_t>(x.tracks) << " track " << i % static_cast<size_t>(x.tracks));
    CHECK(x.rows[i].voct == doctest::Approx(y.rows[i].voct));
    CHECK(x.rows[i].vel == doctest::Approx(y.rows[i].vel));
    CHECK(x.rows[i].cva == doctest::Approx(y.rows[i].cva));
    CHECK(x.rows[i].on == y.rows[i].on);
    CHECK(x.rows[i].retrig == y.rows[i].retrig);
  }
}

const std::string kChords =
    "track h note vel cva\ntrack b note cva from h\ntrack k note\nkey C minor\n"
    "pattern c 8 h\n| C3 .8 Eb3\n4 | F3 .5 2\npattern t 4 b\n| t1 t2+1\n2 | G3 .3\n";

}  // namespace

TEST_CASE("trk: a copy transposes as the order list does") {
  for (const std::string by : {"^-12", "^2d", "^2d^5", "^5^2d"}) {
    same(kChords + "pattern q = c" + by + "\norder q\n", kChords + "order c" + by + "\n");
    same(kChords + "pattern q = c rev " + by + "\norder q\n", kChords + "pattern q = c rev\norder q" + by + "\n");
  }
  same(kChords + "pattern q = t^3\norder c+q\n", kChords + "order c+t^3\n");  // chord tones: an offset
  fails(kChords + "pattern q = t^2d\n", 11, 13, "put it on the layer in the order list");
  fails(kChords + "pattern q = c rev ^60\n", 11, 19, "transpose must be");
  fails(kChords + "pattern q = c~\n", 11, 13, "'^N' and '^Nd' only");
  fails(kChords + "pattern q = c>2\n", 11, 13, "'rot N' here");
  fails(kChords + "pattern q = d^2\n", 11, 13, "unknown pattern 'd'");
}

TEST_CASE("trk: rep and pad lengthen a copy") {
  same(kChords + "pattern q = c rep 3\norder q\n", kChords + "pattern l 24 k\norder l+c\n");
  auto s = ok(kChords + "pattern q = c len 2 pad 12\norder q c\n");
  CHECK(s.length() == 20);
  CHECK(at(s, 4, 0).on);
  CHECK_FALSE(at(s, 8, 0).on);
  // Bars go on: 2x4 repeated is 4x4, padded by 6 is 4 4 4 2.
  const std::string h = "track a note\npattern p 2x4\n| C4\n";
  CHECK(at(ok(h + "pattern q = p rep 2\n4:01 | D4\norder q\n"), 13, 0).retrig);
  CHECK(at(ok(h + "pattern q = p pad 14\n4:01 | D4\norder q\n"), 13, 0).retrig);
  CHECK(at(ok(h + "pattern q = p pad 2x7\n2:06 | D4\norder q\n"), 13, 0).retrig);
  fails(h + "pattern q = p pad 14\n4:02 | D4\n", 5, 1, "rows 0..1)");
  fails(h + "pattern q = p pad 4\n", 4, 19, "already has 8 rows");
  fails(h + "pattern q = p pad 0\n", 4, 19, "row count");
  fails(h + "pattern q = p rep 129\n", 4, 19, "1024 rows");
  fails(h + "pattern q = p rep\n", 4, 15, "needs a value");
  fails(h + "pattern q = p rows 4..9\n", 4, 20, "'pad N' first adds empty rows");
  fails(h + "pattern q = p rows 1:00..3:00\n", 4, 26, "'rep N' repeats");
}

TEST_CASE("trk: name>N plays a layer N rows later, as its rot copy") {
  const std::string h = "track a note vel\ntrack b note\npattern l 14 b\n| C2\npattern l3 14 b\n3 | C2\npattern p 4 a\n| C4 .5\n1 | D4>\n2 | x .9\n";
  const std::string g = "track a note vel\ntrack b note\npattern l 14 b\n| C2\npattern p 4 a\n| C4 .5\n1 | D4\n2 | x .9\n"
                        "pattern o 4 a\n| E4\npattern r = p rot 3\npattern ro = o rot 3\n";
  fails(h, 9, 5, "not a note");  // `>` is a ramp only on values
  for (const auto& [mark, copy] : {std::pair<std::string, std::string>{"l+p>3", "l+r"}, {"l+p>-1", "l+r"}, {"l+p>3^2", "l+r^2"},
                                   {"l+p>3~ l^1+p>3~", "l+r~ l^1+r~"}, {"l+p>7%2:o", "l+r%2:ro"}, {"l+p%2:-", "l+p>4%2:-"}})
    same(g + "order " + mark + "\n", g + "order " + copy + "\n");
  auto r = parse_trk(g + "order p>3*2 p l+r%2:ro\n");
  REQUIRE(r.ok());
  CHECK(r.warnings.empty());
  CHECK(r.pattern_names == std::vector<std::string>{"l", "p", "o", "r", "ro"});
  CHECK(r.song.step_pattern == std::vector<int>{1, 1, 1, 0});
  same(g + "section s l+p>3\norder s\n", g + "order l+r\n");
  fails(g + "order l+p@2>3\n", 13, 10, "'rot N' copy");
  fails(g + "order l+p>x\n", 13, 10, "N rows later");
  fails(g + "section s l+p\norder s>2\n", 14, 7, "cannot take '>'");
}

TEST_CASE("trk: a group transposes what is in it") {
  const std::string h = kChords + "section s c+t^1\n";
  same(h + "order (c^1 s*2)^3\n", h + "order c^4 s^3*2\n");
  same(h + "order (c s)^3*2\n", h + "order c^3 s^3 c^3 s^3\n");
  same(h + "order (c s)*2^3\n", h + "order c^3 s^3 c^3 s^3\n");
  same(h + "order ((c s)^1d c)^1d^2\n", h + "order c^2d^2 s^2d^2 c^1d^2\n");
  fails(h + "order (c c)^x\n", 12, 12, "transpose must be");
  fails(h + "order (c c)+t\n", 12, 10, "cannot be a layer");
}

TEST_CASE("trk: drop leaves out fields a new track lacks") {
  auto s = ok(kChords + "pattern q = c drop vel,cva to k\norder c+q\n");
  CHECK(line(s, 2, 0, 8) == line(s, 0, 0, 8));
  s = ok(kChords + "pattern q = c drop vel\norder q\n");
  CHECK(at(s, 0, 0).vel == 1.0f);
  CHECK(at(s, 4, 0).cva == 2.0f);
  fails(kChords + "pattern q = c to k\n", 11, 18, "no vel,cva field, which this pattern writes (leave it out: 'drop vel,cva to k')");
  fails(kChords + "pattern q = c drop note\n", 11, 20, "takes value fields");
  fails(kChords + "pattern q = c drop vel,cvb\n", 11, 24, "no track of this pattern has a cvb");
}

TEST_CASE("trk: a stretched ramp still steps every row") {
  const std::string h = "track a cva\npattern p 6\n| 0>\n2 | 1\n5 | 4>\npattern e 1\n| 8\n";
  auto s = ok(h + "pattern q = p stretch 4\norder q e\n");
  for (int r = 0; r <= 8; ++r) CHECK(at(s, r, 0).cva == doctest::Approx(static_cast<float>(r) / 8.0f));
  CHECK(at(s, 19, 0).cva == 1.0f);
  for (int r = 20; r <= 24; ++r) CHECK(at(s, r, 0).cva == doctest::Approx(static_cast<float>(r - 16)));  // out of the pattern
  s = ok("track a cva\npattern p 6\n| 0>\n4 | 4\npattern q = p rev stretch 2\npattern c = p rows 0..2 stretch 2\norder q c\n");
  CHECK(at(s, 2, 0).cva == 4.0f);
  for (int r = 2; r <= 10; ++r) CHECK(at(s, r, 0).cva == doctest::Approx(5.0f - static_cast<float>(r) * .5f));
  CHECK(at(s, 12 + 3, 0).cva == doctest::Approx(1.5f));
  CHECK(at(s, 12 + 5, 0).cva == 2.0f);  // cut off: holds
}

TEST_CASE("trk: rekey keeps a raised note the new scale has") {
  const std::string h = "track a note\nkey C minor\npattern p 4\n| C4\n| B3\n| Bb3\n| E4\nkey C major\npattern m = p rekey\nkey D major\npattern d = p rekey\norder m d\n";
  CHECK(line(ok(h), 0, 0, 8) == "C4 B3 B3 E4 D4 Cs4 Cs4 Fs4");
  // Outside both scales: the distance from the scale note below, as before.
  CHECK(line(ok("track a note\nkey C minor\npattern p 1\n| Fs4\nkey C major\npattern m = p rekey\norder m\n"), 0, 0, 1) == "Fs4");
}

TEST_CASE("trk: bars of several sizes") {
  const std::string h = "track a note\ntrack b note\npattern p 2x3+5 a\n2:02 | C4\n3:04 | D4\npattern f 1 b\n| E4\n";
  CHECK(at(ok(h + "order p\n"), 5, 0).retrig);
  auto s = ok(h + "order p+f@3:01\n");
  CHECK(s.length() == 11);
  CHECK(at(s, 7, 1).retrig);
  CHECK(at(ok(h + "pattern q = p rows 2:00..3:04\n2:00 | E4\norder q\n"), 3, 0).retrig);
  CHECK(at(ok(h + "pattern q = p stretch 2\n5:00 | E4\norder q\n"), 12, 0).retrig);  // 3 3 3 3 5 5
  CHECK(at(ok(h + "pattern q = p rev\n2:00 | E4\norder q\n"), 5, 0).retrig);          // 5 3 3
  fails(h + "pattern q = p rows 1..5\n1:00 | .\n", 9, 1, "has no bars");
  fails(h + "pattern q 2x3+5 a\n2:03 | C4\n", 9, 1, "bars 1..3, rows 0..2)");
  for (const char* bad : {"2x3+", "+4", "3x", "x4", "600+600", "1024x1024", "1000x99999999", "4x+2"})
    fails(h + "pattern q " + bad + " a\n", 8, 11, "3x14+18");
  fails(h + "pattern q 11 a\n1:00 | C4\n", 9, 1, "has no bars");
}

TEST_CASE("trk: _ in a lane empties, letters in a row are slices") {
  const std::string h = "track a note vel cva\npattern p 4\n| C4 .5 3\n1 | D4 .6 4\n";
  auto s = ok(h + "pattern q = p\nlane a _..5\nlane a.cva ._\norder q\n");
  CHECK_FALSE(at(s, 0, 0).on);
  CHECK(at(s, 1, 0).cva == 0.0f);
  CHECK(at(s, 1, 0).vel == doctest::Approx(.6f));
  CHECK(at(s, 3, 0).retrig);
  same(h + "pattern q = p\n| . _ _\norder q\n", h + "pattern q = p\nlane a.vel _\nlane a.cva _\norder q\n");
  fails(h + "lane a _\n", 5, 8, "already written");
  fails(h + "lane a.cva _\n", 5, 12, "already written");
  s = ok("track a note cva\npattern p 4\n| C4 a>\n2 | . c\n3 | . z\norder p\n");
  CHECK(at(s, 0, 0).cva == 10.0f);
  CHECK(at(s, 1, 0).cva == 11.0f);
  CHECK(at(s, 3, 0).cva == 35.0f);
  fails("track a note vel\npattern p 4\n| C4 a\n", 3, 6, "vel must be a number in 0..1, not 'a'");
  fails("track a note cva\npattern p 4\n| a\n", 3, 3, "not a note");
}

TEST_CASE("trk: an x before any pitch is reported on pitched tracks") {
  const auto w = [](const std::string& t) {
    auto r = parse_trk(t);
    REQUIRE(r.ok());
    return r.warnings;
  };
  const std::string h = "track h note\ntrack b note from h\npattern c 4 h\n| C3 \npattern x 4 b\nlane b x.x.\n";
  auto got = w(h + "order c+x*2\n");
  REQUIRE(got.size() == 1);
  CHECK(got[0].line == 6);
  CHECK(got[0].msg.find("track 'b' sounds before any pitch") != std::string::npos);
  CHECK(w(h + "pattern y 4 b\n| t1\norder c+y c+x\n").empty());
  const std::string d = "track d note\npattern x 2\nlane d xx\n";
  CHECK(w(d + "order x\n").empty());  // a drum
  CHECK(w(d + "pattern y 2\n| C3:1\norder x y\n").size() == 1);
}

TEST_CASE("trk: copies, groups and shifted layers move tuplets and early notes too") {
  const std::string h = "track a note vel\ntrack b note\npattern p 2\n| A3,B3 .5\n| C4@-.25\n";
  CHECK(heard(ok(h + "pattern q = p^2 drop vel only a to b\norder q\n"), 1) == "0c 0.5e 0.75f");
  CHECK(heard(ok(h + "order (p p^1)^2\n")) == "0c 0.5e 0.75f 2d 2.5f 2.75g");
  CHECK(heard(ok(h + "pattern q = p rot 1\norder q\n")) == heard(ok(h + "order p>1\n")));
  // A shifted free line comes in on its own row N, of the shifted pattern.
  CHECK(heard(ok("track k note\ntrack a note\npattern bar 2 k\n| x\npattern s 3 a\n| A3\n| B3\n| C4\norder bar bar+s~1>1\n"), 1) == "2a 3c");
}

TEST_CASE("trk: found where features meet") {
  const std::string a = "track a note cva\n";
  // A slur right after a length that ends on it does not let the gate drop.
  for (const char* late : {".05", ".1", ".3", "-.2", ".7"}) {
    const TrkSong s = ok("track a note late " + std::string(late) + "\npattern p 4\n| C4:1\n| ~D4:1\norder p\n");
    CHECK(std::count_if(s.hits.begin(), s.hits.end(), [](const auto& h) { return h.note && !h.on; }) == 1);
  }
  // A shifted ratchet ends with its note.
  CHECK(heard(ok("track a note len 1\npattern p 4\n|\n| C4*4@-.5\norder p\n")) == "0.5d 0.875d 1.25d 1.5-");
  // Bare values move with a late copy.
  CHECK(heard(ok(a + "pattern p 4\n| C4 1\n2 | . 5\npattern q = p late .5\norder q\n")) == "0.5d 2.5=");
  // A repeated copy climbs as a repeated entry does, notes or not.
  const std::string up = a + "pattern up 2\n| C4 0>\n| D4\npattern top 1\n| . 8\n";
  const auto want = ok(up + "order up*2 top\n");
  for (const char* copy : {"pattern u = up rep 2\norder u top\n", "pattern u = up\norder u*2 top\n"}) {
    const auto s = ok(up + copy);
    for (int r = 0; r < 5; ++r) CHECK(at(s, r, 0).cva == doctest::Approx(at(want, r, 0).cva));
  }
  CHECK(at(want, 3, 0).cva == doctest::Approx(6.0f));
  // `rev` turns round only what is heard of a tuplet cut short.
  CHECK(heard(ok(a + "pattern p 4\n| A3,B3,C4,D4:4\n2 | E4:2\npattern q = p rev\norder q\n")) == "0h 2c 3a");
  // Stretching keeps a roll's staccato.
  CHECK(heard(ok(a + "pattern p 1\n| x*2:.5\npattern q = p stretch 2\norder q\n")) == "0a 0.25- 0.5a 0.75-");
  fails(a + "pattern p 1\n| C4\npattern q = p\nlane a.cva 7\n| _\n", 6, 3, "'_' empties");
}

TEST_CASE("trk: a ringing note is named where it is written") {
  const auto w = [](const std::string& t) {
    auto r = parse_trk(t);
    REQUIRE(r.ok());
    return r.warnings;
  };
  const std::string head = "track a note\ntrack b note\npattern step 16 a\npattern rest 32 a\n";
  // The step ends in the second pass of `l`, before D4 could end its C4.
  auto cut = w(head + "pattern l 12 b\n| C4\n8 | D4\n10 | E4:2\norder step+l rest\n");
  REQUIRE(cut.size() == 1);
  CHECK(cut[0].line == 6);
  CHECK(cut[0].col == 3);
  CHECK(cut[0].msg.find("'C4' on row 0 of 'l', track 'b', has no length and rings on for 32 rows after the step's end cuts 'l' short after row 3") == 0);
  // The step's end is not to blame if nothing later would have ended the note.
  auto whole = w(head + "pattern l 12 b\n| D4:2\n2 | C4\norder step+l%2:- rest\n");
  REQUIRE(whole.size() == 1);
  CHECK(whole[0].line == 7);
  CHECK(whole[0].msg.find("after the pattern stops") != std::string::npos);
  // Copies share the note they were made from.
  CHECK(w(head + "pattern l 16 b\n| C4\npattern m = l\norder step+l rest step+m rest\n").size() == 1);
}

TEST_CASE("trk: an x rings on only where its length may be heard") {
  const auto w = [](const std::string& fields, const std::string& rows) {
    auto r = parse_trk("track a note\ntrack b " + fields + "\npattern p 16 b\n" + rows + "pattern rest 32 a\norder p rest\n");
    REQUIRE(r.ok());
    return r.warnings;
  };
  CHECK(w("note", "lane b x... x... x... x...\n").empty());
  CHECK(w("note vel", "| x .5\n4 | off\n8 | x\n").empty());
  auto chop = w("note cva", "lane b x... x...\nlane b.cva 3...5...\n");
  REQUIRE(chop.size() == 1);
  CHECK(chop[0].line == 4);
  CHECK(chop[0].col == 13);
  CHECK(chop[0].msg.find("'x' on row 4 of 'p'") == 0);
  CHECK(chop[0].msg.find("a length: x:4") != std::string::npos);
  CHECK(w("note", "| x:2\n4 | x\n").size() == 1);
  CHECK(w("note", "| C4\n4 | x\n").size() == 1);
  CHECK(w("note len 1", "| C4\n4 | x\n").empty());
}

TEST_CASE("trk: a misspelled note is answered with the right one") {
  const std::string h = "track a note cva cvb cvd\npattern p 1\n| ";
  const std::pair<const char*, const char*> kCases[] = {
      {"c4", "'C4'"}, {"C#4", "'Cs4'"}, {"E♭3", "'Eb3'"}, {"F♯3", "'Fs3'"}, {"C-4", "'C4'"}, {"C#-4", "'Cs4'"}, {"bb3", "'Bb3'"},
      {"~d4", "'~D4'"}, {"c4:2", "'C4'"}, {"C", "'C3'"}, {"Bb", "'Bb3'"}, {"Dm7", "'D3m7'"}, {"F#m7", "'Fs3m7'"}, {"Bbmin7", "'Bb3m7'"},
      {"Csus4", "'C3sus4'"}, {"c3m7", "'C3m7'"}, {"C36", "'maj6'"}, {"C35", "'pow'"}, {"OFF", "'off'"}, {"^^^", "'off'"}, {"X", "'x'"}};
  for (const auto& [wrote, meant] : kCases) fails(h + wrote + "\n", 3, 3, std::string("(did you mean ") + meant);
  fails(h + "~x\n", 3, 3, "joined to its pitch");
  fails(h + ".:2\n", 3, 3, "empty cell takes no suffix");
  fails(h + "(C4,D4):2\n", 3, 3, "no brackets");
  fails(h + "C4>\n", 3, 3, "a ramp '>' goes on a value");
  fails(h + "C4 e4\n", 3, 6, "did you mean 'E4'?");
  fails(h + "C4 E4:2\n", 3, 6, "go on the note");
  fails(h + "C4 .5#x\n", 3, 6, "needs a space before its '#'");
  fails(h + "C4 >.5\n", 3, 6, "goes after its value");
  fails(h + "\xC2\xA0" "C4\n", 3, 3, "no-break space");
}

TEST_CASE("trk: a mark given twice is an error, not the last one's") {
  const std::string h = "track a note\ntrack b note\npattern p 4 a\npattern q 4 b\n";
  fails(h + "| C4:2:3\n", 5, 7, "':' is given twice");
  fails(h + "lane b@.1@.2 x\n", 5, 10, "'@' is given twice");
  fails(h + "order p^2^3\n", 5, 10, "'^' is given twice");
  fails(h + "order p+q@1@2\n", 5, 12, "'@' is given twice");
  fails(h + "order p>1>2\n", 5, 10, "'>' is given twice");
  fails(h + "order (p p)*2*3\n", 5, 11, "'*' is given twice");
  fails("track a note len 1 len 2\n", 1, 20, "'len' is given twice");
  fails("track a note\ntrack b note\ntrack c note from a from b\n", 3, 21, "'from a,b'");
  ok("track a note\nkey C major\npattern p 1\n| C4\norder p^2d^5\n");
}

TEST_CASE("trk: diagnostics name what was written and what to write") {
  const std::string h = "track kick note\ntrack bass note vel\npattern p 4 bass\n";
  fails("track Kick note\n", 1, 7, "not 'Kick' (did you mean 'kick'?)");
  fails("track a note, vel\n", 1, 9, "not commas");
  fails("track a note vell\n", 1, 14, "did you mean 'vel'?");
  fails("track a note\ntrack b note\ntrack c note from a b\n", 3, 21, "'from a,b'");
  fails("track a note\nkey F# minor\n", 2, 5, "did you mean 'Fs'?");
  fails("track a note\nkey E min\n", 2, 7, "did you mean 'minor'?");
  fails(h + "pattern q p rev\n", 4, 11, "'pattern q = p ...'");
  fails(h + "pattern q = p+3\n", 4, 13, "operations follow the name");
  fails(h + "pattern q = p rot\n", 4, 15, "('rot 3')");
  fails(h + "section s p\npattern q = s\n", 5, 13, "that is a section");
  fails(h + "2 | C4\n1 | C4\n", 5, 1, "row 1 comes after row 2");
  fails(h + "0 C4\n", 4, 1, "not 'C4'");
  fails(h + "0A | C4\n", 4, 1, "not '0A'");
  fails(h + "| x | x\n", 4, 5, "(1: bass)");
  fails(h + "lane kick x\n", 4, 6, "(tracks: bass)");
  CHECK(parse_trk(h + "lane kick x\n").errors[0].msg.find("did you mean") == std::string::npos);
  fails(h + "lane bass.cva 1\n", 4, 6, "it holds note, vel");
  fails(h + "kick x...\n", 4, 1, "'lane kick x...x...'");
  fails(h + "// hi\n", 4, 1, "comments start with '#'");
  fails("\xEF\xBB\xBFtrack a note\n", 1, 1, "byte order mark");
  fails("tempo 120\n", 1, 1, "the patch's clock sets it");
  fails(h + "order\n", 4, 1, "order needs entries");
  fails(h + "order p *4\n", 4, 9, "pattern name is missing");
  fails(h + "order p+\n", 4, 9, "pattern name is missing");
  fails(h + "order p x4\n", 4, 9, "a repeat is 'name*4'");
  fails(h + "order p, p\n", 4, 7, "not commas");
  fails(h + "order p-5\n", 4, 7, "write 'p^-5'");
  fails(h + "order |: p :|\n", 4, 12, "goes back to '|:'");
  fails(h + "order p%2:*4\n", 4, 11, "needs the pattern to play instead");
}

TEST_CASE("trk: a MIDI number in a note field is warned about, once a track") {
  const auto r = parse_trk("track a note cva\npattern p 4\n0 | 60 60\n1 | 48\norder p\n");
  REQUIRE(r.ok());
  REQUIRE(r.warnings.size() == 1);
  CHECK(r.warnings[0].line == 3);
  CHECK(r.warnings[0].msg.find("not a MIDI note") != std::string::npos);
  CHECK(parse_trk("track a note cva\npattern p 4\n0 | -5 60\norder p\n").warnings.empty());
}

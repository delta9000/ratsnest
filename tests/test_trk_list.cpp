// `check song.trk [--notes]`: a song listed for proofreading.
#include <string>
#include <vector>
#include <doctest/doctest.h>
#include "io/trk_list.h"

namespace {

// The listing with each run of spaces squeezed to one.
std::string squeeze(const std::string& s) {
  std::string out;
  for (const char c : s)
    if (c != ' ' || out.empty() || out.back() != ' ') out += c;
  return out;
}

std::string notes(const std::string& song, const std::vector<double>& times = {}) {
  const auto p = ms::io::parse_trk(song);
  REQUIRE_MESSAGE(p.ok(), (p.errors.empty() ? "" : p.errors[0].msg));
  return squeeze(ms::io::list_notes(p, times));
}

// Whether the listing of `song` has `line` (its start).
void lists(const std::string& song, const std::string& line) {
  const std::string all = "\n" + notes(song);
  CHECK_MESSAGE(all.find("\n" + line) != std::string::npos, line << " not in" << all);
}

}  // namespace

TEST_CASE("trk_list: a note shows the fields the song writes, as written") {
  CHECK(notes("track a note vel cva cvb cvd\npattern p 4\n0 | C4 .5 G3 7 .\norder p\n") ==
        "a C4 vel .5 cva G3 cvb 7 4 row(s) row 0 (step 0, p row 0)\n");
  CHECK(notes("track a note vel cva\npattern p 4\n0 | C4\norder p\n") == "a C4 4 row(s) row 0 (step 0, p row 0)\n");
  lists("track h note cva\ntrack a note cva from h\npattern p 4\n0 | C4 E4 | t2 t1+7\norder p\n", "a E4 cva G4 4");
  lists("track h note cva cvb\ntrack a note cva cvb cvh from h\npattern p 4\n0 | Eb3m | n 9\n2 | Cs3 F3 Ab3 | .\norder p\n", "a Cs3 cva F3 cvb Ab3 cvh 9 4");
}

TEST_CASE("trk_list: an overlay's values are listed as it writes them, then the ones under it again") {
  CHECK(notes("track a note cva\npattern p 4\n| C4 Eb4\n1 | x\n2 | x\npattern o 1\n| . 5\norder p+o@1\n") ==
        "a C4 cva Eb4 1 row(s) row 0 (step 0, p row 0)\na C4 cva 5 1 row(s) row 1 (step 0, p row 1)\n"
        "a C4 cva Eb4 2 row(s) row 2 (step 0, p row 2)\n");
}

TEST_CASE("trk_list: chance, delay, ratchet, slur, late off, cents and hits") {
  const std::string head = "track a note\npattern p 4\n";
  lists(head + "0 | C4?.5*3@.25\norder p\n", "a C4*3@.25?.5 3.75 row(s)");
  lists(head + "0 | C4\n1 | ~D4\norder p\n", "a ~D4 3 row(s) row 1 ");
  lists(head + "0 | C4\n1 | off@.5\norder p\n", "a C4 1.5 row(s) row 0 ");
  lists(head + "0 | C4:.5\n1 | x*4:.5\n2 | C4@-.25\norder p\n", "a C4*4 .625 row(s) row 1 ");
  lists(head + "0 | C4:.5\n2 | D4@-.25\norder p\n", "a D4@-.25 2.25 row(s) row 2 ");
  CHECK(notes(head + "0 | C4,~D4,off,x:2?.5\norder p\n") ==
        "a C4?.5 .5 row(s) row 0 (step 0, p row 0)\na ~D4@.5 .5 row(s) row 0 (step 0, p row 0)\n"
        "a D4@.5 .5 row(s) row 1 (step 0, p row 1)\n");
  lists(head + "0 | 0.0117\norder p\n", "a A3+14c 4");
  lists(head + "0 | -0.01\norder p\n", "a A3-12c 4");
  lists(head + "0 | 12\norder p\n", "a 12 4");
  lists(head + "0 | x\n1 | C4\n2 | x\norder p\n", "a x 1 row(s) row 0 ");
  lists(head + "0 | x\n1 | C4\n2 | x\norder p\n", "a C4 2 row(s) row 2 ");
}

TEST_CASE("trk_list: changes no note shows, a ramp on one line") {
  const std::string head = "track k cva cvb\npattern p 16\n";
  CHECK(notes(head + "0 | 0> 5\n8 | 4 .\n12 | 1 6\norder p\n") ==
        "k . cva 0>4 (8 rows) cvb 5 row 0 (step 0, p row 0)\n"
        "k . cva 1 cvb 6 row 12 (step 0, p row 12)\n");
  // Up and down again, across a step.
  CHECK(notes(head + "0 | 0>\norder p r q\npattern r 16\n0 | 16>\npattern q 4\n0 | 48>\n3 | 5\n") ==
        "k . cva 0>16 (16 rows) row 0 (step 0, p row 0)\n"
        "k . cva 16>48 (16 rows) row 16 (step 1, r row 0)\n"
        "k . cva 48>5 (3 rows) row 32 (step 2, q row 0)\n");
  CHECK(notes("track a note vel\npattern p 4\n0 | C4 .5\n2 | . .7\norder p\n") ==
        "a C4 vel .5 4 row(s) row 0 (step 0, p row 0)\na . vel .7 row 2 (step 0, p row 2)\n");
  lists("track k cva\npattern p 4\n0 | A3>\n2 | C4\norder p\n", "k . cva A3>C4 (2 rows) row 0");
}

TEST_CASE("trk_list: pitches are spelled as written, or in the key") {
  const auto song = [](const std::string& key, const std::string& note, const std::string& order) {
    return key + "track a note\npattern p 1\n0 | " + note + "\npattern spare 4\n0 | Bb3\n1 | Bb3\norder " + order + " spare\n";
  };
  lists(song("", "Eb3", "p"), "a Eb3 ");
  lists(song("", "Ds3", "p"), "a Ds3 ");
  lists(song("", "Eb3", "p^5"), "a Ab3 ");
  lists(song("", "Cs3", "p^5"), "a Fs3 ");
  lists(song("", "C3", "p^1"), "a Db3 ");                 // the song writes flats
  lists(song("key D minor\n", "Cs3", "p"), "a Cs3 ");
  lists(song("key D minor\n", "Cs3", "p^5"), "a Fs3 ");   // G minor's leading note
  lists(song("key D minor\n", "F3", "p^5"), "a Bb3 ");
  lists(song("key D minor\n", "C3", "p^2"), "a D3 ");
  lists(song("key D minor\n", "Bb3", "p^-3"), "a G3 ");
  lists(song("key E minor\n", "E3", "p^1d"), "a Fs3 ");
  lists(song("key A minor\n", "G3", "p^2"), "a A3 ");
  lists(song("key C major\n", "E3", "p^2"), "a Fs3 ");    // D major
  lists(song("key C major\n", "E3", "p^3"), "a G3 ");
  lists(song("key C major\n", "B3", "p^-1"), "a As3 ");   // B major
}

TEST_CASE("trk_list: a section names the place, row times come first") {
  const std::string song = "track a note\npattern p 2\n0 | C4\n1 | D4\nsection verse p\norder p verse^2\n";
  lists(song, "a D4 1 row(s) row 2 (step 1, verse: p row 0)");
  CHECK(notes(song, {0.0, 0.5, 59.9996, 125.25}) ==
        " 0:00.000 a C4 1 row(s) row 0 (step 0, p row 0)\n 0:00.500 a D4 1 row(s) row 1 (step 0, p row 1)\n"
        " 1:00.000 a D4 1 row(s) row 2 (step 1, verse: p row 0)\n 2:05.250 a E4 1 row(s) row 3 (step 1, verse: p row 1)\n");
}

TEST_CASE("trk_list: the track table") {
  const auto p = ms::io::parse_trk("track a note\ntrack kick note\ntrack k cva\npattern p 4\n0 | Eb3 | x | 1\n1 | Bb3 | . | 2\norder p\n");
  REQUIRE(p.ok());
  CHECK(squeeze(ms::io::list_tracks(p)) ==
        " 1 a 2 notes Eb3..Bb3 longest 3 row(s) from row 1 (step 0, p row 1)\n"
        " 2 kick 1 notes x..x longest 4 row(s) from row 0 (step 0, p row 0)\n 3 k 0 notes\n");
}

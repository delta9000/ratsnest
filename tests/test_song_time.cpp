// Song lengths measured on the clock's part of a patch (engine/song_time.h),
// against the tracker's own outputs in the whole patch, sample by sample.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <doctest/doctest.h>
#include "engine/song_time.h"
#include "graph/subs.h"

using namespace ms;

namespace {
std::unique_ptr<graph::Graph> build(const std::string& src, double rate = 48000.0) {
  graph::PatchBuild b = graph::build_patch(src, "test.patch", rate);
  for (const auto& e : b.compiled.errors) FAIL(e.msg);
  return std::move(b.compiled.graph);
}

// A tracker declaration, its one-track song written beside the test's files.
std::string song(const std::string& name, const std::string& order, const std::string& rows, int n) {
  const std::string path = (std::filesystem::temp_directory_path() / ("ms_song_time_" + name + ".trk")).string();
  std::ofstream(path) << "track a note cva\npattern p " << n << " a\n" << rows << "order " << order << "\n";
  return name + " = tracker { file: \"" + path + "\" }\n";
}

struct Seen { std::vector<long> ends, rows; };

// What the tracker `name` does over `frames` of the whole patch: the samples
// its `end` rises on, and its first `n` row triggers.
Seen watch(const std::string& src, double rate, const std::string& name, size_t n, size_t frames) {
  engine::Engine e(build(src, rate));
  size_t node = 0;
  while (e.graph().nodes[node].name != name) ++node;
  const auto port = [&](const char* p) {
    return static_cast<size_t>(e.graph().nodes[node].info->output_index(p));
  };
  const size_t end = port("end"), trig = port("row_trig");
  Seen s;
  bool was = false;
  for (size_t i = 0; i < frames; ++i) {
    float l = 0, r = 0;
    e.process(&l, &r, 1);
    const bool now = e.output_value(node, end) > 0.5f;
    if (now && !was) s.ends.push_back(static_cast<long>(i));
    was = now;
    if (e.output_value(node, trig) > 0.5f && s.rows.size() < n) s.rows.push_back(static_cast<long>(i));
  }
  return s;
}

void matches(const std::string& src, double rate, size_t wraps, size_t frames) {
  const auto songs = engine::measure_songs(*build(src, rate), wraps);
  REQUIRE_FALSE(songs.empty());
  for (const auto& s : songs) {
    CAPTURE(s.name);
    CHECK(s.problem.empty());
    const Seen seen = watch(src, rate, s.name, s.row_start.size(), frames);
    REQUIRE(seen.ends.size() >= s.ends.size());
    REQUIRE(seen.rows.size() == s.row_start.size());
    for (size_t i = 0; i < s.ends.size(); ++i) CHECK(std::lround(s.ends[i] * rate) == seen.ends[i]);
    for (size_t i = 0; i < seen.rows.size(); ++i) CHECK(std::lround(s.row_start[i] * rate) == seen.rows[i]);
  }
}
const std::string kNotes = "00 | C3 .1\n02 | E3 .5\n";
}  // namespace

TEST_CASE("song time: a fixed tempo") {
  const auto g = build("t = transport { bpm: 120, division: 4 }\nt.clock -> song.clock\n" +
                       song("song", "p", kNotes, 8) + "song.gate1 -> out\n");
  const auto songs = engine::measure_songs(*g);
  REQUIRE(songs.size() == 1);
  CHECK(songs[0].rows == 8);
  CHECK(songs[0].ends == std::vector<double>{1.0});
  CHECK(songs[0].row_start[4] == 0.5);
  CHECK(engine::song_line(songs[0]) == "song: 0:01.000, 8 rows");
}

TEST_CASE("song time: matches the whole patch to the sample") {
  // Swing, and a tempo the song sets itself through a column whose changes
  // land late in the row, so feedback and sub-row timing both count.
  const std::string self = "t = transport { bpm: 137, division: 4, swing: .3 }\nt.clock -> song.clock\n"
                           "song.cva1 -> t.bpm : 60\nx = vco\nx -> out\n" +
                           song("song", "p |: p", "00 | C3 .1\n03 | E3@.4 .9\n05 | x*3 .2\n", 8);
  matches(self, 48000.0, 2, 180000);
  matches(self, 44100.0, 2, 180000);
  // A form tracker sets the tempo of another song, and its clock ends it.
  const std::string form = "t = transport { bpm: 100, division: 4 }\nt.clock -> song.clock\n"
                           "t.beat -> form.clock\nform.cva1 -> t.bpm : 80\n"
                           "song.end -> d\nd = delay { time: 3ms }\nd -> t.swing : .01\n" +
                           song("form", "p", kNotes, 4) + song("song", "p p", kNotes, 8);
  matches(form, 44100.0, 1, 180000);
}

TEST_CASE("song time: no length is reported, not waited for") {
  const std::string s = song("song", "p", kNotes, 8);
  CHECK(engine::measure_songs(*build("x = vco\nx -> out\n")).empty());
  auto r = engine::measure_songs(*build(s + "song.gate1 -> out\n"));
  CHECK(r.at(0).ends.empty());
  CHECK(engine::song_line(r[0]) == "song: no length (no clock after 0:00.000), 8 rows");
  // A MIDI clock input is silent offline; a reset every bar never lets it end.
  r = engine::measure_songs(*build("m = midi\nm.gate1 -> song.clock\n" + s));
  CHECK(r.at(0).problem == "no clock after 0:00.000");
  r = engine::measure_songs(*build("t = transport { bpm: 240 }\nt.clock -> song.clock\nt.beat -> song.reset\n" + s, 8000.0));
  CHECK(r.at(0).ends.empty());
  CAPTURE(r[0].problem);
  CHECK(r[0].problem.find("still playing at 30:00") == 0);
}

TEST_CASE("song time: render spans") {
  using engine::SongTime;
  const auto looped = [](const char* name, double start, double end, double next) {
    SongTime s;
    s.name = name, s.loops = true, s.loop_start = start, s.ends = {end, next};
    return s;
  };
  SongTime ends;
  ends.name = "ends", ends.ends = {9.0};
  const auto a = looped("a", 0, 4, 8), b = looped("b", 1, 2, 3), c = looped("c", 0, 3, 6);
  auto s = engine::render_span({a, b, ends}, false, 48000);
  CHECK((s.start == 0.0 && s.end == 9.0 && s.warnings.empty()));
  s = engine::render_span({b, a}, true, 48000);  // one-second passes fit four times
  CHECK((s.start == 4.0 && s.end == 8.0 && s.warnings.empty()));
  s = engine::render_span({a, c, ends, looped("late", 5, 7, 9)}, true, 48000);
  CHECK((s.start == 4.0 && s.warnings.size() == 3));
  s = engine::render_span({ends}, true, 48000);
  CHECK(s.start == s.end);
  s = engine::render_span({a, looped("off by one", 0, 2, 4 + 1 / 48000.0)}, true, 48000);
  CHECK(s.warnings.empty());
}

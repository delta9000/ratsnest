// Every shipped song's notes, end to end: tests/data/song-notes.txt holds a
// note count and a hash of `check --notes` per track, and what `check` says of
// each patch's song length. The render baseline hears only 8 seconds.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <doctest/doctest.h>
#include "engine/song_time.h"
#include "graph/subs.h"
#include "io/trk.h"
#include "io/trk_list.h"

namespace {

namespace fs = std::filesystem;
const auto kRoot = fs::path(__FILE__).parent_path().parent_path();
const auto kNotes = kRoot / "tests" / "data" / "song-notes.txt";

// FNV-1a.
uint32_t hash(const std::string& s) {
  uint32_t h = 2166136261u;
  for (const char c : s) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
  return h;
}

// `a.trk drums 96 1f2e3d4c`: a track, its lines in `check --notes`, their hash.
void add_song(const std::string& name, const std::string& text, std::vector<std::string>& out) {
  const ms::io::TrkParse p = ms::io::parse_trk(text);
  CAPTURE(name);
  REQUIRE(p.ok());
  std::vector<std::string> lines(p.track_names.size());
  std::istringstream all(ms::io::list_notes(p));
  for (std::string line; std::getline(all, line);) {
    const auto it = std::find(p.track_names.begin(), p.track_names.end(), line.substr(0, line.find(' ')));
    REQUIRE(it != p.track_names.end());
    lines[static_cast<size_t>(it - p.track_names.begin())] += line + "\n";
  }
  for (size_t t = 0; t < lines.size(); ++t) {
    char buf[32];
    std::snprintf(buf, sizeof buf, " %td %08x", std::count(lines[t].begin(), lines[t].end(), '\n'), hash(lines[t]));
    out.push_back(name + " " + p.track_names[t] + buf);
  }
}

std::vector<std::string> song_lines() {
  std::vector<std::string> files, out;
  const auto mine = kRoot / "patches" / "mine";  // the reader's own (git-ignored)
  for (auto it = fs::recursive_directory_iterator(kRoot / "patches"); it != fs::recursive_directory_iterator(); ++it) {
    if (it->path() == mine) it.disable_recursion_pending();
    else if (const auto ext = it->path().extension(); ext == ".trk" || ext == ".patch") files.push_back(it->path().string());
  }
  std::sort(files.begin(), files.end());
  for (const auto& f : files) {
    const std::string name = fs::path(f).lexically_relative(kRoot).generic_string();
    std::string src;
    REQUIRE(ms::graph::read_text_file(f, src));
    if (f.ends_with(".trk")) {
      add_song(name, src, out);
      continue;
    }
    const auto b = ms::graph::build_patch(src, f, 48000.0);
    CAPTURE(name);
    REQUIRE(b.compiled.ok());
    for (const auto& s : ms::engine::measure_songs(*b.compiled.graph)) out.push_back(name + " " + ms::engine::song_line(s));
  }
  return out;
}

}  // namespace

TEST_CASE("song notes: every shipped song plays the notes it did, for as long") {
  const auto now = song_lines();
  REQUIRE(now.size() > 100);
  if (const char* u = std::getenv("RATSNEST_UPDATE_BASELINE"); u != nullptr && *u == '1') {
    std::ofstream f(kNotes);
    f << "# tests/test_song_notes.cpp. Per song and track: lines in `check --notes` and\n"
         "# their hash; per patch: how long its songs last. Regenerate with\n"
         "# `mise run baseline`.\n";
    for (const auto& line : now) f << line << '\n';
    MESSAGE("rewrote " << kNotes.string());
    return;
  }
  std::vector<std::string> was;
  std::ifstream f(kNotes);
  for (std::string line; std::getline(f, line);)
    if (!line.starts_with("#")) was.push_back(line);
  const std::string hint = "; compare `ratsnest check <song> --notes` with the last commit's build. If it is meant "
                           "(or a new song), run `mise run baseline`";
  for (const auto& line : now)
    CHECK_MESSAGE(std::find(was.begin(), was.end(), line) != was.end(), ("changed or new: " + line + hint));
  for (const auto& line : was)
    CHECK_MESSAGE(std::find(now.begin(), now.end(), line) != now.end(), ("was: " + line));
}

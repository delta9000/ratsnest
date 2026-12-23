// The tracker's file loader: a non-RT build pass after subpatch expansion.
// See docs/superpowers/specs/2026-10-21-tracker-design.md §5.
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include "dsl/suggest.h"
#include "dsp/module.h"
#include "graph/subs.h"
#include "io/trk.h"

namespace ms::graph {
namespace {

void set_text(dsl::ModuleDecl& m, const dsl::ParamDecl& at, std::string text) {
  auto it = std::find_if(m.params.begin(), m.params.end(),
                         [](const dsl::ParamDecl& p) { return p.name == "text"; });
  dsl::ParamDecl p{"text", {dsl::Value::Kind::Str, 0.0, std::move(text), {}}, at.line, at.col};
  if (it == m.params.end()) m.params.push_back(std::move(p));
  else *it = std::move(p);
}

constexpr std::string_view kCols[] = {"voct", "gate", "vel", "cva", "cvb", "cvd", "cve", "cvf", "cvg", "cvh", "slide"};

template <class Items, class T>
bool contains(const Items& items, const T& x) {
  return std::find(std::begin(items), std::end(items), x) != std::end(items);
}

// The track number of a per-track output (`cva6` -> 6, `cvd12` -> 12), or 0
// for the rest; names past the bank are not ports and compile reports them.
int track_of(const std::string& port) {
  const size_t d = std::min(port.find_first_of("123456789"), port.size());
  const std::string num = port.substr(d);
  const int n = std::atoi(num.c_str());
  return contains(kCols, port.substr(0, d)) && n <= io::kTrkTracks && std::to_string(n) == num ? n : 0;
}

struct Song { std::string path; io::TrkParse trk; };
using Songs = std::unordered_map<std::string, Song>;  // by tracker module

// Why `song.<port>`, one name, cannot be read ("" if it can, or if compile
// says it better): an undeclared track's number, or a track with no column.
std::string check_port(const Song& s, const std::string& tracker, const std::string& port) {
  const auto& names = s.trk.track_names;
  if (const int t = track_of(port); t > 0) {  // an undeclared track would read a silent 0
    if (t <= s.trk.song.tracks) return "";
    return "'" + tracker + "." + port + "' reads track " + std::to_string(t) + ", but '" + s.path +
           "' declares " + std::to_string(s.trk.song.tracks) + " (" + dsl::join(names) + ")";
  }
  if (contains(kCols, port)) return "";  // a bank, as `voice` reads it
  std::vector<std::string> known;
  for (const auto& o : dsp::find_module("tracker")->outputs) known.emplace_back(o.name);
  const size_t outputs = known.size();
  known.insert(known.end(), names.begin(), names.end());
  const std::string near = dsl::closest_name(port, known);
  if (static_cast<size_t>(std::find(known.begin(), known.end(), near) - known.begin()) < outputs ||
      near.empty()) return "";
  const std::string track = tracker + "." + near;
  return (near == port ? "'" + track + "' is a track of '" + s.path + "', not an output; name its column: '"
                       : "'" + tracker + "' has no output or track '" + port + "'; did you mean '") +
         track + ".gate' or '" + track + ".voct'?";
}

// Turns a port written by track name into its number, `kick.gate` -> `gate1`.
// Returns why it cannot be read, or "".
std::string number_port(const Song& s, const std::string& tracker, std::string& port) {
  const size_t dot = port.find('.');
  if (dot == std::string::npos) return check_port(s, tracker, port);
  const auto& names = s.trk.track_names;
  const std::string track = port.substr(0, dot), col = port.substr(dot + 1);
  const size_t i = static_cast<size_t>(std::find(names.begin(), names.end(), track) - names.begin());
  if (i == names.size())
    return "'" + s.path + "' has no track '" + track + "'" + dsl::did_you_mean(track, names) +
           " (tracks: " + dsl::join(names) + ")";
  std::vector<std::string> cols{"voct", "gate", "vel", "slide"};  // live without a field too
  for (const auto& f : s.trk.track_fields[i])
    if (f.starts_with("cv")) cols.push_back(f);
  if (!contains(cols, col))
    return "track '" + track + "' of '" + s.path + "' " +
           (contains(kCols, col) ? "declares no '" + col + "', so it would always read 0"
                                 : "has no column '" + col + "'" + dsl::did_you_mean(col, cols)) +
           " (columns: " + dsl::join(cols) + ")";
  port = col + std::to_string(i + 1);
  return "";
}

// The declared module `chain` is under, "" if it names one itself: the
// longest dot-prefix, so a module declared `song.kick` keeps its ports.
std::string owner(const std::unordered_set<std::string>& declared, const std::string& chain) {
  std::string head = chain;
  while (!declared.count(head)) {
    const size_t dot = head.rfind('.');
    if (dot == std::string::npos) return "";
    head.resize(dot);
  }
  return head == chain ? "" : head;
}

// Every cable read from a tracker, after expansion and before anything looks
// a port up: names become numbers here, so the rest sees numbered ports only.
void number_cables(dsl::PatchAst& ast, const Songs& songs, Diags& errors) {
  std::unordered_set<std::string> declared;
  for (const auto& m : ast.modules) declared.insert(m.name);
  for (auto& c : ast.cables) {
    // The lexer keeps `song.kick.gate` as one name until compile splits it.
    const std::string tracker = c.src.is_literal ? "" : owner(declared, c.src.module);
    const auto it = songs.find(tracker);
    if (it == songs.end()) continue;
    std::string port = c.src.module.substr(tracker.size() + 1);
    std::string why = number_port(it->second, tracker, port);
    if (why.empty()) c.src.module = tracker + "." + port;
    else errors.push_back({c.src.line, c.src.col, std::move(why), c.src_file()});
  }
}

void embed(Songs& songs, dsl::ModuleDecl& m, const dsl::ParamDecl& pf,
           const std::string& patch_dir, const FileReader& read,
           std::vector<std::string>& files, Diags& errors, Diags& warnings) {
  const std::filesystem::path dir =
      m.file.empty() ? std::filesystem::path(patch_dir)
                     : std::filesystem::path(m.file).parent_path();
  const std::string path = (dir / pf.value.str).lexically_normal().string();
  if (std::find(files.begin(), files.end(), path) == files.end()) files.push_back(path);
  std::string text;
  if (!read(path, text)) {
    errors.push_back({pf.line, pf.col, "cannot read tracker file '" + path + "'", m.file});
    return;
  }
  io::TrkParse song = io::parse_trk(text);
  for (Diag d : song.errors) {
    d.file = path;
    errors.push_back(std::move(d));
  }
  if (!song.ok()) return;
  for (Diag d : song.warnings) {
    d.file = path;
    warnings.push_back(std::move(d));
  }
  songs[m.name] = {pf.value.str, std::move(song)};
  set_text(m, pf, std::move(text));
}

}  // namespace

void embed_tracker_files(dsl::PatchAst& ast, const std::string& patch_dir,
                         const FileReader& read, std::vector<std::string>& files,
                         Diags& errors, Diags& warnings) {
  Songs songs;
  for (auto& m : ast.modules) {
    if (m.type != "tracker") continue;
    auto pf = std::find_if(m.params.begin(), m.params.end(),
                           [](const dsl::ParamDecl& p) { return p.name == "file"; });
    if (pf == m.params.end() || pf->value.str.empty()) continue;
    const dsl::ParamDecl file = *pf;  // set_text may grow params
    embed(songs, m, file, patch_dir, read, files, errors, warnings);
  }
  if (!songs.empty()) number_cables(ast, songs, errors);
}

}  // namespace ms::graph

// The tracker's file loader: a non-RT build pass after subpatch expansion.
// See docs/superpowers/specs/2026-10-21-tracker-design.md §5.
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string_view>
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

// The track number of a per-track output (`cva6` -> 6, `cvd12` -> 12), or 0
// for the rest; names past the bank are not ports and compile reports them.
int track_of(const std::string& port) {
  constexpr std::string_view kCols[] = {"voct", "gate", "vel", "cva", "cvb", "cvd", "cve", "cvf", "cvg", "cvh", "slide"};
  const size_t d = std::min(port.find_first_of("123456789"), port.size());
  const std::string num = port.substr(d);
  const int n = std::atoi(num.c_str());
  const bool col = std::find(std::begin(kCols), std::end(kCols), port.substr(0, d)) != std::end(kCols);
  return col && n <= io::kTrkTracks && std::to_string(n) == num ? n : 0;
}

// A cable from a track the song never declares would read a silent 0.
void check_tracks(const dsl::PatchAst& ast, const dsl::ModuleDecl& m, int tracks,
                  const std::string& path, Diags& errors) {
  const std::string prefix = m.name + ".";
  for (const auto& c : ast.cables) {
    // The lexer keeps `song.cva6` as one name until compile splits it.
    const std::string& e = c.src.module;
    if (c.src.is_literal || e.compare(0, prefix.size(), prefix) != 0) continue;
    const int t = track_of(e.substr(prefix.size()));
    if (t <= tracks) continue;
    errors.push_back({c.src.line, c.src.col,
                      "'" + e + "' reads track " + std::to_string(t) + ", but '" + path +
                          "' declares " + std::to_string(tracks),
                      c.file});
  }
}

void embed(const dsl::PatchAst& ast, dsl::ModuleDecl& m, const dsl::ParamDecl& pf,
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
  check_tracks(ast, m, song.song.tracks, pf.value.str, errors);
  set_text(m, pf, std::move(text));
}

}  // namespace

void embed_tracker_files(dsl::PatchAst& ast, const std::string& patch_dir,
                         const FileReader& read, std::vector<std::string>& files,
                         Diags& errors, Diags& warnings) {
  for (auto& m : ast.modules) {
    if (m.type != "tracker") continue;
    auto pf = std::find_if(m.params.begin(), m.params.end(),
                           [](const dsl::ParamDecl& p) { return p.name == "file"; });
    if (pf == m.params.end() || pf->value.str.empty()) continue;
    const dsl::ParamDecl file = *pf;  // set_text may grow params
    embed(ast, m, file, patch_dir, read, files, errors, warnings);
  }
}

}  // namespace ms::graph

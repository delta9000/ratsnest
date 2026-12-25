#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "dsl/ast.h"
#include "dsl/diag.h"
#include "graph/graph.h"

namespace ms::graph {

using FileReader = std::function<bool(const std::string& path, std::string& out)>;

bool read_text_file(const std::string& path, std::string& out);

// The path a `file:` config names: beside the file it was typed in, which for
// a param's value is the caller's. A param's path that is only beside the
// file declaring the config (`decl_dir`), where all of them once started, is
// still found there.
std::string resolve_path(const dsl::Value& v, const std::string& decl_dir);

// The directory of the file that declares `m`; `patch_dir` for the patch's own.
std::string decl_dir(const dsl::ModuleDecl& m, const std::string& patch_dir);

// Each sub instance's full name and its declared output names, so a tool
// (render --tap) can ask what an instance exposes after it is flattened.
using SubOutputs = std::vector<std::pair<std::string, std::vector<std::string>>>;

// Every cable as its author wrote it, inside subs too: params are resolved,
// names are full (`b.kick -> b.bus.in1`), and `scope` is the instance whose
// body holds it ("" for the patch). Expansion replaces the ports these name
// by what is behind them, so render --tap looks them up here.
struct WrittenCable {
  std::string scope;
  dsl::CableDecl cable;
};

struct SubExpansion {
  std::vector<std::string> files;
  SubOutputs outputs;
  bool is_sub = false;  // the file itself declares outputs
  std::vector<WrittenCable> cables;
};

SubExpansion expand_subs(dsl::PatchAst& ast, const std::string& patch_dir,
                         const FileReader& read, Diags& errors);

// Reads each `tracker`'s `file:` (see resolve_path), reports .trk errors and
// warnings as file:line:col, and embeds the song as config `text`. Cables
// written by track name (`song.kick.gate`) become the numbered port
// (`song.gate1`). Every path named is appended to `files`,
// readable or not, so the watcher hot-reloads .trk edits. See graph/trackfile.cpp.
void embed_tracker_files(dsl::PatchAst& ast, const std::string& patch_dir,
                         const FileReader& read, std::vector<std::string>& files,
                         Diags& errors, Diags& warnings);

// Mistakes that compile, in the patch's own statements (not its subs'): a
// module nothing reads, an effect nothing feeds, a player with no file, a
// cable written twice, notes in the wrong unit. See graph/lint.cpp.
void warn_written(const dsl::PatchAst& ast, const SubOutputs& subs, Diags& warnings);

// Patch text to graph: parse, expand subpatches against the patch file's
// directory, compile. `ast` keeps the expanded patch for a second compile;
// `files` lists the subpatch and tracker files it names, whether or not they
// could be read. Errors are in compiled.errors; `warnings` are the trackers',
// cables an input at its maximum would clamp away, and warn_written's.
// `seed` 1..kMaxSeed moves every random stream in the patch on together, for
// another take of the same piece; 0 plays the seeds as written.
constexpr int kMaxSeed = 9999;
struct PatchBuild {
  dsl::PatchAst ast;
  std::vector<std::string> files;
  SubOutputs sub_outputs;
  int seed = 0;         // as given to build_patch
  bool is_sub = false;  // the patch declares outputs, so `out` may be unused
  std::vector<WrittenCable> cables;
  Diags warnings;
  CompileResult compiled;
};
PatchBuild build_patch(std::string_view src, const std::string& patch_path, double rate,
                       bool instances = true, int seed = 0);

}  // namespace ms::graph

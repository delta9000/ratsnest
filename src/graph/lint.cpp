// Warnings about a patch that compiles but cannot be what was meant. Each
// must stay silent on every shipped patch: tests/test_diagnostics.cpp.
#include <algorithm>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "dsp/module.h"
#include "graph/subs.h"
#include "graph/tap.h"
#include "graph/voices.h"

namespace ms::graph {
namespace {

using dsl::ModuleDecl;

const dsl::ParamDecl* param(const ModuleDecl& m, std::string_view name) {
  const auto it = std::find_if(m.params.begin(), m.params.end(), [&](const auto& p) { return p.name == name; });
  return it == m.params.end() ? nullptr : &*it;
}

// Silent until told what to play.
const std::unordered_set<std::string> kPlayers{"sampler", "tracker", "plugin"};

// The unit every entry of `v` was written in; None when they differ or have none.
Unit array_unit(const dsl::Value& v) {
  const auto mixed = [&](const auto& i) { return i.unit != v.items[0].unit; };
  return v.items.empty() || std::any_of(v.items.begin(), v.items.end(), mixed) ? Unit::None : v.items[0].unit;
}

class Lint {
 public:
  Lint(const dsl::PatchAst& ast, Diags& warnings) : ast_(ast), warnings_(warnings) {
    for (const auto& m : ast.modules) decls_.emplace(m.name, &m);
    for (const auto& c : ast.cables) {
      note(c.src, read_);
      note(c.dst, fed_);
    }
    for (const auto& m : ast.modules)
      if (const auto* p = m.type == "voice" ? param(m, "notes") : nullptr) read_.insert(p->value.str);
  }

  void run(const SubOutputs& subs) {
    std::unordered_set<std::string> audio;  // what it is a mistake to leave unread
    for (const auto& [name, outputs] : subs)
      if (!outputs.empty()) audio.insert(name);
    for (const auto& m : ast_.modules) {
      const dsp::ModuleInfo* info = dsp::find_module(m.type);
      if (info) check_module(m, *info);
      // A spare clock or lfo is a leftover; lost audio is a missing cable.
      if (info && !info->outputs.empty() && m.type != "out" && !control_type(m.type)) audio.insert(m.name);
      if (audio.count(m.name) > read_.count(m.name))
        warn(m, "nothing reads '" + m.name + "': cable it on, or delete it");
    }
    std::set<std::pair<std::string, std::string>> seen;
    for (const auto& c : ast_.cables) {
      if (c.src.is_literal) continue;
      if (!seen.emplace(c.src.module, c.dst.module).second)
        warn(c, "'" + c.src.module + " -> " + c.dst.module + "' is written twice, and cables sum: set one cable's gain instead");
      check_notes(c);
    }
  }

 private:
  // `at`: whatever has a line and column.
  template <class At>
  void warn(const At& at, std::string msg) { add_once(warnings_, {at.line, at.col, std::move(msg), {}}); }

  // Marks the module at `e`, and every group it is under (`k.o.out` reads `k`).
  static void note(const dsl::Endpoint& e, std::unordered_set<std::string>& used) {
    std::string name = e.module;
    while (used.insert(name).second && name.find('.') != std::string::npos) name.resize(name.rfind('.'));
  }

  void check_module(const ModuleDecl& m, const dsp::ModuleInfo& info) {
    const bool player = kPlayers.count(m.type) > 0;
    if (player && !param(m, "file") && !param(m, "text")) return warn(m, "'" + m.name + "' has no 'file:', so it is silent");
    // One with settings may make its own sound, or hold a value.
    const bool effect = std::max(info.input_index("in"), info.input_index("in_l")) >= 0;
    if (effect && !player && m.params.empty() && !fed_.count(m.name)) warn(m, "nothing is cabled into '" + m.name + "'");
  }

  // The module `chain` names and the port on it; no info for a sub's.
  std::pair<const ModuleDecl*, const dsp::ModuleInfo*> module_at(const std::string& chain, std::string& port) const {
    SplitEndpoint s = split_endpoint([&](const std::string& n) { return decls_.count(n) > 0; }, chain);
    if (!s.ok) return {};
    port = std::move(s.port);
    const ModuleDecl* m = decls_.at(s.module);
    return {m, dsp::find_module(m->type)};
  }

  // `steps: [C4, E4]` is in Hz; read by a v_oct input it is hundreds of octaves.
  void check_notes(const dsl::CableDecl& c) {
    std::string out, in;
    const auto [from, source] = module_at(c.src.module, out);
    const auto [to, dest] = module_at(c.dst.module, in);
    // The first output, named or not, is the one the array plays on.
    if (!source || !dest || source->output_index(out) > 0 || dest->input_index(in) < 0) return;
    const Unit want = dest->inputs[static_cast<size_t>(dest->input_index(in))].unit;
    for (const auto& p : from->params)
      if ((p.name == "steps" || p.name == "values") && !unit_fits(array_unit(p.value), want))
        warn(p, "'" + p.name + "' holds " + unit_name(array_unit(p.value)) + ", but '" + c.dst.module + "' expects " + unit_name(want));
  }

  const dsl::PatchAst& ast_;
  Diags& warnings_;
  std::unordered_map<std::string, const ModuleDecl*> decls_;
  std::unordered_set<std::string> read_, fed_;  // modules a cable leaves, and enters
};

}  // namespace

void warn_written(const dsl::PatchAst& ast, const SubOutputs& subs, Diags& warnings) {
  Lint(ast, warnings).run(subs);
}

}  // namespace ms::graph

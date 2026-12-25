#include "graph/graph.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "dsl/lexer.h"
#include "dsl/suggest.h"
#include "graph/voices.h"

namespace ms::graph {
namespace {

template <class Items>
std::vector<std::string> names_of(const Items& items) {
  std::vector<std::string> v;
  for (const auto& it : items) v.emplace_back(it.name);
  return v;
}

// Why `port` is not one of `wanted`: it is short for one, it names the other
// direction, or it is close to a real name.
std::string port_hint(const std::string& port, const std::vector<std::string>& wanted,
                      const std::vector<std::string>& other, const char* other_kind) {
  const auto has = [&](const std::string& p) { return std::find(wanted.begin(), wanted.end(), p) != wanted.end(); };
  if (has(port + "16") && std::string_view(other_kind) == "an input")
    return " (each voice has its own: '" + port + "1' is the first; bare '" + port +
           "' is read only by the members of a voice group whose notes: names this module)";
  for (const std::string& full : {"out_" + port, "in_" + port, port + "eft", port + "ight"})  // `l` is out's `left`
    if (has(full)) return " (did you mean '" + full + "'?)";
  if (std::find(other.begin(), other.end(), port) != other.end())
    return " ('" + port + "' is " + other_kind + "; cables run source -> destination)";
  return dsl::did_you_mean(port, wanted);
}

// What people call a module that has another name here.
struct Alias { std::string_view said, meant; };
constexpr Alias kAliases[] = {
    {"osc", "vco"},      {"oscillator", "vco"}, {"filter", "svf"},     {"vcf", "svf"},
    {"lpf", "svf"},      {"env", "adsr"},       {"envelope", "adsr"},  {"amp", "vca"},
    {"gain", "vca"},     {"verb", "reverb"},    {"seq", "stepseq"},    {"sequencer", "stepseq"},
    {"sample", "sampler"}, {"distortion", "drive"}, {"bitcrush", "crush"}, {"pan", "stereo"},
    {"multiply", "math"}, {"add", "math"},      {"slew", "func"},      {"glide", "func"}};

std::string type_hint(const std::string& type) {
  const auto known = std::ranges::find(kAliases, type, &Alias::said);
  if (known != std::end(kAliases)) return " (did you mean '" + std::string(known->meant) + "'?)";
  std::vector<std::string> types = module_types();
  types.insert(types.end(), {"sub", "subdef", "param", "input", "output", "voice"});
  return dsl::did_you_mean(type, types, " (run 'ratsnest describe' for the list)");
}

// `a4` lexes as a name: notes are the uppercase spelling.
std::string note_hint(std::string word) {
  double hz = 0.0;
  word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
  return dsl::note_num(word, hz) ? " (note names are uppercase: " + word + ")" : "";
}

dsp::ConfigValue to_config_value(const dsl::Value& v) {
  dsp::ConfigValue cv;
  switch (v.kind) {
    case dsl::Value::Kind::Num:   cv.is_num = true; cv.num = v.num; break;
    case dsl::Value::Kind::Ident:
    case dsl::Value::Kind::Str:   cv.str = v.str; break;
    case dsl::Value::Kind::Array:
      for (const auto& item : v.items) {
        if (item.kind == dsl::Value::Kind::Num) cv.arr.push_back(item.num);
        else cv.strs.push_back(item.str);  // Ident or Str
      }
      break;
  }
  return cv;
}

// An enum config (one name, or an array of names for ConfigKind::Enums).
// A number never matches: its str is empty, and no enum value is.
std::string enum_error(const dsp::ConfigInfo& ci, const dsl::Value& v) {
  std::vector<std::string> vals;
  for (const char* const* e = ci.enum_vals; *e; ++e) vals.emplace_back(*e);
  auto valid = [&](const dsl::Value& item) {
    return std::find(vals.begin(), vals.end(), item.str) != vals.end();
  };
  const bool array = ci.kind == dsp::ConfigKind::Enums;
  if (array ? (v.kind == dsl::Value::Kind::Array && std::all_of(v.items.begin(), v.items.end(), valid))
            : valid(v)) return {};
  return std::string(array ? "expects an array of: " : "expects one of: ") + dsl::join(vals) +
         dsl::did_you_mean(v.str, vals);
}

// `freq: 2s` would otherwise run at 2 Hz: hz, s and bpm only mark a number.
std::string unit_error(const std::string& input, Unit got, Unit want) {
  return "input '" + input + "' expects " + unit_name(want) + " or a bare number, not " +
         unit_name(got);
}

// Whether `v`, written in `got`, may set an input in `want`. A time on a
// frequency input is its period: `freq: 53s` is 1/53 Hz.
bool to_unit(double& v, Unit got, Unit want) {
  if (got == Unit::Time && want == Unit::Freq && v > 0.0) return v = 1.0 / v, true;
  return unit_fits(got, want);
}

bool finite_num(const dsl::Value& v) {
  return v.kind == dsl::Value::Kind::Num && std::isfinite(v.num);
}

std::string config_error(const dsp::ConfigInfo& ci, const dsl::Value& v) {
  using K = dsl::Value::Kind;
  using C = dsp::ConfigKind;
  if (ci.enum_vals) return enum_error(ci, v);
  auto text = [](const dsl::Value& x) { return x.kind == K::Str || x.kind == K::Ident; };
  if (ci.kind == C::Text) return text(v) ? "" : "expects text";
  if (ci.kind == C::Texts)
    return v.kind == K::Array && std::all_of(v.items.begin(), v.items.end(), text)
        ? "" : "expects an array of names";
  if (ci.kind == C::Numbers) {
    if (v.kind == K::Array && std::all_of(v.items.begin(), v.items.end(), finite_num)) return {};
    const auto bad = std::find_if_not(v.items.begin(), v.items.end(), finite_num);
    return "expects an array of finite numbers like [0, 0.25, 1]" + (bad == v.items.end() ? "" : note_hint(bad->str));
  }
  return finite_num(v) ? "" : "expects a finite number";
}

// Find strongly connected components in source-to-sink order (Kosaraju).
// Use explicit stacks so a deeply connected user patch cannot exhaust the
// call stack. Only edges within a component may need a sample of delay.
using Edges = std::vector<std::vector<int>>;

std::vector<std::vector<int>> components(const Edges& outputs, const Edges& inputs) {
  std::vector<bool> seen(outputs.size());
  std::vector<int> finish;
  struct Cursor { int node; size_t next; };
  std::vector<Cursor> stack;
  for (size_t root = 0; root < outputs.size(); ++root) {
    if (seen[root]) continue;
    seen[root] = true;
    stack.push_back({static_cast<int>(root), 0});
    while (!stack.empty()) {
      auto& c = stack.back();
      const auto& edges = outputs[static_cast<size_t>(c.node)];
      if (c.next == edges.size()) {
        finish.push_back(c.node);
        stack.pop_back();
        continue;
      }
      const int next = edges[c.next++];
      if (!seen[static_cast<size_t>(next)]) {
        seen[static_cast<size_t>(next)] = true;
        stack.push_back({next, 0});
      }
    }
  }

  std::vector<std::vector<int>> groups;
  for (auto i = finish.rbegin(); i != finish.rend(); ++i) {
    if (!seen[static_cast<size_t>(*i)]) continue;
    auto& group = groups.emplace_back();
    group.push_back(*i);
    seen[static_cast<size_t>(*i)] = false;
    for (size_t j = 0; j < group.size(); ++j) {
      for (int src : inputs[static_cast<size_t>(group[j])]) {
        if (!seen[static_cast<size_t>(src)]) continue;
        seen[static_cast<size_t>(src)] = false;
        group.push_back(src);
      }
    }
    std::sort(group.begin(), group.end());
  }
  return groups;
}

// Keep the original declaration-order cycle break within each feedback
// group. A downstream branch must never run before its feedback source.
std::vector<int> topo_order(size_t n, const std::vector<Cable>& cables) {
  Edges outputs(n), inputs(n);
  std::vector<int> degree(n);
  for (const auto& c : cables) {
    if (c.src_mod == c.dst_mod) continue;
    outputs[static_cast<size_t>(c.src_mod)].push_back(c.dst_mod);
    inputs[static_cast<size_t>(c.dst_mod)].push_back(c.src_mod);
    ++degree[static_cast<size_t>(c.dst_mod)];
  }
  std::vector<int> order;
  for (const auto& group : components(outputs, inputs)) {
    std::priority_queue<int, std::vector<int>, std::greater<>> ready;
    // Every node of a nontrivial component starts with an internal
    // dependency. Force the earliest remaining declaration when stalled.
    for (int first : group) {
      if (degree[static_cast<size_t>(first)] < 0) continue;
      ready.push(first);
      while (!ready.empty()) {
        const int node = ready.top();
        ready.pop();
        order.push_back(node);
        degree[static_cast<size_t>(node)] = -1;
        for (int next : outputs[static_cast<size_t>(node)])
          if (--degree[static_cast<size_t>(next)] == 0) ready.push(next);
      }
    }
  }
  return order;
}

class Compiler {
 public:
  Compiler(CompileResult& r, double sample_rate) : r_(r), g_(std::make_unique<Graph>()) {
    g_->sample_rate = sample_rate;
  }

  void run(const dsl::PatchAst& ast, bool instances) {
    // --- Nodes: declared modules + implicit `out` ------------------------
    declared_.insert("out");
    for (const auto& m : ast.modules) declared_.insert(written_name(m.name));
    for (const auto& m : ast.modules) declare(m);
    add_node("out", dsp::find_module("out"));
    // --- Cables -----------------------------------------------------------
    std::vector<Cable> cables;
    for (const auto& c : ast.cables) connect(c, cables);
    if (!r_.errors.empty()) return;
    sort(cables);
    // --- Instantiate ------------------------------------------------------
    if (instances)
      for (auto& node : g_->nodes) {
        node.instance = node.info->create();
        node.instance->init(g_->sample_rate, node.config);
      }
    r_.graph = std::move(g_);
  }

 private:
  // Each mistake once: every voice compiles the same written line.
  void err(int line, int col, std::string msg, const std::string& file) {
    add_once(r_.errors, {line, col, std::move(msg), file});
  }

  Node& add_node(const std::string& name, const dsp::ModuleInfo* info) {
    Node n;
    n.name = name;
    n.info = info;
    n.input_base.reserve(info->inputs.size());
    for (const auto& in : info->inputs) n.input_base.push_back(in.def);
    index_of_[name] = static_cast<int>(g_->nodes.size());
    g_->nodes.push_back(std::move(n));
    return g_->nodes.back();
  }

  void declare(const dsl::ModuleDecl& m) {
    if (m.name == "out") return err(m.line, m.col, "'out' is a reserved built-in module name", m.file);
    const dsp::ModuleInfo* info = dsp::find_module(m.type);
    if (!info) {
      failed_.insert(m.name);  // its cables would only repeat this error
      return err(m.line, m.col, "unknown module type '" + m.type + "'" +
                 (declared_.count(m.type) ? " ('" + m.type + "' is a module; a cable is " + m.type + " -> " + written_name(m.name) + ")"
                                          : type_hint(m.type)), m.file);
    }
    // The parser rejects duplicates as written; this catches a declared name
    // colliding with one a subpatch stamps (`t.osc` beside `t = sub {..}`).
    if (index_of_.count(m.name))
      return err(m.line, m.col, "duplicate module name '" + written_name(m.name) + "' (also stamped by a subpatch)", m.file);
    Node& n = add_node(m.name, info);
    for (const auto& p : m.params) apply_param(n, m, p);
    if (info->validate) {
      std::string msg = info->validate(n.config);
      if (msg.empty()) return;
      // A message starts with the config it is about: point there if it is written.
      int line = m.line, col = m.col;
      for (const auto& p : m.params)
        if (const size_t at = msg.find(p.name); at < 2 && !std::isalnum(static_cast<unsigned char>(msg[at + p.name.size()])))
          line = p.line, col = p.col;
      err(line, col, std::move(msg), m.file);
    }
  }

  // Why a name cannot set input `m.p`: `freq: l` wants a cable from `l`.
  std::string name_hint(const dsl::ModuleDecl& m, const dsl::ParamDecl& p) const {
    constexpr const char* kNot[] = {"", ", not a name", ", not a quoted string", ", not an array"};  // by Kind
    if (!declared_.count(p.value.str)) return kNot[static_cast<int>(p.value.kind)] + note_hint(p.value.str);
    return " ('" + p.value.str + "' is a module; cable it: " + p.value.str + " -> " + written_name(m.name) + "." + p.name + ")";
  }

  // A declared param is either an input's base value or a config entry.
  void apply_param(Node& n, const dsl::ModuleDecl& m, const dsl::ParamDecl& p) {
    const dsp::ModuleInfo& info = *n.info;
    const int slot = info.input_index(p.name);
    if (slot >= 0) {
      if (!finite_num(p.value) || std::abs(p.value.num) > std::numeric_limits<float>::max())
        return err(p.line, p.col, "parameter '" + p.name + "' expects a finite float number" + name_hint(m, p), m.file);
      const Unit want = info.inputs[static_cast<size_t>(slot)].unit;
      double num = p.value.num;
      if (!to_unit(num, p.value.unit, want))
        return err(p.line, p.col, unit_error(p.name, p.value.unit, want), m.file);
      n.input_base[static_cast<size_t>(slot)] = static_cast<float>(num);
      return;
    }
    if (const dsp::ConfigInfo* ci = info.config(p.name)) {
      const std::string problem = config_error(*ci, p.value);
      if (!problem.empty()) return err(p.line, p.col, "parameter '" + p.name + "' " + problem, m.file);
      n.config.push_back({p.name, to_config_value(p.value)});
      return;
    }
    std::vector<std::string> all = names_of(info.inputs);
    for (const auto& c : names_of(info.configs)) all.push_back(c);
    err(p.line, p.col, dsl::no_such_param(m.type, p.name, all), m.file);
  }

  // Resolve a dotted chain to a node index + port via the shared split rule
  // (see graph/voices.h split_endpoint): longest declared name wins.
  struct Resolved { int node = -1; std::string port; };
  Resolved resolve(const std::string& chain) const {
    SplitEndpoint s =
        split_endpoint([&](const std::string& n) { return index_of_.count(n) > 0; }, chain);
    if (!s.ok) return {};
    return {index_of_.at(s.module), std::move(s.port)};
  }

  void connect(const dsl::CableDecl& c, std::vector<Cable>& cables) {
    if (!c.depth_ident.empty())
      return err(c.line, c.col, "unknown name '" + c.depth_ident +
                 "' for cable depth (" + (declared_.count(c.depth_ident) ? "a depth is fixed: to vary it, cable through a vca"
                                                                       : "params resolve only inside a subpatch") + ")", c.file);
    const Resolved rd = resolve(c.dst.module);
    if (rd.node < 0) return unknown_module(c.dst, c.file);
    Node& dn = g_->nodes[static_cast<size_t>(rd.node)];
    const std::string dport = rd.port.empty() ? "in" : rd.port;
    const int dslot = dn.info->input_index(dport);
    if (dslot < 0) {
      const auto inputs = names_of(dn.info->inputs);
      return err(c.dst.line, c.dst.col, "module '" + written_name(dn.name) + "' has no input '" + dport + "'" +
                 (rd.port.empty() ? ", which a bare '" + written_name(dn.name) + "' means; name one"
                                  : port_hint(dport, inputs, names_of(dn.info->outputs), "an output")) +
                 " (inputs: " + dsl::join(inputs) + ")", c.file);
    }
    const Unit want = dn.info->inputs[static_cast<size_t>(dslot)].unit;
    if (!unit_fits(c.depth_unit, want))
      return err(c.line, c.col, "cable depth: " + unit_error(dport, c.depth_unit, want), c.file);
    if (c.src.is_literal) {
      double num = c.src.literal;
      if (!to_unit(num, c.src.unit, want))
        return err(c.src.line, c.src.col, unit_error(dport, c.src.unit, want), c.src_file());
      dn.input_base[static_cast<size_t>(dslot)] += static_cast<float>(num * c.depth);
      return;
    }
    const Resolved rs = resolve(c.src.module);
    if (rs.node < 0) return unknown_module(c.src, c.src_file());
    const Node& sn = g_->nodes[static_cast<size_t>(rs.node)];
    if (sn.info->outputs.empty())
      return err(c.src.line, c.src.col, "module '" + written_name(sn.name) + "' has no outputs (a " + sn.info->type +
                 " only listens)", c.src_file());
    // A bare module name means its first output (spec §DSL; e.g. `seq -> ...`
    // reads stepseq's cv, not a port literally named "out").
    const std::string sport = rs.port.empty()
        ? sn.info->outputs[0].name
        : rs.port;
    const int sslot = sn.info->output_index(sport);
    if (sslot < 0) {
      const auto outputs = names_of(sn.info->outputs);
      return err(c.src.line, c.src.col, "module '" + written_name(sn.name) + "' has no output '" + sport + "'" +
                 port_hint(sport, outputs, names_of(sn.info->inputs), "an input") +
                 " (outputs: " + dsl::join(outputs) + ")", c.src_file());
    }
    cables.push_back({rs.node, sslot, rd.node, dslot, static_cast<float>(c.depth)});
  }

  // The names one level under `prefix` ("" or "k."): `k` holds `o`, `env`.
  std::vector<std::string> names_under(const std::string& prefix) const {
    std::vector<std::string> v;
    for (const auto& name : declared_)
      if (name.starts_with(prefix)) v.push_back(name.substr(prefix.size(), name.find('.', prefix.size()) - prefix.size()));
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
  }

  // An endpoint naming no node: quiet when its declaration already failed,
  // else the first part of it that nothing is called, and what is there.
  void unknown_module(const dsl::Endpoint& e, const std::string& file) {
    if (split_endpoint([&](const std::string& n) { return failed_.count(n) > 0; }, e.module).ok)
      return;
    const std::string chain = written_name(e.module) + ".";
    std::string prefix, part;  // the leading parts that exist, and the next
    std::vector<std::string> names;
    do {
      prefix += part;
      names = names_under(prefix);
      part = chain.substr(prefix.size(), chain.find('.', prefix.size()) + 1 - prefix.size());
    } while (std::ranges::count(names, part.substr(0, part.size() - 1)) > 0);
    if (part.empty())
      return err(e.line, e.col, "'" + written_name(e.module) + "' is not a module but a group: name a member (" + prefix +
                 dsl::join(names) + ")", file);
    part.pop_back();
    std::string hint = dsl::did_you_mean(part, names, note_hint(part), prefix);
    if (names.empty()) hint = " (a port is one name)";
    else if (!prefix.empty()) hint += " ('" + prefix.substr(0, prefix.size() - 1) + "' holds: " + dsl::join(names) + ")";
    err(e.line, e.col, "unknown module '" + prefix + part + "'" + hint, file);
  }

  // Reorder nodes into processing order and bucket cables by destination.
  void sort(const std::vector<Cable>& cables) {
    const size_t n = g_->nodes.size();
    const std::vector<int> order = topo_order(n, cables);
    std::vector<int> new_index(n);
    for (size_t pos = 0; pos < n; ++pos) new_index[static_cast<size_t>(order[pos])] = static_cast<int>(pos);
    std::vector<Node> sorted;
    sorted.reserve(n);
    for (int old : order) sorted.push_back(std::move(g_->nodes[static_cast<size_t>(old)]));
    g_->nodes = std::move(sorted);
    g_->in_cables.assign(n, {});
    for (auto c : cables) {
      c.src_mod = new_index[static_cast<size_t>(c.src_mod)];
      c.dst_mod = new_index[static_cast<size_t>(c.dst_mod)];
      g_->in_cables[static_cast<size_t>(c.dst_mod)].push_back(c);
    }
    for (size_t i = 0; i < n; ++i)
      if (g_->nodes[i].name == "out") g_->out_node = static_cast<int>(i);
  }

  CompileResult& r_;
  std::unique_ptr<Graph> g_;
  std::unordered_map<std::string, int> index_of_;
  std::unordered_set<std::string> failed_;  // declared with an unknown type
  std::unordered_set<std::string> declared_;  // every name as written, no voice stamps
};

}  // namespace

size_t channel_count(const Graph& g) {
  const auto n = static_cast<size_t>(g.out_node);
  size_t count = 2;
  for (const Cable& c : g.in_cables[n])
    count = std::max(count, std::max(static_cast<size_t>(c.dst_in) + 1, dsp::kFirstChannel) - dsp::kFirstChannel);
  for (size_t c = count; c < dsp::kMaxChannels; ++c)
    if (g.nodes[n].input_base[dsp::kFirstChannel + c] != 0.0f) count = c + 1;
  return count;
}

std::vector<std::string> module_types() {
  std::vector<std::string> v;
  for (const auto* m : dsp::all_modules()) v.emplace_back(m->type);
  return v;
}

CompileResult compile(const dsl::PatchAst& ast_in, double sample_rate, bool instances) {
  CompileResult r;
  // Voice groups expand first (spec §3); everything downstream is ordinary.
  dsl::PatchAst ast = ast_in;
  expand_voices(ast, r.errors);
  if (!r.errors.empty()) return r;
  Compiler(r, sample_rate).run(ast, instances);
  return r;
}

}  // namespace ms::graph

#include "graph/tap.h"
#include <algorithm>
#include <charconv>
#include <iterator>

namespace ms::graph {
namespace {

// Capture node names: `__tap<i>_l`, and `__tap<i>_r` for a stereo tap.
std::string node(size_t i, size_t channel) { return "__tap" + std::to_string(i) + "_" + "lr"[channel]; }

// One capture channel: the endpoints it sums, each with its gain.
struct Feed { std::string source; double gain; };
using Channel = std::vector<Feed>;

// The patch lexer has no exponents, and printf would follow the locale.
std::string number(double v) {
  char buf[400];
  return {buf, std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed).ptr};
}

// Patch lines for one capture channel: a unity vca reading its sources.
std::string capture(const std::string& name, const Channel& ch) {
  std::string s = "\n" + name + " = vca {}\n";
  for (const Feed& f : ch) s += f.source + " -> " + name + ".in : " + number(f.gain) + "\n";
  return s;
}

// Whether `chain` is `node` or one of its ports.
bool names(const std::string& chain, const std::string& node) {
  return chain == node || chain.starts_with(node + ".");
}

// Appends what drives `chain` to `ch`, following sub ports at any depth to
// the modules behind them, gains multiplied. Nothing when `chain` is unknown.
void resolve(const PatchBuild& b, std::string chain, double gain, Channel& ch) {
  for (const auto& [inst, outs] : b.sub_outputs)
    if (inst == chain && !outs.empty()) { chain += "." + outs[0]; break; }
  if (std::any_of(b.ast.modules.begin(), b.ast.modules.end(),
                  [&](const dsl::ModuleDecl& m) { return m.type != "voice" && names(chain, m.name); }))
    return ch.push_back({chain, gain});
  for (const auto& [scope, c] : b.cables) {
    if (c.dst.module != chain && c.dst.module != chain + ".in") continue;
    if (c.src.is_literal) ch.push_back({"1", gain * c.depth * c.src.literal});
    else resolve(b, c.src.module, gain * c.depth, ch);
  }
}

// The patch's own cables from node or port `from` to `to`, an empty one being
// any: one channel, or two when any of them lands on a port with a side
// (`left`, `in_r`). A sub's inner cables neither reach nor leave the sub.
std::vector<Channel> cables(const PatchBuild& b, const std::string& from, const std::string& to) {
  std::vector<Channel> ch(2);
  bool sided = false;
  for (const auto& [scope, c] : b.cables) {
    const auto at = [&](const dsl::Endpoint& e, const std::string& node) {
      return node.empty() || (names(e.module, node) && !names(scope, node));
    };
    if (c.src.is_literal || !at(c.src, from) || !at(c.dst, to)) continue;
    const std::string port = c.dst.module.substr(c.dst.module.rfind('.') + 1);
    const auto on = [&](const char* word, const char* end) { return port == word || port == end + 1 || port.ends_with(end); };
    const bool l = on("left", "_l"), r = on("right", "_r");
    if (!r) resolve(b, c.src.module, c.depth, ch[0]);
    if (!l) resolve(b, c.src.module, c.depth, ch[1]);
    sided |= l != r;
  }
  if (ch[0].empty() && ch[1].empty()) return {};
  if (!sided) ch.pop_back();
  return ch;
}

// Modules whose every output is a control: pitches, gates, knobs, envelopes.
// One that passes its input on (`vca`, `sh`, `switch`) may carry either.
constexpr std::string_view kControls[] = {
    "adsr", "alloc", "bern", "chord", "clock", "div", "euclid", "follow", "func", "lfo", "logic",
    "midi", "phrase", "quant", "random", "scene", "stepseq", "tempo", "tracker", "transport", "turing"};

// Whether every cable into the tap's capture nodes comes from one of those.
bool is_control(const Graph& g, const Tap& tap) {
  const auto control = [&](const Cable& c) {
    return control_type(g.nodes[static_cast<size_t>(c.src_mod)].info->type);
  };
  return std::ranges::all_of(tap.nodes, [&](int n) { return std::ranges::all_of(g.in_cables[static_cast<size_t>(n)], control); });
}

// A capture node's index; add_taps built it, so it is there.
int index_of(const Graph& g, const std::string& name) {
  const auto it = std::find_if(g.nodes.begin(), g.nodes.end(),
                               [&](const Node& n) { return n.name == name; });
  return static_cast<int>(it - g.nodes.begin());
}

// What to capture for `endpoint`: the cables of a `node -> node`, else its `l`/`r` (else `out_l`/`out_r`) pair
// when the outputs it exposes in the patch as built have one (a sub
// instance's declared outputs, or a module's), else the endpoint itself.
std::vector<Channel> channels(const PatchBuild& b, const std::string& endpoint) {
  if (const size_t arrow = endpoint.find("->"); arrow != std::string::npos)
    return cables(b, endpoint.substr(0, arrow), endpoint.substr(arrow + 2));
  // An endpoint that leads nowhere stays as written, for the build to refuse.
  const auto port = [&](const std::string& chain) {
    Channel ch;
    resolve(b, chain, 1.0, ch);
    if (ch.empty()) ch.push_back({chain, 1.0});
    return ch;
  };
  std::vector<std::string> ports;
  for (const auto& [inst, outs] : b.sub_outputs)
    if (inst == endpoint) ports = outs;
  for (const Node& n : b.compiled.graph->nodes)
    if (n.name == endpoint || n.name == endpoint + "#0")  // or a voice member
      for (const auto& o : n.info->outputs) ports.emplace_back(o.name);
  const auto has = [&](const std::string& p) { return std::find(ports.begin(), ports.end(), p) != ports.end(); };
  for (const std::string side : {"", "out_"})
    if (has(side + "l") && has(side + "r")) return {port(endpoint + "." + side + "l"), port(endpoint + "." + side + "r")};
  return {port(endpoint)};
}

size_t lines(const std::string& s) { return static_cast<size_t>(std::count(s.begin(), s.end(), '\n')); }

}  // namespace

bool control_type(std::string_view type) { return std::ranges::count(kControls, type) > 0; }

// Without '=', find returns npos and npos + 1 wraps to 0: the endpoint is
// the whole argument, as is the name.
Tap parse_tap(std::string_view arg) {
  const size_t eq = arg.find('=');
  std::string endpoint(arg.substr(eq + 1));
  if (endpoint.find("->") != std::string::npos) std::erase(endpoint, ' ');
  return {std::string(arg.substr(0, eq)), std::move(endpoint), false, false, {}};
}

std::string check_taps(const std::vector<Tap>& taps) {
  for (size_t i = 0; i < taps.size(); ++i) {
    const std::string& n = taps[i].name;
    if (n.empty()) return "--tap needs a name: --tap NAME[=node[.port]]";
    if (n.find_first_of("/\\") != std::string::npos || n.find("..") != std::string::npos)
      return "--tap name '" + n + "' may not contain '/', '\\' or '..' (it names a file beside the take)";
    if (taps[i].endpoint.empty()) return "--tap " + n + "= needs an endpoint after '='";
    if (std::any_of(taps.begin(), taps.begin() + static_cast<long>(i), [&](const Tap& t) { return t.name == n; }))
      return "--tap name '" + n + "' is given twice; each tap writes its own file";
  }
  return "";
}

std::string add_taps(PatchBuild& b, std::string src, const std::string& patch_path,
                     double rate, std::vector<Tap>& taps) {
  if (taps.empty()) return "";
  std::vector<size_t> first_line;  // each tap's first capture line, 1-based
  for (size_t i = 0; i < taps.size(); ++i) {
    const std::vector<Channel> ch = channels(b, taps[i].endpoint);
    if (ch.empty()) return "--tap " + taps[i].name + "=" + taps[i].endpoint + ": no cable in the patch runs there";
    taps[i].stereo = ch.size() == 2;
    first_line.push_back(lines(src) + 2);
    for (size_t c = 0; c < ch.size(); ++c) src += capture(node(i, c), ch[c]);
  }
  PatchBuild tapped = build_patch(src, patch_path, rate, /*instances=*/true, b.seed);
  if (!tapped.compiled.ok()) {
    // The patch built alone, so the error is in the last tap starting at or
    // before its line (the first tap also owns any line before it).
    const ms::Diag& d = tapped.compiled.errors[0];
    first_line[0] = 0;
    const auto line = static_cast<size_t>(std::max(d.line, 0));
    const auto i = static_cast<size_t>(std::upper_bound(first_line.begin(), first_line.end(), line) -
                                       first_line.begin() - 1);
    return "--tap " + taps[i].name + "=" + taps[i].endpoint + ": " + d.msg;
  }
  b = std::move(tapped);
  for (size_t i = 0; i < taps.size(); ++i) {
    taps[i].nodes.clear();
    for (size_t c = 0; c < 1u + taps[i].stereo; ++c) taps[i].nodes.push_back(index_of(*b.compiled.graph, node(i, c)));
    taps[i].control |= is_control(*b.compiled.graph, taps[i]);
  }
  return "";
}

}  // namespace ms::graph

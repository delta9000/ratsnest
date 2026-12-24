#include "engine/runaway.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace ms::engine {
namespace {

// The node's source with the largest output, if that is hot itself; -1 if none.
int hottest_source(const Engine& e, int node) {
  int best = -1;
  float level = Runaway::kLimit / 10.0f;
  for (const graph::Cable& c : e.graph().in_cables[static_cast<size_t>(node)]) {
    const float v = std::abs(e.output_value(static_cast<size_t>(c.src_mod), static_cast<size_t>(c.src_out)));
    if (v > level) level = v, best = c.src_mod;
  }
  return best;
}

// Walks upstream from `out` along the hottest signal, to a node already seen
// (a loop, spelled in signal order) or one with no hot input (its origin).
std::string trace(const Engine& e) {
  const auto name = [&](int n) { return e.graph().nodes[static_cast<size_t>(n)].name; };
  std::vector<int> path{e.graph().out_node};
  for (int n; (n = hottest_source(e, path.back())) >= 0; path.push_back(n)) {
    const auto seen = std::find(path.begin(), path.end(), n);
    if (seen == path.end()) continue;
    std::string loop = name(n);
    for (auto it = path.end(); it != seen;) loop += " -> " + name(*--it);
    return "; the loop " + loop + " has gain above 1 and nothing to limit it";
  }
  return path.size() > 1 ? "; it starts at '" + name(path.back()) + "'" : "";
}

}  // namespace

// A sample at a time, so the outputs traced are those that passed the limit:
// a loop overflows, and is zeroed by the engine's guard, soon after.
void Runaway::process(Engine& e, float* const* out, size_t channels, size_t frames) {
  std::array<float*, dsp::kMaxChannels> at{};
  for (size_t i = 0; i < frames; ++i, ++done_) {
    for (size_t c = 0; c < channels; ++c) at[c] = out[c] + i;
    e.process(at.data(), channels, 1);
    if (!message_.empty() || std::all_of(at.data(), at.data() + channels, [](const float* v) { return std::abs(*v) < kLimit; })) continue;
    char when[64];
    std::snprintf(when, sizeof when, "the mix runs away: past +40 dBFS at %.3f s",
                  static_cast<double>(done_) / e.sample_rate());
    message_ = when + trace(e);
  }
}

}  // namespace ms::engine

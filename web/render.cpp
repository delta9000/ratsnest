#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "engine/engine.h"
#include "graph/subs.h"
#include "io/wav.h"

// Each worker owns one compilation. Expose diagnostics separately so a
// message containing a colon or newline never changes its location.
static ms::Diags diagnostics;

extern "C" const char* diagnostic(unsigned index, int field) {
  if (index >= diagnostics.size()) return "";
  const auto& d = diagnostics[index];
  static std::string number;
  if (field == 0) return d.msg.c_str();
  if (field == 1) return d.file.empty() ? "score.patch" : d.file.c_str();
  number = std::to_string(field == 2 ? d.line : d.col);
  return number.c_str();
}

extern "C" const char* render(int seconds) {
  diagnostics.clear();
  constexpr int rate = 48000;
  if (seconds < 0 || seconds > 90) return "Choose a duration from 1 to 90 seconds.";
  std::ifstream file("score.patch");
  if (!file) return "Cannot read score.patch";
  std::string source(std::istreambuf_iterator<char>{file}, {});
  auto build = ms::graph::build_patch(source, "score.patch", rate);
  if (!build.compiled.ok()) {
    diagnostics = std::move(build.compiled.errors);
    return diagnostics.front().msg.c_str();
  }
  const auto& graph = *build.compiled.graph;
  if (graph.out_node < 0 || graph.in_cables[static_cast<size_t>(graph.out_node)].empty())
    return "Connect a signal to out.in.";
  if (seconds == 0) return "";  // Lint only, without rendering audio.
  ms::engine::Engine synth(std::move(build.compiled.graph));
  const size_t frames = static_cast<size_t>(seconds) * rate;
  std::vector<float> audio(frames * 2);
  std::array<float, 1024> left, right;
  for (size_t offset = 0; offset < frames; offset += left.size()) {
    const auto count = std::min(left.size(), frames - offset);
    synth.process(left.data(), right.data(), count);
    for (size_t i = 0; i < count; ++i) {
      audio[2 * (offset + i)] = left[i];
      audio[2 * (offset + i) + 1] = right[i];
    }
  }
  return ms::io::write_wav_f32("music.wav", audio.data(), frames, 2, rate)
             ? "" : "Could not write the WAV.";
}

// What render --stats measures: windows, brightness, and a mix that runs away.
#include <doctest/doctest.h>
#include <cmath>
#include <string>
#include <vector>
#include "engine/runaway.h"
#include "graph/subs.h"
#include "io/levels.h"

using namespace ms;

TEST_CASE("levels: brightness is a sine's own frequency, and 0 for silence") {
  for (const double hz : {55.0, 1000.0, 15000.0}) {
    io::Window w;
    for (int i = 0; i < 48000; ++i) w.add(0.3 * std::sin(2.0 * 3.14159265358979 * hz * i / 48000.0));
    CHECK(io::brightness(w.energy, w.diff, 48000.0) == doctest::Approx(hz).epsilon(0.01));
  }
  CHECK(io::brightness(0.0, 0.0, 48000.0) == 0.0);
}

TEST_CASE("levels: a window follows on from the one before") {
  io::Window a;
  a.add(0.5);
  CHECK(a.diff == 0.0);  // the first sample is no step
  a.add(0.25);
  io::Window b = a.next();
  b.add(1.0);
  CHECK(b.diff == 0.75 * 0.75);
  CHECK(b.start == 1.0);
  CHECK(b.min == 1.0);
  CHECK(a.mean() == 0.375);
}

namespace {
std::string runaway(const char* src) {
  auto b = graph::build_patch(src, "t.patch", 48000.0);
  REQUIRE(b.compiled.ok());
  engine::Engine e(std::move(b.compiled.graph));
  engine::Runaway watch;
  std::vector<float> l(4096), r(4096);
  for (int i = 0; i < 4; ++i) watch.process(e, l.data(), r.data(), l.size());
  return watch.message();
}
}  // namespace

TEST_CASE("runaway: names the loop, once, and leaves a hot mix alone") {
  const std::string loop = runaway("o = vco {}\nv = vca { gain: 1.05 }\nw = vca {}\no -> v.in\nv -> w.in\nw -> v.in\nw -> out.in\n");
  CHECK_MESSAGE(loop.find("past +40 dBFS at 0.00") != std::string::npos, loop);
  CHECK_MESSAGE(loop.find("the loop w -> v -> w has gain above 1") != std::string::npos, loop);
  CHECK(runaway("o = vco {}\nv = vca { gain: 8, response: exp }\nw = vca { gain: 8, response: exp }\n"
                "o -> v.in\nv -> w.in\nw -> out.in\n").find("starts at 'w'") != std::string::npos);
  CHECK(runaway("o = vco {}\nv = vca { gain: 8, response: exp }\no -> v.in\nv -> out.in\n").empty());
}

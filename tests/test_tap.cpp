// `render --tap`: capture nodes added to the patch text, read per sample.
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "engine/engine.h"
#include "graph/tap.h"

using namespace ms;

namespace {

// A feedback echo (a cycle the scheduler must break) into a stereo mixer.
const char* kPatch = R"(
osc = vco { freq: 110hz, wave: saw }
amp = vca { gain: 0.4 }
dly = delay { time: 3ms, feedback: 0.5, mix: 1 }
bus = mix { levels: [1, 1], pans: [-0.5, 0.5] }
osc -> amp.in : 0.5
amp -> dly.in
dly -> amp.in : 0.25
amp -> bus.in1
dly -> bus.in2
bus.out_l -> out.left
bus.out_r -> out.right)";

struct Run {
  std::vector<float> l, r;
  std::vector<std::vector<float>> taps;  // l, r per tap
};

Run render(std::vector<graph::Tap>& taps, size_t frames) {
  auto b = graph::build_patch(kPatch, "t.patch", 48000.0);
  REQUIRE(b.compiled.ok());
  REQUIRE(graph::add_taps(b, kPatch, "t.patch", 48000.0, taps).empty());
  engine::Engine e(std::move(b.compiled.graph));
  Run run{std::vector<float>(frames), std::vector<float>(frames), {}};
  run.taps.assign(taps.size() * 2, std::vector<float>(frames));
  for (size_t f = 0; f < frames; ++f) {
    e.process(&run.l[f], &run.r[f], 1);
    for (size_t t = 0; t < taps.size(); ++t) {
      for (size_t c = 0; c < taps[t].nodes.size(); ++c)
        run.taps[2 * t + c][f] = e.output_value(static_cast<size_t>(taps[t].nodes[c]), 0);
    }
  }
  return run;
}

}  // namespace

TEST_CASE("tap: NAME or NAME=endpoint") {
  const graph::Tap a = graph::parse_tap("kick");
  CHECK(a.name == "kick");
  CHECK(a.endpoint == "kick");
  const graph::Tap b = graph::parse_tap("low=bass_s.l");
  CHECK(b.name == "low");
  CHECK(b.endpoint == "bass_s.l");
}

TEST_CASE("tap: captures endpoints exactly and leaves the mix bit-identical") {
  std::vector<graph::Tap> none;
  const Run plain = render(none, 4800);
  std::vector<graph::Tap> taps{graph::parse_tap("bus"), graph::parse_tap("echo=dly"),
                               graph::parse_tap("left=bus.out_l")};
  const Run tapped = render(taps, 4800);
  CHECK(tapped.l == plain.l);
  CHECK(tapped.r == plain.r);
  CHECK(taps[0].stereo);          // mix has out_l/out_r
  CHECK_FALSE(taps[1].stereo);    // delay's default output
  CHECK_FALSE(taps[2].stereo);    // an explicit port is mono
  // The bus feeds `out` directly at unity, so its tap is the mix itself.
  CHECK(tapped.taps[0] == plain.l);
  CHECK(tapped.taps[1] == plain.r);
  CHECK(tapped.taps[4] == plain.l);
  CHECK(taps[1].nodes.size() == 1);  // mono: one capture node
  bool echo = false;
  for (float v : tapped.taps[2]) echo = echo || v != 0.0f;
  CHECK(echo);
}

TEST_CASE("tap: an endpoint that does not resolve names the tap") {
  auto b = graph::build_patch(kPatch, "t.patch", 48000.0);
  REQUIRE(b.compiled.ok());
  std::vector<graph::Tap> taps{graph::parse_tap("e=dlay")};
  const std::string err = graph::add_taps(b, kPatch, "t.patch", 48000.0, taps);
  CHECK(err.find("--tap e=dlay: ") == 0);
  CHECK_MESSAGE(err.find("did you mean 'dly'") != std::string::npos, err);
  taps = {graph::parse_tap("p=bus.nope")};
  CHECK(graph::add_taps(b, kPatch, "t.patch", 48000.0, taps).find("--tap p=bus.nope") == 0);
}

// A pan pair driven by one source as a sub file with stereo outputs, and a
// sub wrapping it that exposes one output.
struct SubFiles {
  std::filesystem::path dir = std::filesystem::temp_directory_path() / "ratsnest-test-tap";
  SubFiles() {
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "st.sub") << "l = output {}\nr = output {}\nosc = vco { freq: 220hz }\n"
                                     "amp = vca { gain: 0.5 }\nosc -> l.in\nosc -> amp.in\namp -> r.in\n";
    std::ofstream(dir / "wrap.sub") << "main = output {}\ninner = sub { file: \"st.sub\" }\n"
                                       "inner.l -> main.in\n";
  }
};

TEST_CASE("tap: a sub's l/r outputs are stereo; one build, one node per channel") {
  const SubFiles files;
  const std::string patch = (files.dir / "t.patch").string();
  const char* src =
      "a = sub { file: \"st.sub\" }\nw = sub { file: \"wrap.sub\" }\n"
      "a.l -> out.left\na.r -> out.right\nw -> out.left : 0.1\n";
  auto b = graph::build_patch(src, patch, 48000.0);
  REQUIRE_MESSAGE(b.compiled.ok(), b.compiled.errors[0].msg);
  const size_t before = b.compiled.graph->nodes.size();
  std::vector<graph::Tap> taps{graph::parse_tap("a"), graph::parse_tap("w"),
                               graph::parse_tap("osc=a.osc")};
  const std::string err = graph::add_taps(b, src, patch, 48000.0, taps);
  REQUIRE_MESSAGE(err.empty(), err);
  CHECK(taps[0].stereo);
  CHECK_FALSE(taps[1].stereo);  // wraps a stereo sub, but exposes only main
  CHECK_FALSE(taps[2].stereo);
  CHECK(b.compiled.graph->nodes.size() == before + 4);  // 2 + 1 + 1
  CHECK(taps[1].nodes.size() == 1);
  engine::Engine e(std::move(b.compiled.graph));
  std::vector<float> l(256), r(256);
  for (size_t f = 0; f < l.size(); ++f) {
    e.process(&l[f], &r[f], 1);
    CHECK(e.output_value(static_cast<size_t>(taps[0].nodes[0]), 0) == r[f] * 2.0f);
    CHECK(e.output_value(static_cast<size_t>(taps[0].nodes[1]), 0) == r[f]);
  }
}

TEST_CASE("tap: a failing tap leaves the build as it was and is named") {
  auto b = graph::build_patch(kPatch, "t.patch", 48000.0);
  REQUIRE(b.compiled.ok());
  const size_t before = b.compiled.graph->nodes.size();
  std::vector<graph::Tap> taps{graph::parse_tap("ok=bus"), graph::parse_tap("bad=bus.nope"),
                               graph::parse_tap("fine=dly")};
  CHECK(graph::add_taps(b, kPatch, "t.patch", 48000.0, taps).find("--tap bad=bus.nope: ") == 0);
  REQUIRE(b.compiled.ok());
  CHECK(b.compiled.graph->nodes.size() == before);
}

TEST_CASE("tap: names must be distinct plain file-name parts") {
  using graph::parse_tap;
  CHECK(graph::check_taps({parse_tap("kick"), parse_tap("pad=pad_s.l")}).empty());
  CHECK(graph::check_taps({parse_tap("=kick")}).find("needs a name") != std::string::npos);
  CHECK(graph::check_taps({parse_tap("k=")}).find("needs an endpoint") != std::string::npos);
  for (const char* bad : {"a/b=kick", "..=kick", "x..y=kick", "a\\b=kick", "../up=kick"}) {
    CAPTURE(bad);
    CHECK(graph::check_taps({parse_tap(bad)}).find("may not contain") != std::string::npos);
  }
  const std::string dup = graph::check_taps({parse_tap("kick"), parse_tap("kick=bd")});
  CHECK(dup.find("'kick' is given twice") != std::string::npos);
}

TEST_CASE("tap: node -> node is the cables between them, after their gains") {
  std::vector<graph::Tap> taps{graph::parse_tap("in=osc -> amp"), graph::parse_tap("all= -> amp"),
                               graph::parse_tap("osc"), graph::parse_tap("dly"), graph::parse_tap("mix=bus->out")};
  const Run run = render(taps, 4800);
  CHECK_FALSE(taps[0].stereo);
  CHECK(taps[4].stereo);
  CHECK(run.taps[8] == run.l);
  CHECK(run.taps[9] == run.r);
  for (size_t i = 1; i < 4800; ++i) {
    REQUIRE(run.taps[0][i] == run.taps[4][i] * 0.5f);
    REQUIRE(run.taps[2][i] == doctest::Approx(run.taps[4][i] * 0.5f + run.taps[6][i] * 0.25f).epsilon(1e-3));
  }
  auto b = graph::build_patch(kPatch, "t.patch", 48000.0);
  std::vector<graph::Tap> bad{graph::parse_tap("x=osc->bus")};
  CHECK(graph::add_taps(b, kPatch, "t.patch", 48000.0, bad).find("no cable") != std::string::npos);
}

// A band in one file: a subdef instance with l/r, a file sub with one output,
// a bus, a voice group; `amt` is a cable depth, `cv` an input.
struct BandFiles {
  std::filesystem::path dir = std::filesystem::temp_directory_path() / "ratsnest-test-tap-band";
  std::string patch = (dir / "t.patch").string();
  std::string src =
      "b = sub { file: \"band.sub\", amt: 0.25 }\nk = lfo { freq: 3hz }\nk -> b.cv : 0.5\n"
      "b.l -> out.left\nb.r -> out.right\n";
  BandFiles() {
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "kick.sub") << "main = output {}\no = vco { freq: 55hz }\no -> main.in : 0.8\n";
    std::ofstream(dir / "band.sub")
        << "amt = param { default: 1 }\ncv = input {}\nl = output {}\nr = output {}\n"
           "gl = subdef {}\ngl.l = output {}\ngl.r = output {}\ngl.o = vco { freq: 330hz }\n"
           "gl.o -> gl.l.in : 0.5\ngl.o -> gl.r.in : 0.25\n"
           "gl_s = sub { def: gl }\nkick_s = sub { file: \"kick.sub\" }\n"
           "bus = mix { levels: [1] }\namp = vca {}\n"
           "v = voice { n: 2 }\nv.o = vco { freq: 110hz }\n"
           "kick_s -> bus.in1 : amt\ncv -> amp.in : 0.5\nv.o -> bus.in2\n"
           "gl_s.l -> l.in\ngl_s.r -> r.in : 0.5\nbus.out_l -> l.in\nbus.out_r -> r.in\n";
  }
};

TEST_CASE("tap: reaches a sub inside a sub, its gains resolved") {
  const BandFiles f;
  const auto patch_of = [&] { return graph::build_patch(f.src, f.patch, 48000.0); };
  auto b = patch_of();
  REQUIRE_MESSAGE(b.compiled.ok(), b.compiled.errors[0].msg);
  std::vector<graph::Tap> taps;
  for (const char* t : {"g=b.gl_s", "k=b.kick_s->b.bus", "o=b.kick_s.o", "go=b.gl_s.o", "gr=b.gl_s->b.r",
                        "cv=b.cv->b.amp", "lfo=k", "v=b.v.o", "ks=b.kick_s"})
    taps.push_back(graph::parse_tap(t));
  const std::string err = graph::add_taps(b, f.src, f.patch, 48000.0, taps);
  REQUIRE_MESSAGE(err.empty(), err);
  CHECK(taps[0].stereo);
  CHECK_FALSE(taps[1].stereo);
  CHECK(taps[5].control);  // an lfo through two cables and a sub input
  CHECK_FALSE(taps[1].control);
  engine::Engine e(std::move(b.compiled.graph));
  const auto at = [&](size_t t, size_t c = 0) { return e.output_value(static_cast<size_t>(taps[t].nodes[c]), 0); };
  float l = 0, r = 0;
  for (int i = 0; i < 500; ++i) {
    e.process(&l, &r, 1);
    REQUIRE(at(0) == doctest::Approx(at(3) * 0.5f));
    REQUIRE(at(0, 1) == doctest::Approx(at(3) * 0.25f));
    REQUIRE(at(1) == doctest::Approx(at(2) * 0.8f * 0.25f));
    REQUIRE(at(8) == doctest::Approx(at(2) * 0.8f));
    REQUIRE(at(4) == doctest::Approx(at(3) * 0.125f));
    REQUIRE(at(5) == doctest::Approx(at(6) * 0.25f));
  }
  // A sub's inner cables do not reach the sub itself; its own ports do.
  b = patch_of();
  taps = {graph::parse_tap("in=->b")};
  REQUIRE(graph::add_taps(b, f.src, f.patch, 48000.0, taps).empty());
  CHECK(taps[0].control);
  b = patch_of();
  taps = {graph::parse_tap("x=b.nope.l")};
  CHECK(graph::add_taps(b, f.src, f.patch, 48000.0, taps).find("--tap x=b.nope.l: ") == 0);
}

TEST_CASE("tap: control modules read as values, audio does not") {
  const char* src = "e = adsr {}\nf = lfo {}\no = vco {}\nm = vca {}\ne -> m.cv\no -> m.in\nm -> out.in\n";
  auto b = graph::build_patch(src, "t.patch", 48000.0);
  REQUIRE(b.compiled.ok());
  std::vector<graph::Tap> taps{graph::parse_tap("e"), graph::parse_tap("f"), graph::parse_tap("o"),
                               graph::parse_tap("m"), graph::parse_tap("both=->m"), graph::parse_tap("cv=->m.cv")};
  taps[3].control = true;  // --values
  REQUIRE(graph::add_taps(b, src, "t.patch", 48000.0, taps).empty());
  std::vector<bool> control;
  for (const auto& t : taps) control.push_back(t.control);
  CHECK(control == std::vector<bool>{true, true, false, true, false, true});
}

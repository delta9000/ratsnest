// The `plugin` module hosting a real CLAP plugin: tests/plugin/test_tone.cpp,
// built as a .clap beside this binary (RATSNEST_TEST_CLAP).
#include <dlfcn.h>
#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "dsp/clap_host.h"
#include "dsp/modules.h"
#include "graph/subs.h"

using namespace ms::dsp;

namespace {

constexpr size_t kIns = 13;  // in_l in_r gate voct vel p1..p8
constexpr size_t kLatency = 64;

ConfigValue text(const std::string& s) { return {s, 0.0, {}, false}; }

std::unique_ptr<Module> make(Config cfg) {
  const ModuleInfo* info = find_module("plugin");
  REQUIRE(info != nullptr);
  auto m = info->create();
  m->init(48000.0, cfg);
  return m;
}

Config tone(std::vector<std::string> params = {"Gain"}) {
  ConfigValue ps;
  ps.strs = std::move(params);
  return {{"file", text(RATSNEST_TEST_CLAP)}, {"params", ps}};
}

// Note expressions the test plugin's library has received so far.
int expressions() {
  void* lib = dlopen(RATSNEST_TEST_CLAP, RTLD_NOW);
  REQUIRE(lib != nullptr);
  const auto count = reinterpret_cast<int (*)()>(dlsym(lib, "rn_test_expressions"));
  REQUIRE(count != nullptr);
  const int n = count();
  dlclose(lib);
  return n;
}

struct Run {
  std::vector<float> l, r;
};

// n samples with fixed inputs, except gate, which `gate_at` raises.
Run run(Module& m, std::vector<float> ins, size_t n, size_t gate_at = SIZE_MAX) {
  ins.resize(kIns, 0.0f);
  Run out;
  float o[2];
  for (size_t i = 0; i < n; ++i) {
    if (i == gate_at) ins[2] = 1.0f;
    m.process(ins.data(), o);
    out.l.push_back(o[0]);
    out.r.push_back(o[1]);
  }
  return out;
}

}  // namespace

TEST_CASE("plugin: with no file it is silent and cheap") {
  auto m = make({});
  const Run r = run(*m, {0.5f, 0.5f}, 200);
  for (float v : r.l) CHECK(v == 0.0f);
  CHECK(find_module("plugin")->wants_midi);
}

TEST_CASE("plugin: audio passes through with one block of latency; p1 drives the param") {
  std::vector<float> ins(kIns, 0.0f);
  ins[0] = 0.4f;
  ins[1] = -0.2f;
  ins[5] = 0.5f;  // p1 = 0.5 of Gain's 0..2 range: unity
  auto m = make(tone());
  Run r = run(*m, ins, 4 * kLatency);
  for (size_t i = 0; i < kLatency; ++i) CHECK(r.l[i] == 0.0f);
  CHECK(r.l[3 * kLatency] == doctest::Approx(0.4f));
  CHECK(r.r[3 * kLatency] == doctest::Approx(-0.2f));

  ins[5] = 0.25f;  // Gain 0.5
  r = run(*m, ins, 4 * kLatency);
  CHECK(r.l.back() == doctest::Approx(0.2f));
}

TEST_CASE("plugin: a gate plays voct's note on its sample, one block late") {
  std::vector<float> ins(kIns, 0.0f);
  ins[3] = 0.25f;  // three semitones over A3: MIDI 60
  ins[4] = 0.5f;
  ins[5] = 0.5f;
  auto m = make(tone());
  const Run r = run(*m, ins, 3 * kLatency, kLatency + 10);
  CHECK(r.l[2 * kLatency + 9] == 0.0f);
  CHECK(r.l[2 * kLatency + 10] == doctest::Approx(0.5f));
  CHECK(r.r[2 * kLatency + 10] == doctest::Approx(60.0f / 127.0f));
}

TEST_CASE("plugin: a param's move lands on its sample, so it can lock a note's step") {
  std::vector<float> ins(kIns, 0.0f);
  ins[0] = 0.4f;
  ins[5] = 0.5f;  // unity
  auto m = make(tone());
  run(*m, ins, 2 * kLatency);
  std::vector<float> l;
  float o[2];
  for (size_t i = 0; i < 2 * kLatency; ++i) {
    if (i == 10) ins[5] = 0.25f;  // Gain 0.5, mid-block
    if (i == 30) ins[5] = 0.375f;  // a second move in the block waits for its end
    m->process(ins.data(), o);
    l.push_back(o[0]);
  }
  CHECK(l[kLatency + 9] == doctest::Approx(0.4f));
  CHECK(l[kLatency + 10] == doctest::Approx(0.2f));
  CHECK(l[kLatency + 62] == doctest::Approx(0.2f));
  CHECK(l[kLatency + 63] == doctest::Approx(0.3f));
}

TEST_CASE("plugin: a new semitone under a held gate is a slur, not a release") {
  std::vector<float> ins(kIns, 0.0f);
  ins[2] = 1.0f;
  ins[3] = 0.25f;  // MIDI 60
  ins[4] = 0.5f;
  ins[5] = 0.5f;
  auto m = make(tone());
  run(*m, ins, 2 * kLatency);
  ins[3] = 0.25f + 0.02f;  // under half a semitone: same note, 24 cents up
  CHECK(run(*m, ins, 2 * kLatency).r.back() == doctest::Approx(60.24f / 127.0f));
  ins[3] = 0.25f + 2.0f / 12.0f;  // MIDI 62, gate still high
  const Run r = run(*m, ins, 2 * kLatency);
  CHECK(r.r.back() == doctest::Approx(62.0f / 127.0f));  // new note on, old one off
  CHECK(r.l.back() == doctest::Approx(0.5f));
  ins[2] = 0.0f;
  CHECK(run(*m, ins, 2 * kLatency).r.back() == 0.0f);  // the gate releases the new note
}

TEST_CASE("plugin: pitch between semitones reaches the note as its tuning") {
  std::vector<float> ins(kIns, 0.0f);
  ins[3] = 3.4f / 12.0f;  // MIDI 60 and 40 cents
  ins[4] = 0.5f;
  auto m = make(tone());
  int before = expressions();
  Run r = run(*m, ins, 3 * kLatency, kLatency + 10);
  CHECK(r.r[2 * kLatency + 9] == 0.0f);
  CHECK(127.0f * r.r[2 * kLatency + 10] == doctest::Approx(60.4f));
  CHECK(expressions() - before == 1);

  // Held, a glide is followed within half a cent plus the rate limit's lag,
  // through the semitone where the note changes.
  ins[2] = 1.0f;
  before = expressions();
  float o[2], worst = 0.0f;
  std::vector<float> want;
  constexpr size_t kGlide = 100 * kLatency;
  for (size_t i = 0; i < kGlide; ++i) {
    want.push_back(60.4f + static_cast<float>(i) / kGlide);
    ins[3] = (want.back() - 57.0f) / 12.0f;
    m->process(ins.data(), o);
    if (i >= kLatency) worst = std::max(worst, std::abs(127.0f * o[1] - want[i - kLatency]));
  }
  CHECK(worst < 0.01f);
  CHECK(expressions() - before > 100);

  // Audio-rate movement cannot flood the block.
  before = expressions();
  for (size_t i = 0; i < 10 * kLatency; ++i) {
    ins[3] = (61.0f + (i % 2 ? 0.3f : -0.3f) - 57.0f) / 12.0f;
    m->process(ins.data(), o);
  }
  CHECK(expressions() - before <= 41);
}

TEST_CASE("plugin: notes in tune, and plugins without CLAP notes, get no tuning") {
  std::vector<float> ins(kIns, 0.0f);
  ins[4] = 0.5f;
  const int before = expressions();
  auto m = make(tone());
  for (int key = 0; key < 128; ++key) {
    ins[3] = static_cast<float>(key - 57) / 12.0f;
    ins[2] = 0.0f;
    CHECK(127.0f * run(*m, ins, 2 * kLatency, 0).r.back() == doctest::Approx(static_cast<float>(key)));
  }
  Config cfg = tone();
  cfg.emplace_back("id", text("org.ratsnest.test.midi"));
  auto midi = make(cfg);
  ins[3] = 3.4f / 12.0f;
  ins[2] = 0.0f;
  CHECK(127.0f * run(*midi, ins, 3 * kLatency, 0).r.back() == doctest::Approx(60.0f));
  CHECK(expressions() == before);

  // Undone for the next note in tune, whose voice may be the same one.
  auto next = make(tone());
  run(*next, ins, 2 * kLatency, 0);
  ins[3] = 5.0f / 12.0f;
  ins[2] = 1.0f;
  CHECK(127.0f * run(*next, ins, 3 * kLatency).r.back() == doctest::Approx(62.0f));
  CHECK(expressions() - before == 2);
}

TEST_CASE("plugin: keyboard MIDI reaches it only with midi: on") {
  std::vector<float> ins(kIns, 0.0f);
  ins[5] = 0.5f;
  const uint8_t on[3] = {0x90, 64, 127};
  for (const char* midi : {"off", "on"}) {
    Config cfg = tone();
    cfg.emplace_back("midi", text(midi));
    auto m = make(cfg);
    m->on_midi(on, 3);
    const Run r = run(*m, ins, 2 * kLatency);
    CHECK(r.l.back() == doctest::Approx(std::string(midi) == "on" ? 1.0f : 0.0f));
  }
}

TEST_CASE("plugin: a missing plugin or unknown param is silent, not fatal") {
  std::vector<float> ins(kIns, 0.0f);
  ins[0] = 0.4f;
  auto missing = make({{"file", text("/nonexistent/None.clap")}});
  for (float v : run(*missing, ins, 3 * kLatency).l) CHECK(v == 0.0f);
  auto bad = make(tone({"Cutoff"}));
  for (float v : run(*bad, ins, 3 * kLatency).l) CHECK(v == 0.0f);
}

TEST_CASE("plugin: set fixes unlisted params at load, by display text or number") {
  std::vector<float> ins(kIns, 0.0f);
  ins[0] = 0.4f;
  for (const auto& [set, want] : std::vector<std::pair<std::string, float>>{
           {"Gain=unity", 0.4f}, {"Gain=0.5", 0.2f}, {"3=2", 0.8f}}) {
    Config cfg = tone({});
    ConfigValue sets;
    sets.strs = {set};
    cfg.emplace_back("set", sets);
    auto m = make(cfg);
    CHECK(run(*m, ins, 3 * kLatency).l.back() == doctest::Approx(want));
  }
  for (const char* bad : {"Gain=loud", "Gain=3", "Cutoff=1", "Gain"}) {
    Config cfg = tone({});
    ConfigValue sets;
    sets.strs = {bad};
    cfg.emplace_back("set", sets);
    auto m = make(cfg);
    CHECK(run(*m, ins, 3 * kLatency).l.back() == 0.0f);
  }
}

TEST_CASE("plugin: params by name or id, through a parsed patch") {
  const std::string src = std::string("p = plugin { file: \"") + RATSNEST_TEST_CLAP +
                          "\", params: [\"Gain\", \"3\"], p1: 0.5 }\np -> out.in\n";
  CHECK(ms::graph::build_patch(src, "", 48000.0).compiled.ok());
  const std::string bad = "p = plugin { params: 3 }\np -> out.in\n";
  CHECK_FALSE(ms::graph::build_patch(bad, "", 48000.0).compiled.ok());
}

TEST_CASE("plugin: the library's params read back with ranges") {
  std::string err;
  const auto* f = clap::factory(RATSNEST_TEST_CLAP, err);
  REQUIRE(f != nullptr);
  const clap_plugin_t* p = f->create_plugin(f, clap::host(), "org.ratsnest.test.tone");
  REQUIRE(p->init(p));
  const auto ps = clap::params(p);
  REQUIRE(ps.size() == 1);
  CHECK(ps[0].name == "Gain");
  CHECK(ps[0].max == 2.0);
  CHECK(ps[0].value == 1.0);
  CHECK(clap::text(p, ps[0].id, 1.0).empty());
  double v = 0.0;
  CHECK(clap::parse(p, ps[0], "unity", v));
  CHECK(v == 1.0);
  CHECK_FALSE(clap::parse(p, ps[0], "2.5", v));
  p->destroy(p);
}

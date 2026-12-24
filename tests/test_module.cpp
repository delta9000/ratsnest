#include <vector>
#include <doctest/doctest.h>
#include "dsp/modules.h"

using namespace ms::dsp;

TEST_CASE("registry finds vca and out; rejects unknown") {
  REQUIRE(find_module("vca") != nullptr);
  REQUIRE(find_module("out") != nullptr);
  CHECK(find_module("flanger") == nullptr);
}

TEST_CASE("vca metadata and slot lookup") {
  const ModuleInfo* m = find_module("vca");
  CHECK(m->input_index("in") == 0);
  CHECK(m->input_index("cv") == 1);
  CHECK(m->input_index("gain") == 2);
  CHECK(m->input_index("nope") == -1);
  CHECK(m->output_index("out") == 0);
  REQUIRE(m->config("response") != nullptr);
  CHECK(m->config("response")->enum_vals[0] == std::string("lin"));
}

TEST_CASE("vca math: gain sums with cv, clamps at zero") {
  const ModuleInfo* info = find_module("vca");
  auto m = info->create();
  m->init(48000.0, {});
  float ins[3] = {0.5f, 0.0f, 1.0f};  // in, cv, gain
  float outs[1];
  m->process(ins, outs);
  CHECK(outs[0] == doctest::Approx(0.5f));
  ins[1] = -2.0f;  // cv drives gain below zero -> silence
  m->process(ins, outs);
  CHECK(outs[0] == doctest::Approx(0.0f));
}

TEST_CASE("vca exp response squares the gain") {
  const ModuleInfo* info = find_module("vca");
  auto m = info->create();
  Config cfg;
  cfg.push_back({"response", ConfigValue{"exp", 0, {}, false}});
  m->init(48000.0, cfg);
  float ins[3] = {1.0f, 0.0f, 0.5f};
  float outs[1];
  m->process(ins, outs);
  CHECK(outs[0] == doctest::Approx(0.25f));
}

TEST_CASE("out module mixes 'in' into both sides and applies level") {
  const ModuleInfo* info = find_module("out");
  auto m = info->create();
  m->init(48000.0, {});
  std::vector<float> ins(info->inputs.size(), 0.0f), outs(info->outputs.size());
  ins[0] = 0.5f, ins[1] = 0.25f, ins[2] = 0.0f, ins[3] = 0.5f;  // in, left, right, level
  m->process(ins.data(), outs.data());
  CHECK(outs[0] == doctest::Approx(0.375f));  // (0.25 + 0.5) * 0.5
  CHECK(outs[1] == doctest::Approx(0.25f));   // (0.0  + 0.5) * 0.5
}

TEST_CASE("cfg_num returns numeric config values and defaults") {
  Config c;
  ConfigValue seven; seven.num = 7.0; seven.is_num = true;
  c.push_back({"seed", seven});
  ConfigValue name; name.str = "pink";
  c.push_back({"color", name});
  CHECK(cfg_num(c, "seed", 1.0) == doctest::Approx(7.0));
  CHECK(cfg_num(c, "missing", 42.0) == doctest::Approx(42.0));
  CHECK(cfg_num(c, "color", 3.0) == doctest::Approx(3.0));  // non-numeric -> default
}

TEST_CASE("cfg_arr returns array config values or an empty vector") {
  Config c;
  ConfigValue scale; scale.arr = {0.0, 3.0, 7.0};
  c.push_back({"scale", scale});
  CHECK(cfg_arr(c, "scale").size() == 3);
  CHECK(cfg_arr(c, "scale")[1] == doctest::Approx(3.0));
  CHECK(cfg_arr(c, "missing").empty());
}

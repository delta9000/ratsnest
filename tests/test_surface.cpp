// What a patch author has to learn, and how it is spelled.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <doctest/doctest.h>
#include "dsp/module.h"

using namespace ms::dsp;

TEST_CASE("the authoring surface stays under its ceiling") {
  std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "docs" / "complexity.json");
  const std::string json{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  const std::string key = "\"surface\":";
  const auto at = json.find(key);
  REQUIRE(at != std::string::npos);
  const size_t ceiling = std::stoul(json.substr(at + key.size()));
  size_t surface = 0;  // modules, inputs and configs
  for (const ModuleInfo* m : all_modules()) surface += 1 + m->inputs.size() + m->configs.size();
  MESSAGE("surface " << surface << " of " << ceiling);
  CHECK_MESSAGE(surface <= ceiling, "docs/how-to/add-a-module.md#7-hold-the-complexity-ceilings");
}

TEST_CASE("a new module's pitch input is `voct`") {
  // These came first. Renaming them would break patches.
  const std::set<std::string> older{"vco", "additive", "talbot", "svf", "ladder", "modal", "string", "fm"};
  for (const ModuleInfo* m : all_modules()) {
    CAPTURE(m->type);
    CHECK((m->input_index("v_oct") >= 0) == (older.count(m->type) > 0));
  }
}

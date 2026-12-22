// Every module, reloaded live between random settings: one instance runs, a
// second with other configs takes over its state and runs on. Nothing may read
// out of bounds (the sanitizer build checks that) or go non-finite. `plugin`
// and `rec` are left out: they load and write files.
#include <doctest/doctest.h>
#include <cmath>
#include <random>
#include <string>
#include <vector>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {

class Random {
 public:
  explicit Random(unsigned seed) : rng_(seed) {}
  double unit() { return static_cast<double>(rng_() >> 8) / 16777216.0; }
  size_t below(size_t n) { return static_cast<size_t>(rng_()) % n; }

  Config config(const ModuleInfo& info) {
    Config c;
    for (const auto& k : info.configs) {
      if (unit() < 0.4 || k.kind == ConfigKind::Text || k.kind == ConfigKind::Texts) continue;
      c.push_back({k.name, value(k)});
    }
    return c;
  }

  void inputs(const ModuleInfo& info, std::vector<float>& in) {
    for (size_t i = 0; i < info.inputs.size(); ++i) {
      const double z = unit();
      in[i] = z < 0.5   ? info.inputs[i].def
              : z < 0.8 ? static_cast<float>(unit() * 2.0 - 1.0)
              : z < 0.9 ? static_cast<float>(unit() * 50.0)
                        : static_cast<float>(below(2));
    }
  }

 private:
  double number() {
    constexpr double kNumbers[] = {0, 1, 2, 3, 4, 5, 8, 16, 0.25, 0.5, 0.02, 20, 60, 100, 0.1};
    return kNumbers[below(std::size(kNumbers))];
  }

  ConfigValue value(const ConfigInfo& k) {
    ConfigValue v;
    size_t options = 0;
    while (k.enum_vals && k.enum_vals[options]) ++options;
    if (k.kind == ConfigKind::Enums) {
      for (size_t n = 1 + below(6); n > 0; --n) v.strs.emplace_back(k.enum_vals[below(options)]);
    } else if (options > 0) {
      v.str = k.enum_vals[below(options)];
    } else if (k.kind == ConfigKind::Numbers) {
      for (size_t n = 2 * (1 + below(3)); n > 0; --n) v.arr.push_back(number());
    } else {
      v.is_num = true;
      v.num = number();
    }
    return v;
  }

  std::mt19937 rng_;
};

// Runs `m` on inputs that change now and then; false if an output went non-finite.
bool run(Module& m, const ModuleInfo& info, Random& random, int frames) {
  std::vector<float> in(info.inputs.size() + 1), out(info.outputs.size() + 1);
  for (int i = 0; i < frames; ++i) {
    if (i % 97 == 0) random.inputs(info, in);
    m.process(in.data(), out.data());
    for (const float x : out)
      if (!std::isfinite(x)) return false;
  }
  return true;
}

}  // namespace

TEST_CASE("every module survives a live reload between random settings") {
  for (const ModuleInfo* info : all_modules()) {
    const std::string type = info->type;
    if (type == "plugin" || type == "rec") continue;
    CAPTURE(type);
    for (unsigned round = 0; round < 16; ++round) {
      CAPTURE(round);
      Random random(round * 7919 + 1);
      const Config before = random.config(*info), after = random.config(*info);
      if (info->validate && !(info->validate(before) + info->validate(after)).empty()) continue;
      auto a = info->create(), b = info->create();
      a->init(48000.0, before);
      REQUIRE(run(*a, *info, random, 1500));
      b->init(48000.0, after);
      b->copy_state_from(*a);
      REQUIRE(run(*b, *info, random, 3000));
    }
  }
}

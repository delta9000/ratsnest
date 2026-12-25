// Registry-driven robustness sweep: every module, every input, every hostile
// value. The engine zeroes non-finite outputs, so a module may pass a NaN
// straight through while it is being fed one (a stateless `math` add has no
// choice). What it must never do is keep that NaN: once hostile input stops
// and inputs return to their defaults, every output has to be finite again,
// immediately and for the rest of the run, including after a hot-reload
// style copy_state_from into a fresh instance. A poisoned filter, phase
// accumulator, envelope or delay line would otherwise stay silent (zeroed)
// until the patch is reloaded.
//
// Coverage notes / skips:
//   * Modules run with their default config, then once per enum config value
//     (every wave, model, mode...). Modules with a `file` config (sampler,
//     grains) are also swept with a short WAV loaded, since an empty buffer
//     skips most of their state; `tracker` is also swept with a song `text`. `rec` is never given a file: its destructor
//     would write it. Numeric configs keep their defaults.
//   * on_midi / on_audio_in payloads are not swept: `midi` decodes bytes into
//     discrete state (no float arithmetic), and `extin` is a pure pass-through
//     ring whose contents drain within one ring length.
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <doctest/doctest.h>
#include "dsp/module.h"
#include "io/wav.h"

using namespace ms::dsp;

namespace {

constexpr double kRate = 48000.0;
constexpr int kWarm = 256;     // settle before the hostile burst
constexpr int kBurst = 64;     // hostile samples on one input
constexpr int kRecover = 24000; // 0.5 s of default input afterwards: longer
                                // than delay's default time, so a poisoned
                                // delay line would replay inside the window
constexpr int kRecoverShort = 4800;  // enum variants: state, not long lines

struct Rig {
  std::unique_ptr<Module> m;
  std::vector<float> ins, outs;
  Rig(const ModuleInfo& info, const Config& cfg) : m(info.create()) {
    m->init(kRate, cfg);
    for (const auto& in : info.inputs) ins.push_back(in.def);
    outs.assign(info.outputs.empty() ? 1 : info.outputs.size(), 0.0f);
  }
  // Runs n samples; returns the index of the first sample with a non-finite
  // output, or -1.
  int run(int n) {
    int bad = -1;
    for (int s = 0; s < n; ++s) {
      m->process(ins.data(), outs.data());
      for (float o : outs)
        if (!std::isfinite(o) && bad < 0) bad = s;
    }
    return bad;
  }
};

std::string short_wav() {
  const auto path = std::filesystem::temp_directory_path() / "ms_hostile.wav";
  std::vector<float> data(4800);
  for (size_t i = 0; i < data.size(); ++i)
    data[i] = 0.5f * std::sin(static_cast<float>(i) * 0.05f);
  REQUIRE(ms::io::write_wav_f32(path.string(), data.data(), data.size(), 1,
                                static_cast<int>(kRate)));
  return path.string();
}

// A small song for the tracker: notes, slurs, offs, CVs, layers, a loop.
const char* const kTrkFixture =
    "track a note vel cva cvb\ntrack b note\n"
    "pattern p 4 a\n| C4 .5 1 2\n| ~D4\n| off\n| x\n"
    "pattern q 2 b\n| x\n| x\n"
    "order p |: p+q*2\n";

std::string fmt(float v) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%g", static_cast<double>(v));
  return buf;
}

// A share of the inputs: a module with many, such as `stage`, is split between
// cores. Every input belongs to exactly one part.
struct Part {
  size_t index = 0, of = 1;
  bool has(size_t input) const { return input % of == index; }
};

void sweep(const ModuleInfo& info, const Config& cfg, const std::string& label,
           Part part, int recover) {
  const float hostile[] = {std::numeric_limits<float>::quiet_NaN(),
                           std::numeric_limits<float>::infinity(),
                           -std::numeric_limits<float>::infinity(),
                           1e30f, -1e30f, FLT_MAX, -FLT_MAX, 1e-40f /* denormal */};
  for (size_t i = 0; i < info.inputs.size(); ++i) {
    if (!part.has(i)) continue;
    for (float v : hostile) {
      Rig a(info, cfg);
      a.run(kWarm);
      a.ins[i] = v;
      a.run(kBurst);
      a.ins[i] = info.inputs[i].def;

      // Hot-reload shape: a fresh instance adopts the burst-time state.
      Rig b(info, cfg);
      b.m->copy_state_from(*a.m);

      const int bad_a = a.run(recover);
      const int bad_b = b.run(recover);
      const std::string where = std::string(info.type) + label + "." +
                                info.inputs[i].name + " = " + fmt(v);
      if (bad_a >= 0)
        FAIL_CHECK(where << ": non-finite output " << bad_a
                         << " samples after the burst");
      if (bad_b >= 0)
        FAIL_CHECK(where << ": copy_state_from target non-finite "
                         << bad_b << " samples after the burst");
    }
  }
  if (part.index > 0) return;
  // Copying between two clean instances must also stay finite.
  Rig a(info, cfg), b(info, cfg);
  a.run(kWarm);
  b.m->copy_state_from(*a.m);
  const std::string what = std::string(info.type) + label;
  CHECK_MESSAGE(b.run(recover) < 0, what << ": copy_state_from (clean)");
}

// The second sweep: finite output is not enough, the module has to work again.
// Two instances get the same musical input; one of them is fed a runaway for
// a while. Afterwards each output's level must return to the twin's.
constexpr int kWindow = 24000;    // 0.5 s: a whole number of test-signal periods
constexpr int kMaxWindows = 24;   // give up 12 s after the runaway: meters and reverbs fall
                                  // from +120 dB at their own rate, the rest take under 2 s

bool is_audio(const std::string& n) {
  return n == "in" || n == "in_l" || n == "in_r" || n == "side_l" || n == "side_r" ||
         n == "a" || n == "b" || n == "left" || n == "right" ||
         (n.size() == 3 && n.starts_with("in"));
}
bool is_gate(const std::string& n) {
  return n == "gate" || n == "trig" || n == "strike" || n == "clock";
}

// Sample t of the ordinary signal on input i: sines, a 4 Hz gate, open levels.
float ordinary(const InputInfo& in, size_t i, int t) {
  const std::string n = in.name;
  if (is_gate(n)) return t % 12000 < 6000 ? 1.0f : 0.0f;
  if (n == "cv" || n.starts_with("lvl")) return 0.7f;
  if (!is_audio(n)) return in.def;
  const int hz = 200 + 60 * static_cast<int>(i);
  return 0.3f * std::sin(static_cast<float>((static_cast<long>(t) * hz) % 48000) *
                         (6.2831853f / 48000.0f));
}

enum class Runaway { Up, Down, Alternate, Grow };
constexpr const char* kRunaway[] = {"+max", "-max", "+-max", "growing"};
// Sample t of a runaway: pinned at either end of the finite range, flipping
// sign every sample, or a gain-1.05 loop on its way there.
float runaway(Runaway r, int t) {
  const float sign = r == Runaway::Down || (r == Runaway::Alternate && t % 2) ? -1.0f : 1.0f;
  if (r == Runaway::Grow) return static_cast<float>(std::min(std::pow(1.05, t), 3.4e38));
  return sign * FLT_MAX;
}

// One instance on the test signal; `hit(i)` marks the inputs that run away
// over samples [kWarm, kWarm + burst).
struct Player {
  const ModuleInfo& info;
  Rig rig;
  int t = 0;
  Player(const ModuleInfo& i, const Config& cfg) : info(i), rig(i, cfg) {}
  // RMS of every output over the next n samples.
  template <typename Hit>
  std::vector<double> play(int n, Runaway r, int burst, Hit&& hit) {
    std::vector<double> sum(rig.outs.size(), 0.0);
    for (int s = 0; s < n; ++s, ++t) {
      const bool hot = t >= kWarm && t < kWarm + burst;
      for (size_t i = 0; i < info.inputs.size(); ++i)
        rig.ins[i] = hot && hit(i) ? runaway(r, t - kWarm) : ordinary(info.inputs[i], i, t);
      rig.m->process(rig.ins.data(), rig.outs.data());
      for (size_t o = 0; o < sum.size(); ++o)
        sum[o] += static_cast<double>(rig.outs[o]) * static_cast<double>(rig.outs[o]);
    }
    for (double& x : sum) x = std::sqrt(x / n);
    return sum;
  }
};

bool same_level(double a, double b) {  // within 0.5 dB, or both under -80 dB
  return (a < 1e-4 && b < 1e-4) || (a < b * 1.0593 && b < a * 1.0593);
}

// `az9`..`az16`: the same code as `az1`..`az8`, which the sweep of one input
// at a time leaves out to stay quick.
bool late_in_bank(const std::string& name) {
  const size_t digits = name.find_last_not_of("0123456789") + 1;
  return digits < name.size() && std::stoi(name.substr(digits)) > 8;
}

// Not asked of a module without an audio input, nor of a `rate` or a gate:
// oscillators, envelopes and sequencers hit with a wild clock, reset or
// frequency carry on from another position (or random draw), which is correct
// and changes their level. `div` and `phrase` are such sequencers: `in` is a
// clock, and a CV they store. The finite sweep above covers them all.
void recovers(const ModuleInfo& info, const Config& cfg, const std::string& label, Part part, bool variant) {
  const std::string type = info.type;
  if (type == "div" || type == "phrase" || info.outputs.empty() ||
      std::none_of(info.inputs.begin(), info.inputs.end(),
                   [](const InputInfo& in) { return is_audio(in.name); }))
    return;
  Player twin(info, cfg);
  std::vector<std::vector<double>> want;  // the twin's levels, window by window
  const auto none = [](size_t) { return false; };
  const auto attempt = [&](Runaway r, int burst, const std::string& what, auto&& hit) {
    Player p(info, cfg);
    std::string off;
    for (size_t w = 0; w < static_cast<size_t>(kMaxWindows); ++w) {
      if (want.size() <= w) want.push_back(twin.play(kWindow, r, 0, none));
      const auto got = p.play(kWindow, r, burst, hit);
      if (w == 0) continue;  // the runaway itself
      off.clear();
      for (size_t o = 0; o < info.outputs.size(); ++o)
        if (!same_level(got[o], want[w][o]))
          off += std::string(" ") + info.outputs[o].name + "=" + std::to_string(got[o]) + "/" +
                 std::to_string(want[w][o]);
      if (off.empty()) return;
    }
    FAIL_CHECK(type << label << "." << what << " " << std::string(kRunaway[static_cast<int>(r)])
                         << ": level never came back (got/twin):" << off);
  };
  for (const Runaway r : {Runaway::Up, Runaway::Down, Runaway::Alternate, Runaway::Grow})
    if (part.index == 0) attempt(r, 12000, "all audio", [&](size_t i) { return is_audio(info.inputs[i].name); });
  if (variant) return;  // the controls once, on the default setup
  for (const Runaway r : {Runaway::Down, Runaway::Alternate})
    for (size_t k = 0; k < info.inputs.size(); ++k) {
      const std::string name = info.inputs[k].name;
      if (name != "rate" && !is_gate(name) && !late_in_bank(name) && part.has(k))
        attempt(r, 2000, name, [k](size_t i) { return i == k; });
    }
}

// Calls check(info, config, label, part, is_variant) for every module: bare, with its
// file or song, and once per value of each enum config. The setups share
// nothing, so they run on every core.
template <typename Fn>
void for_each_setup(Fn&& check) {
  std::vector<std::pair<size_t, std::function<void()>>> jobs;  // with its inputs, which set how long it takes
  const auto fn = [&](const ModuleInfo& info, const Config& cfg, const std::string& label, bool variant) {
    const size_t parts = 1 + info.inputs.size() / 16;
    for (size_t p = 0; p < parts; ++p)
      jobs.emplace_back(info.inputs.size(), [&check, &info, cfg, label, variant, p, parts] {
        check(info, cfg, label, Part{p, parts}, variant);
      });
  };
  const std::string wav = short_wav();
  for (const ModuleInfo* info : all_modules()) {
    fn(*info, Config{}, std::string(), false);
    Config base;
    // `place` and `stage` want a head table; this file leaves them as they are.
    const std::string type = info->type;
    if (info->config("file") != nullptr && type != "rec" && type != "place" && type != "stage") {
      base.emplace_back("file", ConfigValue{wav, 0.0, {}, false});
      fn(*info, base, std::string("[file]"), false);
    }
    // The tracker's song arrives as `text` (the loader embeds the .trk).
    if (info->config("text") != nullptr) {
      Config song;
      song.emplace_back("text", ConfigValue{kTrkFixture, 0.0, {}, false});
      fn(*info, song, std::string("[text]"), false);
    }
    // Each enum value selects a different code path (wave, model, mode...).
    for (const ConfigInfo& c : info->configs) {
      if (c.enum_vals == nullptr) continue;
      for (const char* const* e = c.enum_vals; *e != nullptr; ++e) {
        Config cfg = base;
        cfg.emplace_back(c.name, ConfigValue{*e, 0.0, {}, false});
        fn(*info, cfg, std::string("[") + c.name + "=" + *e + "]", true);
      }
    }
  }
  std::stable_sort(jobs.begin(), jobs.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  std::atomic<size_t> next{0};
  std::vector<std::thread> pool;
  for (unsigned w = 0; w < std::max(1u, std::thread::hardware_concurrency()); ++w)
    pool.emplace_back([&] {
      for (size_t i; (i = next++) < jobs.size();) jobs[i].second();
    });
  for (auto& t : pool) t.join();
  std::filesystem::remove(wav);
}

}  // namespace

TEST_CASE("every module recovers from hostile input") {
  for_each_setup([](const ModuleInfo& info, const Config& cfg, const std::string& label,
                    Part part, bool variant) {
    sweep(info, cfg, label, part, variant ? kRecoverShort : kRecover);
  });
}

TEST_CASE("every module works again after a feedback runaway") {
  for_each_setup([](const ModuleInfo& info, const Config& cfg, const std::string& label,
                    Part part, bool variant) { recovers(info, cfg, label, part, variant); });
}

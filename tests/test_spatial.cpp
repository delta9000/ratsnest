#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <functional>
#include <numbers>
#include <string>
#include <vector>
#include "dsp/spatial.h"
#include "dsp/util.h"
#include "engine/engine.h"
#include "graph/subs.h"
#include "io/wav.h"

using namespace ms;
using dsp::Config;
using dsp::ConfigValue;

namespace {
constexpr double kRate = 48000.0;

struct Rig {
  const dsp::ModuleInfo* info;
  std::unique_ptr<dsp::Module> mod;
  std::vector<float> in, out;
  explicit Rig(const char* type, const Config& cfg = {}, double rate = kRate)
      : info(dsp::find_module(type)), mod(info->create()), out(info->outputs.size()) {
    for (const auto& i : info->inputs) in.push_back(i.def);
    mod->init(rate, cfg);
  }
  float& operator[](const char* name) { return in[static_cast<size_t>(info->input_index(name))]; }
  float at(const char* name) const { return out[static_cast<size_t>(info->output_index(name))]; }
  void step() { mod->process(in.data(), out.data()); }
};

ConfigValue numbers(std::vector<double> v) { return {"", 0.0, std::move(v), false}; }
ConfigValue number(double v) { return {"", v, {}, true}; }
ConfigValue text(std::string s) { return {std::move(s), 0.0, {}, false}; }

// The two ears' impulse responses.
struct Pair { std::vector<float> l, r; };
Pair impulse(Rig& rig, int n = 4096, const char* in = "in") {
  Pair p;
  for (int i = 0; i < n; ++i) {
    rig[in] = i == 0 ? 1.0f : 0.0f;
    rig.step();
    p.l.push_back(rig.at("l"));
    p.r.push_back(rig.at("r"));
  }
  return p;
}
Pair placed(float az, float el, float dist, const Config& cfg = {}) {
  Rig rig("place", cfg);
  rig["az"] = az, rig["el"] = el, rig["dist"] = dist;
  return impulse(rig);
}
double level_db(const std::vector<float>& h, double hz, double rate = kRate) {
  std::complex<double> acc = 0.0;
  for (size_t i = 0; i < h.size(); ++i)
    acc += static_cast<double>(h[i]) * std::polar(1.0, -2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate);
  return 20.0 * std::log10(std::abs(acc) + 1e-12);
}
double energy(const std::vector<float>& h, size_t from = 0) {
  double e = 0.0;
  for (size_t i = from; i < h.size(); ++i) e += static_cast<double>(h[i]) * static_cast<double>(h[i]);
  return e;
}
double to_db(double power) { return 10.0 * std::log10(power + 1e-30); }
// Seconds the left ear lags the right: the slope of the phase between them.
double lag(const Pair& p, double hz) {
  const auto phase = [&](const std::vector<float>& h, double f) {
    std::complex<double> acc = 0.0;
    for (size_t i = 0; i < h.size(); ++i) acc += static_cast<double>(h[i]) * std::polar(1.0, -2.0 * std::numbers::pi * f * static_cast<double>(i) / kRate);
    return acc;
  };
  return -std::arg(phase(p.l, hz) / phase(p.r, hz)) / (2.0 * std::numbers::pi * hz);
}
}  // namespace

TEST_CASE("place: straight ahead is the same in both ears, at about unity") {
  const Pair p = placed(0.0f, 0.0f, 1.0f);
  CHECK(p.l == p.r);
  CHECK(std::abs(to_db(energy(p.l))) < 3.0);
}

TEST_CASE("place: the far ear hears a side source later and duller") {
  const Pair p = placed(90.0f, 0.0f, 1.4f);
  // KEMAR measures 0.70 ms and about 4 dB at 500 Hz.
  CHECK(lag(p, 500.0) == doctest::Approx(0.00070).epsilon(0.2));
  CHECK(level_db(p.r, 500.0) - level_db(p.l, 500.0) == doctest::Approx(4.0).epsilon(0.5));
  CHECK(level_db(p.r, 6000.0) - level_db(p.l, 6000.0) > 12.0);
  const Pair q = placed(-90.0f, 0.0f, 1.4f);  // and the other way round
  CHECK(q.l == p.r);
  CHECK(q.r == p.l);
}

TEST_CASE("place: up close the bass splits between the ears as it does round a head") {
  // Brungart and Rabinowitz: nearly 25 dB at 500 Hz from 12.5 cm, 4 dB at 1 m.
  const auto split = [](float dist, double hz) {
    const Pair p = placed(90.0f, 0.0f, dist);
    return level_db(p.r, hz) - level_db(p.l, hz);
  };
  CHECK(split(0.125f, 500.0) == doctest::Approx(22.0).epsilon(0.15));
  CHECK(split(0.2f, 250.0) > 10.0);
  CHECK(split(0.4f, 250.0) < split(0.2f, 250.0));
  CHECK(split(10.0f, 250.0) < 3.0);
}

TEST_CASE("place: distance costs level past 1 m, and inside it only if asked to") {
  const auto ear = [](float dist, const Config& cfg) { return level_db(placed(90.0f, 0.0f, dist, cfg).r, 200.0); };
  CHECK(ear(4.0f, {}) - ear(1.0f, {}) == doctest::Approx(-12.0).epsilon(0.1));
  CHECK(ear(4.0f, {{"rolloff", number(0.0)}}) - ear(1.0f, {}) == doctest::Approx(0.0).epsilon(0.7).scale(1.0));
  CHECK(std::abs(ear(0.12f, {}) - ear(1.0f, {})) < 1.0);
  CHECK(ear(0.12f, {{"approach", number(1.0)}}) - ear(1.0f, {}) > 20.0);
  Rig near("place");
  near["dist"] = 0.12f, near["az"] = 90.0f, near["in"] = 1.0f;
  for (int i = 0; i < 100; ++i) near.step();
  CHECK(near.at("room") < 0.1f);  // held level: the room falls away instead
}

TEST_CASE("place: a circling source moves without clicks, and any az will do") {
  Rig rig("place");
  float last = 0.0f, jump = 0.0f, peak = 0.0f, before = 0.0f;
  for (int i = 0; i < 96000; ++i) {
    rig["in"] = std::sin(2.0f * std::numbers::pi_v<float> * 200.0f * static_cast<float>(i) / 48000.0f);
    rig["az"] = static_cast<float>(i) * 720.0f / 96000.0f - 900.0f;
    rig["dist"] = 0.3f;
    rig.step();
    const float l = rig.at("l");
    if (i > 200) jump = std::max(jump, std::abs(l - 2.0f * last + before));
    before = last, last = l;
    peak = std::max(peak, std::abs(l));
  }
  // A 200 Hz sine's own second difference is (2 pi 200 / 48000)^2 = 0.00069.
  CHECK(jump < 0.004f * peak);
}

TEST_CASE("place: doppler raises the pitch of what approaches") {
  Rig rig("place", {{"doppler", {"on", 0.0, {}, false}}, {"rolloff", number(0.0)}});
  int crossings = 0;
  float last = 0.0f;
  for (int i = 0; i < 96000; ++i) {
    rig["in"] = std::sin(2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float>(i) / 48000.0f);
    rig["dist"] = 80.0f - 34.3f * static_cast<float>(i) / 48000.0f;  // a tenth of the speed of sound
    rig.step();
    if (i >= 48000) crossings += last <= 0.0f && rig.at("l") > 0.0f;
    last = rig.at("l");
  }
  CHECK(crossings == doctest::Approx(1100).epsilon(0.005));
}

TEST_CASE("place: the same at every rate") {
  for (const double rate : {44100.0, 96000.0}) {
    CAPTURE(rate);
    Rig rig("place", {}, rate);
    rig["az"] = 60.0f, rig["dist"] = 0.5f;
    const Pair a = impulse(rig), b = placed(60.0f, 0.0f, 0.5f);
    for (const double hz : {200.0, 1000.0, 4000.0, 12000.0}) {
      CAPTURE(hz);
      CHECK(level_db(a.l, hz, rate) == doctest::Approx(level_db(b.l, hz)).epsilon(0.01).scale(50.0));
      CHECK(level_db(a.r, hz, rate) == doctest::Approx(level_db(b.r, hz)).epsilon(0.01).scale(50.0));
    }
  }
}

TEST_CASE("place: a head table loads from a WAV, and a wrong one keeps the built-in head") {
  const std::string path = "test-head.wav";
  std::vector<float> t(14 * 36 * 8 * 2, 0.0f);
  for (size_t i = 0; i < t.size(); i += 16) t[i] = 1.0f, t[i + 1] = 0.25f;  // left loud, right quiet, everywhere
  REQUIRE(io::write_wav_f32(path, t.data(), t.size() / 2, 2, 48000));
  Pair p = placed(0.0f, 0.0f, 1.4f, {{"file", text(path)}});
  CHECK(energy(p.r) / energy(p.l) == doctest::Approx(0.0625).epsilon(0.01));
  REQUIRE(io::write_wav_f32(path, t.data(), 100, 2, 48000));
  p = placed(0.0f, 0.0f, 1.0f, {{"file", text(path)}});
  CHECK(p.l == placed(0.0f, 0.0f, 1.0f).l);
  std::remove(path.c_str());
}

TEST_CASE("stage: a dry slot is a place") {
  Rig stage("stage");
  stage["room"] = 0.0f;
  stage["az3"] = -70.0f, stage["dist3"] = 0.4f, stage["el3"] = 20.0f;
  const Pair a = impulse(stage, 2048, "in3"), b = placed(-70.0f, 20.0f, 0.4f);
  for (size_t i = 0; i < 2048; ++i) REQUIRE(a.l[i] == doctest::Approx(b.l[i]).epsilon(1e-5).scale(1.0));
  CHECK(energy(a.r) == doctest::Approx(energy(b.r)));
}

TEST_CASE("stage: width, turn and depth move every source") {
  const auto shot = [](std::function<void(Rig&)> set) {
    Rig s("stage");
    s["room"] = 0.0f;
    set(s);
    return impulse(s, 1024, "in1").r;
  };
  const auto at = [&](float az, float dist) { return shot([=](Rig& s) { s["az1"] = az, s["dist1"] = dist; }); };
  CHECK(shot([](Rig& s) { s["az1"] = 40.0f, s["width"] = 0.5f; }) == at(20.0f, 1.0f));
  CHECK(shot([](Rig& s) { s["az1"] = 40.0f, s["width"] = 0.0f; }) == at(0.0f, 1.0f));
  CHECK(shot([](Rig& s) { s["az1"] = 140.0f, s["width"] = 0.0f; }) == at(180.0f, 1.0f));  // still behind
  CHECK(shot([](Rig& s) { s["az1"] = 40.0f, s["width"] = 9.0f; }) == at(90.0f, 1.0f));
  CHECK(shot([](Rig& s) { s["az1"] = 40.0f, s["turn"] = 90.0f; }) == at(130.0f, 1.0f));
  CHECK(shot([](Rig& s) { s["dist1"] = 2.0f, s["depth"] = 1.5f; }) == at(0.0f, 3.0f));
}

TEST_CASE("stage: the room rings for `decay` and is as loud as a real one") {
  // Critical distance of the default 6 x 8 x 3 m room: 0.057 sqrt(V / RT).
  for (const float decay : {0.3f, 0.8f, 2.0f}) {
    CAPTURE(decay);
    const float rc = 0.057f * std::sqrt(144.0f / decay);
    const auto shot = [&](float room) {
      Rig s("stage");
      s["room"] = room, s["decay"] = decay, s["damp"] = 0.0f, s["dist1"] = rc, s["az1"] = 0.0f;
      return impulse(s, static_cast<int>(kRate * static_cast<double>(decay) * 1.5), "in1");
    };
    const Pair dry = shot(0.0f), both = shot(1.0f);
    std::vector<float> wet;
    for (size_t i = 0; i < dry.l.size(); ++i) wet.push_back(both.l[i] - dry.l[i]), wet.push_back(both.r[i] - dry.r[i]);
    CHECK(std::abs(to_db(energy(wet) / (energy(dry.l) + energy(dry.r)))) < 4.0);
    // Schroeder's integral between -5 and -35 dB, doubled.
    const double all = energy(wet);
    size_t a = 0, b = 0;
    double left = all;
    for (size_t i = 0; i < wet.size(); ++i) {
      left -= static_cast<double>(wet[i]) * static_cast<double>(wet[i]);
      if (a == 0 && left < all * std::pow(10.0, -0.5)) a = i;
      if (b == 0 && left < all * std::pow(10.0, -3.5)) b = i;
    }
    CHECK(static_cast<double>(b - a) / 2.0 / kRate * 2.0 == doctest::Approx(static_cast<double>(decay)).epsilon(0.2));
  }
}

TEST_CASE("stage: a close source is dry and a far one is wet") {
  const auto wetness = [](float dist) {
    Rig dry("stage"), wet("stage");
    dry["room"] = 0.0f, wet["room"] = 1.0f, wet["damp"] = 0.0f;
    dry["dist1"] = wet["dist1"] = dist;
    const Pair a = impulse(dry, 24000, "in1"), b = impulse(wet, 24000, "in1");
    return to_db(energy(b.l) - energy(a.l)) - to_db(energy(a.l));
  };
  CHECK(wetness(0.15f) < -12.0);
  CHECK(wetness(4.0f) > 8.0);
}

TEST_CASE("stage: sleeping slots wake in place, and beds pass straight through") {
  Rig s("stage");
  s["room"] = 0.0f;
  for (int i = 0; i < 48000; ++i) s.step();
  s["az2"] = 90.0f;
  const Pair late = impulse(s, 512, "in2");
  CHECK(energy(late.r) == doctest::Approx(energy(placed(90.0f, 0.0f, 1.0f).r)).epsilon(0.001));
  s["in_l"] = 0.5f, s["in_r"] = -0.25f, s["level"] = 0.5f;
  for (int i = 0; i < 4000; ++i) s.step();
  CHECK(s.at("l") == doctest::Approx(0.25f));
  CHECK(s.at("r") == doctest::Approx(-0.125f));
}

namespace {
double power(const dsp::Speakers::Gains& g) {
  double p = 0.0;
  for (const float v : g) p += static_cast<double>(v) * static_cast<double>(v);
  return p;
}
}  // namespace

TEST_CASE("speakers: a source on a speaker plays from it alone, wherever they are") {
  const std::vector<std::pair<std::vector<double>, std::vector<double>>> layouts = {
      {{-30, 30}, {}}, {{-45, 45, 135, -135}, {}}, {{-30, 30, 0, -110, 110}, {}}, {{10, 95, 200, 290, 340}, {}},
      {{-45, 45, 135, -135, -45, 45, 135, -135}, {0, 0, 0, 0, 40, 40, 40, 40}},
      {{-45, 45, 135, -135, -45, 45, 135, -135}, {-35, -35, -35, -35, 35, 35, 35, 35}}, {{25}, {}}};
  for (const auto& [az, el] : layouts) {
    dsp::Speakers s;
    s.init(az, el);
    CAPTURE(az.size());
    for (size_t i = 0; i < az.size(); ++i) {
      const auto g = s.pan(dsp::direction(static_cast<float>(az[i]), i < el.size() ? static_cast<float>(el[i]) : 0.0f));
      CHECK(g[i] == doctest::Approx(1.0f).epsilon(0.01));
    }
    // Unit power everywhere, and no step as a source sweeps past.
    for (const float height : {0.0f, 20.0f, 60.0f, -50.0f}) {
      CAPTURE(height);
      auto last = s.pan(dsp::direction(0.0f, height));
      for (int a = 1; a <= 720; ++a) {
        const auto g = s.pan(dsp::direction(static_cast<float>(a) * 0.5f, height));
        REQUIRE(power(g) == doctest::Approx(1.0).epsilon(0.001));
        for (size_t c = 0; c < g.size(); ++c) REQUIRE(std::abs(g[c] - last[c]) < 0.08f);
        last = g;
      }
    }
  }
}

TEST_CASE("speakers: a stereo pair pans between its two and keeps the sides on their side") {
  dsp::Speakers s;
  s.init({-30, 30}, {});
  const auto centre = s.pan(dsp::direction(0.0f, 0.0f)), right = s.pan(dsp::direction(90.0f, 0.0f)), behind = s.pan(dsp::direction(180.0f, 0.0f));
  CHECK(centre[0] == doctest::Approx(centre[1]));
  CHECK(right[1] > 0.95f);
  CHECK(behind[0] == doctest::Approx(behind[1]).epsilon(0.01));
}

TEST_CASE("stage: speaker feeds follow the layout, its distances and the bed") {
  Rig s("stage", {{"speakers", numbers({-45, 45, 135, -135})}, {"distances", numbers({2.0, 2.0, 1.0, 2.0})}});
  s["room"] = 0.0f, s["az1"] = 135.0f;
  int first = -1;
  float peak = 0.0f, others = 0.0f;
  for (int i = 0; i < 1000; ++i) {
    s["in1"] = i == 0 ? 1.0f : 0.0f;
    s.step();
    if (first < 0 && std::abs(s.at("ch3")) > 0.1f) first = i;
    peak = std::max(peak, std::abs(s.at("ch3")));
    others = std::max({others, std::abs(s.at("ch1")), std::abs(s.at("ch2")), std::abs(s.at("ch4"))});
  }
  // 1 m nearer: a metre of delay (140 samples) and half the level.
  CHECK(first - dsp::SincLine::kSincLag == doctest::Approx(139).epsilon(0.02));
  CHECK(peak == doctest::Approx(0.5f).epsilon(0.02));
  CHECK(others < 0.01f);
  CHECK(energy({s.at("ch5"), s.at("ch16")}) == 0.0);
}

TEST_CASE("stage: rejects layouts that make no sense") {
  const auto* info = dsp::find_module("stage");
  CHECK(info->validate({}) == "");
  CHECK(info->validate({{"speakers", numbers(std::vector<double>(17, 0.0))}}) != "");
  CHECK(info->validate({{"heights", numbers({10})}}) != "");
  CHECK(info->validate({{"size", numbers({5, 5})}}) != "");
  CHECK(info->validate({{"speakers", numbers({0})}, {"distances", numbers({0})}}) != "");
}

TEST_CASE("stage: a reload carries on where it was") {
  Rig a("stage"), b("stage"), whole("stage");
  const auto feed = [](Rig& r, int i) {
    r["in1"] = std::sin(static_cast<float>(i) * 0.03f);
    r["az1"] = 50.0f;
    r.step();
  };
  for (int i = 0; i < 9600; ++i) feed(a, i), feed(whole, i);
  b.mod->copy_state_from(*a.mod);
  float worst = 0.0f;
  for (int i = 9600; i < 19200; ++i) {
    feed(b, i), feed(whole, i);
    worst = std::max(worst, std::abs(b.at("l") - whole.at("l")));
  }
  CHECK(worst < 1e-3f);
}

TEST_CASE("out: a patch plays as many channels as it cables") {
  const auto engine = [](const std::string& src) {
    auto b = graph::build_patch(src, "test.patch", kRate);
    REQUIRE(b.compiled.ok());
    return engine::Engine(std::move(b.compiled.graph));
  };
  CHECK(engine("0.5 -> out.left").channels() == 2);
  CHECK(engine("0.5 -> out.ch2").channels() == 2);
  engine::Engine e = engine("0.5 -> out.ch[1, 5]\n0.25 -> out.right\n0.5 -> out.level : -1\n");
  CHECK(e.channels() == 5);
  float ch[6][3];
  float* const at[] = {ch[0], ch[1], ch[2], ch[3], ch[4], ch[5]};
  e.process(at, 6, 3);
  CHECK(ch[0][2] == 0.25f);
  CHECK(ch[1][2] == 0.125f);
  CHECK(ch[2][2] == 0.0f);
  CHECK(ch[4][2] == 0.25f);
  CHECK(ch[5][2] == 0.0f);
}

TEST_CASE("wav: more than two channels round-trip through WAVE_FORMAT_EXTENSIBLE") {
  const std::string path = "test-six.wav";
  std::vector<float> s;
  for (int i = 0; i < 60; ++i) s.push_back(static_cast<float>(i) / 60.0f);
  REQUIRE(io::write_wav_f32(path, s.data(), 10, 6, 48000));
  io::WavData w;
  REQUIRE(io::read_wav_f32(path, w));
  CHECK(w.channels == 6);
  CHECK(w.samples == s);
  CHECK(io::wave_channel_mask(6) == 0x3F);
  CHECK(io::wave_channel_mask(5) == 0);
  std::remove(path.c_str());
}

#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
enum In { kGate, kVel, kOpen, kStroke, kVoct, kDecay, kDamp, kAttack };
constexpr const char* kAll[] = {"kick", "snare", "tom", "floor", "hat", "ride", "crash"};

struct DrumRig {
  std::unique_ptr<Module> m;
  double fs;
  float ins[8] = {0.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 1.f};
  float out[1] = {};
  explicit DrumRig(const char* kind, double seed = 1.0, double rate = 48000.0) : fs(rate) {
    const ModuleInfo* info = find_module("drum");
    REQUIRE(info != nullptr);
    m = info->create();
    m->init(rate, {{"kind", {kind, 0.0, {}, false}}, {"seed", {"", seed, {}, true}}});
  }
  std::vector<float> run(double seconds) {
    std::vector<float> y(static_cast<std::size_t>(seconds * fs));
    for (float& v : y) {
      m->process(ins, out);
      v = out[0];
      ins[kGate] = 0.f;
    }
    return y;
  }
  std::vector<float> hit(float vel, double seconds) {
    ins[kVel] = vel;
    ins[kGate] = 1.f;
    return run(seconds);
  }
};

double rms_db(const std::vector<float>& x, std::size_t from = 0, std::size_t to = ~std::size_t{0}) {
  double s = 1e-30;
  to = std::min(to, x.size());
  for (std::size_t i = from; i < to; ++i) s += static_cast<double>(x[i]) * x[i];
  return 10.0 * std::log10(s / static_cast<double>(to - from));
}

float peak(const std::vector<float>& x) {
  float p = 0.f;
  for (float v : x) p = std::max(p, std::abs(v));
  return p;
}

// Energy of the derivative over the energy: rises with brightness.
double brightness(const std::vector<float>& x) {
  double e = 1e-30, d = 0.0;
  for (std::size_t i = 1; i < x.size(); ++i) {
    e += static_cast<double>(x[i]) * x[i];
    d += static_cast<double>(x[i] - x[i - 1]) * (x[i] - x[i - 1]);
  }
  return d / e;
}
// How often it crosses zero after the stroke has passed: follows the pitch.
int crossings(const std::vector<float>& x) {
  int n = 0;
  for (std::size_t i = 4800; i < x.size(); ++i) n += (x[i] > 0.f) != (x[i - 1] > 0.f);
  return n;
}
}  // namespace

TEST_CASE("drum: a full stroke on every drum is loud and stays near full scale") {
  for (const char* kind : kAll) {
    CAPTURE(std::string(kind));
    DrumRig d(kind);
    for (int i = 0; i < 6; ++i) {
      const float p = peak(d.hit(1.f, 0.25));
      CHECK(p > 0.4f);
      CHECK(p < 1.7f);
    }
  }
}

TEST_CASE("drum: velocity sets loudness, and harder is brighter") {
  for (const char* kind : kAll) {
    CAPTURE(std::string(kind));
    double last = -200.0;
    for (float vel : {0.05f, 0.2f, 0.45f, 1.f}) {
      const double db = rms_db(DrumRig(kind).hit(vel, 0.3));
      CHECK(db > last + 4.0);
      last = db;
    }
  }
  for (const char* kind : {"kick", "tom", "floor", "crash"}) {
    CAPTURE(std::string(kind));
    CHECK(brightness(DrumRig(kind).hit(1.f, 0.4)) > brightness(DrumRig(kind).hit(0.25f, 0.4)));
  }
}

TEST_CASE("drum: a hit is equally loud at any rate") {
  for (const char* kind : kAll) {
    CAPTURE(std::string(kind));
    const double ref = rms_db(DrumRig(kind).hit(0.8f, 0.6));
    for (double rate : {44100.0, 96000.0}) {
      CAPTURE(rate);
      CHECK(std::abs(rms_db(DrumRig(kind, 1.0, rate).hit(0.8f, 0.6)) - ref) < 1.5);
    }
  }
}

TEST_CASE("drum: no two hits are alike, and a seed repeats them") {
  for (const char* kind : kAll) {
    CAPTURE(std::string(kind));
    DrumRig a(kind), b(kind), c(kind, 2.0);
    const auto first = a.hit(0.7f, 0.2), second = a.hit(0.7f, 0.2);
    CHECK(first != second);
    CHECK(b.hit(0.7f, 0.2) == first);
    CHECK(b.hit(0.7f, 0.2) == second);
    CHECK(c.hit(0.7f, 0.2) != first);
  }
}

TEST_CASE("drum: a roll builds up on a cymbal and does not cut its ring") {
  DrumRig once("crash"), roll("crash");
  const auto lone = once.hit(0.4f, 1.0);
  for (int i = 0; i < 15; ++i) roll.hit(0.4f, 1.0 / 16);
  CHECK(rms_db(roll.hit(0.4f, 1.0), 9600) > rms_db(lone, 9600) + 4.0);
}

TEST_CASE("drum: the hat rings longer the further it opens, and closing it stops it") {
  double last = -200.0;
  for (float open : {0.f, 0.4f, 1.f}) {
    DrumRig h("hat");
    h.ins[kOpen] = open;
    const double tail = rms_db(h.hit(0.9f, 0.5), 9600);
    CHECK(tail > last + 6.0);
    last = tail;
  }
  DrumRig h("hat");
  h.ins[kOpen] = 1.f;
  h.hit(0.9f, 0.2);
  h.ins[kOpen] = 0.f;
  CHECK(rms_db(h.run(0.3), 4800) < last - 20.0);
}

TEST_CASE("drum: a hand on the cymbal chokes it") {
  DrumRig free("crash"), held("crash");
  free.hit(1.f, 0.1);
  held.hit(1.f, 0.1);
  held.ins[kDamp] = 1.f;
  CHECK(rms_db(held.run(0.5), 9600) < rms_db(free.run(0.5), 9600) - 25.0);
}

TEST_CASE("drum: decay, tuning, attack and stroke do what they say") {
  DrumRig dry("tom"), wet("tom"), high("tom"), soft("snare"), snap("snare"), bow("ride"), bell("ride");
  const auto plain = wet.hit(0.8f, 0.6);
  dry.ins[kDecay] = 0.3f;
  CHECK(rms_db(dry.hit(0.8f, 0.6), 14400) < rms_db(plain, 14400) - 10.0);
  high.ins[kVoct] = 1.f;
  CHECK(crossings(high.hit(0.8f, 0.6)) > 1.6 * crossings(plain));
  soft.ins[kAttack] = 0.f;
  CHECK(brightness(soft.hit(0.8f, 0.01)) < 0.7 * brightness(snap.hit(0.8f, 0.01)));
  bell.ins[kStroke] = 1.f;
  CHECK(brightness(bell.hit(0.8f, 0.5)) < 0.93 * brightness(bow.hit(0.8f, 0.5)));
}

TEST_CASE("drum: hits keep their place to the sample") {
  // Whatever part of a block the gate falls in, the hit sounds as late.
  const auto start = [](int wait) {
    DrumRig d("kick");
    d.run(wait / 48000.0 + 1e-6);
    const auto y = d.hit(1.f, 0.02);
    return std::find_if(y.begin(), y.end(), [](float v) { return std::abs(v) > 1e-3f; }) - y.begin();
  };
  const auto ref = start(0);
  for (int wait : {1, 7, 31, 32, 50}) CHECK(start(wait) == ref);
}

TEST_CASE("drum: silent until struck, at zero velocity, and once it has died") {
  for (const char* kind : kAll) {
    CAPTURE(std::string(kind));
    DrumRig d(kind);
    CHECK(peak(d.run(0.1)) == 0.f);
    CHECK(peak(d.hit(0.f, 0.1)) == 0.f);
    d.ins[kDecay] = 0.2f;
    d.hit(1.f, 6.0);
    CHECK(peak(d.run(0.1)) == 0.f);
  }
}

TEST_CASE("drum: a ringing cymbal survives a hot reload") {
  DrumRig a("ride"), b("ride");
  a.hit(1.f, 0.3);
  b.ins[kVel] = 1.f;
  b.m->copy_state_from(*a.m);
  const double before = rms_db(a.run(0.2)), after = rms_db(b.run(0.2));
  CHECK(std::abs(before - after) < 0.5);
}

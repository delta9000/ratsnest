#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <vector>
#include "dsp/modules.h"
#include "note_measures.h"

// What is the bass's own: its weights, its range, `pick` and `tone`. The
// engine it shares with the guitar (bends, slurs, declick, release) is proved
// in test_guitar.cpp.

using namespace ms::dsp;

namespace {
enum In { kGate, kVoct, kVel, kString, kMute = 8, kPick = 12, kTone };

struct BassRig {
  std::unique_ptr<Module> m;
  double fs;
  float ins[14] = {0.f, 0.f, 0.7f, 0.f, 1.f, 1.f, 1.f, 0.12f, 0.f, 0.f, 0.f, 0.45f, 0.f, 1.f};
  float out[1] = {};
  explicit BassRig(double seed = 1.0, double rate = 48000.0) : fs(rate) {
    const ModuleInfo* info = find_module("bass");
    REQUIRE(info != nullptr);
    REQUIRE(info->inputs.size() == std::size(ins));
    m = info->create();
    m->init(rate, {{"seed", {"", seed, {}, true}}});
  }
  BassRig& set(int input, float value) {
    ins[input] = value;
    return *this;
  }
  BassRig& pluck(int midi, float vel = 0.7f) {
    set(kGate, 0.f).m->process(ins, out);
    return set(kVoct, static_cast<float>(midi - 57) / 12.0f).set(kVel, vel).set(kGate, 1.f);
  }
  std::vector<float> run(double seconds) {
    std::vector<float> y(static_cast<std::size_t>(seconds * fs));
    for (float& v : y) {
      m->process(ins, out);
      v = out[0];
    }
    return y;
  }
};

struct Heard {
  double level = 0.0, highs = 0.0, tail = 0.0;
};
// Plucks vary, so the comparisons are of averages: the first half second's
// level and highs, and the level a little later.
Heard average(int midi, float vel, int input = kTone, float value = 1.f) {
  Heard h;
  constexpr int kTakes = 6;
  for (int take = 1; take <= kTakes; ++take) {
    BassRig r(take);
    r.set(input, value).pluck(midi, vel);
    const auto y = r.run(0.5);
    h.level += rms_db(y) / kTakes;
    h.highs += highs_db(y, 3) / kTakes;
    h.tail += rms_db(r.run(0.2)) / kTakes;
  }
  return h;
}
constexpr int kNotes[] = {28, 33, 40, 47, 55};
}  // namespace

TEST_CASE("bass: notes are in tune at any rate, down to the low E") {
  for (double rate : {44100.0, 48000.0, 96000.0})
    for (int midi : {28, 33, 43, 55}) {
      BassRig r(1.0, rate);
      r.pluck(midi, 0.4f).run(0.3);
      CAPTURE(rate);
      CAPTURE(midi);
      CHECK(std::abs(cents_off(r.run(2.0), hz(midi), rate)) < 6.0);
    }
}

TEST_CASE("bass: a note is equally loud at any rate") {
  const double reference = rms_db(BassRig().pluck(33).run(1.0));
  for (double rate : {44100.0, 96000.0}) CHECK(std::abs(rms_db(BassRig(1.0, rate).pluck(33).run(1.0)) - reference) < 1.5);
}

TEST_CASE("bass: velocity, pick, tone and mute do what they say") {
  for (int midi : kNotes) {
    CAPTURE(midi);
    const Heard plain = average(midi, 0.7f), soft = average(midi, 0.25f), hard = average(midi, 1.f);
    CHECK(hard.highs - soft.highs > hard.level - soft.level + 6.0);  // brighter too
    CHECK(hard.level - soft.level > 4.0);  // the recorded basses differ by 5 to 8
    CHECK(hard.level - soft.level < 25.0);
    CHECK(average(midi, 0.7f, kPick, 1.f).highs > plain.highs + 3.0);
    CHECK(average(midi, 0.7f, kTone, 0.f).highs < plain.highs - 3.0);
    CHECK(average(midi, 0.7f, kMute, 1.f).tail < plain.tail - 6.0);
  }
}

TEST_CASE("bass: the same pitch differs from string to string") {
  const auto on = [](float string) { return BassRig().set(kString, string).pluck(43).run(0.5); };
  CHECK(on(1.f) != on(2.f));
  CHECK(on(0.f) == on(1.f));  // unasked, the lowest place on the neck: the open G
  CHECK(on(4.f) != on(3.f));
}

TEST_CASE("bass: repeated plucks vary, and a seed repeats them") {
  BassRig a;
  const auto first = a.pluck(33).run(0.5);
  CHECK(BassRig().pluck(33).run(0.5) == first);
  CHECK(BassRig(2.0).pluck(33).run(0.5) != first);
  CHECK(a.pluck(33).run(0.5) != first);
}

TEST_CASE("bass: every fret stays under full scale, whatever the hands do") {
  for (float pick : {0.f, 1.f})
    for (float mute : {0.f, 1.f}) {
      BassRig r;
      r.set(kPick, pick).set(kMute, mute);
      for (int midi = 16; midi < 80; ++midi)
        for (float v : r.pluck(midi, 1.f).run(0.1)) REQUIRE(std::abs(v) < 1.0f);
    }
}

TEST_CASE("bass: silent until plucked and once a note has died") {
  BassRig r;
  for (float v : r.run(0.1)) REQUIRE(v == 0.0f);
  r.pluck(28).run(0.2);
  r.set(kGate, 0.f).run(1.5);
  for (float v : r.run(0.1)) REQUIRE(v == 0.0f);
}

TEST_CASE("bass: a ringing note survives a hot reload") {
  BassRig a, b;
  a.set(kPick, 0.5f).set(kTone, 0.3f).pluck(35).run(0.2);
  b.m->copy_state_from(*a.m);
  std::copy(std::begin(a.ins), std::end(a.ins), std::begin(b.ins));
  CHECK(a.run(0.2) == b.run(0.2));
}

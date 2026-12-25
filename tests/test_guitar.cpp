#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
enum In { kGate, kVoct, kVel, kString, kDecay, kBody, kNoise, kRelease, kMute, kBend, kVibrato, kGlide };

struct GuitarRig {
  std::unique_ptr<Module> m;
  double fs;
  float ins[12] = {0.f, 0.f, 0.7f, 0.f, 1.f, 1.f, 1.f, 0.12f, 0.f, 0.f, 0.f, 0.45f};
  float out[1] = {};
  explicit GuitarRig(const char* strings = "nylon", double seed = 1.0, double rate = 48000.0) : fs(rate) {
    const ModuleInfo* info = find_module("guitar");
    REQUIRE(info != nullptr);
    m = info->create();
    m->init(rate, {{"strings", {strings, 0.0, {}, false}}, {"seed", {"", seed, {}, true}}});
  }
  void pluck(int midi, float vel = 0.7f) {
    ins[kGate] = 0.f;
    m->process(ins, out);
    ins[kVoct] = static_cast<float>(midi - 57) / 12.0f;
    ins[kVel] = vel;
    ins[kGate] = 1.f;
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

double rms_db(const std::vector<float>& x) {
  double s = 0.0;
  for (float v : x) s += static_cast<double>(v) * v;
  return 10.0 * std::log10(s / static_cast<double>(x.size()) + 1e-30);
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

// Hann-windowed level at f.
double level_at(const std::vector<float>& x, double f, double fs) {
  double re = 0.0, im = 0.0;
  const double w = 2.0 * std::numbers::pi * f / fs, n = static_cast<double>(x.size());
  for (std::size_t i = 0; i < x.size(); ++i) {
    const double t = static_cast<double>(i);
    const double v = (0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * t / n)) * x[i];
    re += v * std::cos(w * t);
    im -= v * std::sin(w * t);
  }
  return std::hypot(re, im) / n;
}

double hz(int midi) { return 440.0 * std::exp2((midi - 69) / 12.0); }

// Cents from f to the strongest frequency near it.
double cents_off(const std::vector<float>& x, double f, double fs) {
  double best = 0.0, top = -1.0;
  for (double c = -30.0; c <= 30.0; c += 0.5) {
    const double l = level_at(x, f * std::exp2(c / 1200.0), fs);
    if (l > top) {
      top = l;
      best = c;
    }
  }
  return best;
}
}  // namespace

TEST_CASE("guitar: notes are in tune on every guitar at any rate") {
  for (const char* strings : {"nylon", "steel", "electric"})
    for (double rate : {44100.0, 48000.0, 96000.0})
      for (int midi : {40, 57, 76}) {
        GuitarRig r(strings, 1.0, rate);
        r.pluck(midi, 0.4f);
        r.run(0.3);
        CAPTURE(strings);
        CAPTURE(rate);
        CAPTURE(midi);
        CHECK(std::abs(cents_off(r.run(1.0), hz(midi), rate)) < 4.0);
      }
}

TEST_CASE("guitar: a note is equally loud at any rate") {
  for (const char* strings : {"nylon", "steel", "electric"}) {
    GuitarRig a(strings), b(strings, 1.0, 96000.0);
    a.pluck(52);
    b.pluck(52);
    CAPTURE(strings);
    CHECK(std::abs(rms_db(a.run(1.0)) - rms_db(b.run(1.0))) < 1.5);
  }
}

TEST_CASE("guitar: harder plucks are louder and brighter") {
  for (const char* strings : {"nylon", "steel", "electric"})
    for (int midi : {40, 52, 64}) {
      double soft = 0.0, hard = 0.0, soft_db = 0.0, hard_db = 0.0;
      for (int take = 0; take < 6; ++take) {  // plucks vary, so compare averages
        GuitarRig a(strings, take + 1), b(strings, take + 1);
        a.pluck(midi, 0.25f);
        b.pluck(midi, 1.0f);
        const auto x = a.run(0.5), y = b.run(0.5);
        soft += brightness(x);
        hard += brightness(y);
        soft_db += rms_db(x) / 6.0;
        hard_db += rms_db(y) / 6.0;
      }
      CAPTURE(strings);
      CAPTURE(midi);
      CHECK(hard > soft);
      CHECK(hard_db - soft_db > 10.0);
      CHECK(hard_db - soft_db < 25.0);
    }
}

TEST_CASE("guitar: steel is brighter than nylon") {
  double nylon = 0.0, steel = 0.0;
  for (int midi : {40, 47, 54, 61, 68}) {
    GuitarRig a("nylon"), b("steel");
    a.pluck(midi);
    b.pluck(midi);
    nylon += brightness(a.run(0.5));
    steel += brightness(b.run(0.5));
  }
  CHECK(steel > 1.5 * nylon);
}

TEST_CASE("guitar: a palm mutes the string, more the harder it rests") {
  for (const char* strings : {"nylon", "steel", "electric"})
    for (int midi : {40, 50, 59, 67}) {
      double tail = 1e9, open_highs = 1e9;
      for (float mute : {0.f, 0.5f, 1.f}) {
        double t = 0.0, highs = 0.0;
        for (int take = 1; take <= 4; ++take) {  // plucks vary, so compare averages
          GuitarRig r(strings, take);
          r.ins[kMute] = mute;
          r.pluck(midi);
          r.run(0.05);
          auto y = r.run(0.1);
          for (int twice = 0; twice < 2; ++twice)  // each difference tilts the spectrum 6 dB an octave
            for (std::size_t i = y.size() - 1; i > 0; --i) y[i] -= y[i - 1];
          highs += rms_db({y.begin() + 2, y.end()}) / 4.0;
          r.run(0.25);
          t += rms_db(r.run(0.1)) / 4.0;
        }
        CAPTURE(strings);
        CAPTURE(midi);
        CAPTURE(mute);
        CHECK(t < tail - 1.0);
        // The recorded low E keeps its pick edge under the palm; the rest darken.
        if (mute > 0.f && midi > 40) CHECK(highs < open_highs - 3.0);
        tail = t;
        if (mute == 0.f) open_highs = highs;
      }
    }
}

TEST_CASE("guitar: the same pitch differs from string to string") {
  GuitarRig b, g, automatic;
  b.ins[kString] = 2.f;
  g.ins[kString] = 3.f;
  for (GuitarRig* r : {&b, &g, &automatic}) r->pluck(59);
  const auto open_b = b.run(0.5), fourth_fret = g.run(0.5);
  CHECK(open_b != fourth_fret);
  CHECK(automatic.run(0.5) == open_b);  // unasked, the lowest place on the neck
}

TEST_CASE("guitar: repeated plucks vary, and a seed repeats them") {
  GuitarRig a, b, other("nylon", 2.0);
  for (GuitarRig* r : {&a, &b, &other}) r->pluck(52);
  const auto first = a.run(0.5);
  CHECK(b.run(0.5) == first);
  CHECK(other.run(0.5) != first);
  a.pluck(52);
  CHECK(a.run(0.5) != first);
}

TEST_CASE("guitar: strings that share a seed do not share their pluck noise") {
  // The noise alone: a pluck with it, less the same pluck without.
  const auto noise = [](int midi) {
    GuitarRig on, off;
    off.ins[kNoise] = 0.f;
    on.pluck(midi);
    off.pluck(midi);
    auto y = on.run(0.05);
    const auto z = off.run(0.05);
    for (std::size_t i = 0; i < y.size(); ++i) y[i] -= z[i];
    return y;
  };
  const auto a = noise(40), b = noise(64);
  double ab = 0.0, aa = 0.0, bb = 0.0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    ab += static_cast<double>(a[i]) * b[i];
    aa += static_cast<double>(a[i]) * a[i];
    bb += static_cast<double>(b[i]) * b[i];
  }
  CHECK(std::abs(ab) < 0.3 * std::sqrt(aa * bb));
}

TEST_CASE("guitar: letting go damps the string within the release time") {
  GuitarRig held, damped, slow;
  slow.ins[kRelease] = 2.f;
  for (GuitarRig* r : {&held, &damped, &slow}) {
    r->pluck(45);
    r->run(0.5);
  }
  damped.ins[kGate] = slow.ins[kGate] = 0.f;
  for (GuitarRig* r : {&held, &damped, &slow}) r->run(0.12);
  const double ringing = rms_db(held.run(0.1));
  CHECK(rms_db(damped.run(0.1)) < ringing - 50.0);
  CHECK(rms_db(slow.run(0.1)) > ringing - 12.0);
}

TEST_CASE("guitar: a bend carries the ringing string; a slur plucks again") {
  GuitarRig bent, still;
  for (GuitarRig* r : {&bent, &still}) {
    r->pluck(64);
    r->run(0.5);
  }
  for (int i = 0; i < 12000; ++i) {  // a whole tone up over a quarter second
    bent.ins[kVoct] += (2.0f / 12.0f) / 12000.0f;
    bent.m->process(bent.ins, bent.out);
    still.m->process(still.ins, still.out);
  }
  const auto up = bent.run(0.6), flat = still.run(0.6);
  CHECK(std::abs(cents_off(up, hz(66), 48000.0)) < 4.0);
  CHECK(rms_db(up) < rms_db(flat) + 6.0);
  const double before = rms_db(bent.run(0.1));
  bent.ins[kVoct] += 3.0f / 12.0f;
  CHECK(rms_db(bent.run(0.1)) > before + 6.0);
}

TEST_CASE("guitar: a bend eases to its pitch, and is there at once when set with the note") {
  GuitarRig r("electric");
  r.pluck(64);
  r.run(0.3);
  r.ins[kBend] = 2.f;
  r.run(0.1);
  const auto early = r.run(0.05);
  CHECK(level_at(early, hz(64), 48000.0) > level_at(early, hz(66), 48000.0));  // on its way
  r.run(0.75);
  CHECK(std::abs(cents_off(r.run(0.4), hz(66), 48000.0)) < 5.0);
  r.pluck(62);  // bent before it is plucked
  r.run(0.05);
  CHECK(std::abs(cents_off(r.run(0.4), hz(64), 48000.0)) < 5.0);
}

TEST_CASE("guitar: vibrato pulls a string up from its fret, and lets a bent one down") {
  for (float bend : {0.f, 2.f}) {
    GuitarRig r("electric");
    r.ins[kBend] = bend;
    r.ins[kVibrato] = 60.f;
    r.pluck(64);
    r.run(0.2);
    double centre = 0.0;
    for (int i = 0; i < 4; ++i) centre += cents_off(r.run(1.0 / 4.1), hz(64 + static_cast<int>(bend)), 48000.0) / 4.0;
    CAPTURE(bend);
    CHECK((bend > 0.f ? -centre : centre) > 5.0);
  }
}

TEST_CASE("guitar: plucking over a ringing note does not click") {
  GuitarRig r;
  r.pluck(40, 1.0f);
  const float last = r.run(0.3).back();
  r.pluck(64, 0.2f);
  const auto y = r.run(0.01);
  CHECK(std::abs(y[0] - last) < 0.03f);
  for (std::size_t i = 1; i < y.size(); ++i) CHECK(std::abs(y[i] - y[i - 1]) < 0.08f);
}

TEST_CASE("guitar: every fret stays under full scale, alone and hammered") {
  for (const char* strings : {"nylon", "steel", "electric"}) {
    GuitarRig r(strings);
    for (int midi = 28; midi < 100; ++midi) {
      r.pluck(midi, 1.0f);
      for (float v : r.run(0.05)) REQUIRE(std::abs(v) < 1.0f);
    }
  }
}

TEST_CASE("guitar: silent until plucked, at zero velocity, and once a note has died") {
  GuitarRig r;
  for (float v : r.run(0.1)) REQUIRE(v == 0.0f);
  r.pluck(52, 0.0f);
  for (float v : r.run(0.1)) REQUIRE(v == 0.0f);
  r.pluck(64);
  r.run(0.2);
  r.ins[kGate] = 0.f;
  r.run(1.0);
  for (float v : r.run(0.1)) REQUIRE(v == 0.0f);
}

TEST_CASE("guitar: a ringing note survives a hot reload") {
  GuitarRig a, b;
  a.pluck(55);
  a.run(0.2);
  b.m->copy_state_from(*a.m);
  std::copy(std::begin(a.ins), std::end(a.ins), std::begin(b.ins));
  CHECK(a.run(0.2) == b.run(0.2));
}

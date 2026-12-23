#include <doctest/doctest.h>
#include <cmath>
#include <numbers>
#include <vector>
#include "dsp/bandlimited_osc.h"
#include "dsp/modules.h"

using namespace ms::dsp;

namespace {
// Render n samples of a vco with fixed inputs.
std::vector<float> render(const char* wave, float freq, float v_oct, size_t n,
                          double rate = 48000.0) {
  const ModuleInfo* info = find_module("vco");
  REQUIRE(info != nullptr);
  auto m = info->create();
  Config cfg;
  cfg.push_back({"wave", ConfigValue{wave, 0, {}, false}});
  m->init(rate, cfg);
  std::vector<float> out(n);
  float ins[7] = {freq, v_oct, 0.f, 0.5f, 0.f, 0.f};
  float o[1];
  for (size_t i = 0; i < n; ++i) { m->process(ins, o); out[i] = o[0]; }
  return out;
}

// Goertzel magnitude at frequency f.
double goertzel(const std::vector<float>& x, double f, double rate) {
  const double w = 2.0 * std::numbers::pi * f / rate;
  const double c = 2.0 * std::cos(w);
  double s0 = 0, s1 = 0, s2 = 0;
  for (float v : x) { s0 = v + c * s1 - s2; s2 = s1; s1 = s0; }
  return std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) /
         (static_cast<double>(x.size()) / 2.0);
}

// Error against the ideal Nyquist-limited Fourier series. Aliases of a
// coherent oscillator can fold onto legitimate harmonic bins, so measuring
// only non-harmonic bins misses them; a full reference waveform does not.
double bandlimited_error_db(const std::vector<float>& x, int fundamental,
                            bool triangle, double rate = 48000.0) {
  std::vector<double> reference(x.size(), 0.0);
  const int max_h = static_cast<int>(std::ceil(0.5 * rate)) / fundamental - 1;
  for (size_t i = 0; i < x.size(); ++i) {
    const double phase = std::fmod(
        static_cast<double>(i + 1) * static_cast<double>(fundamental) / rate, 1.0);
    if (triangle) {
      for (int h = 1; h <= max_h; h += 2)
        reference[i] += (8.0 / (std::numbers::pi * std::numbers::pi)) *
                        std::cos(2.0 * std::numbers::pi * h * phase) /
                        static_cast<double>(h * h);
    } else {
      for (int h = 1; h <= max_h; ++h)
        reference[i] -= (2.0 / std::numbers::pi) *
                        std::sin(2.0 * std::numbers::pi * h * phase) /
                        static_cast<double>(h);
    }
  }

  double signal = 0.0, error = 0.0;
  for (size_t i = 0; i < x.size(); ++i) {
    signal += reference[i] * reference[i];
    const double e = static_cast<double>(x[i]) - reference[i];
    error += e * e;
  }
  return 10.0 * std::log10(std::max(error / signal, 1e-20));
}
}  // namespace

TEST_CASE("sine frequency is accurate (zero crossings)") {
  auto x = render("sine", 100.0f, 0.0f, 48000);
  int crossings = 0;
  for (size_t i = 1; i < x.size(); ++i)
    if (x[i - 1] < 0.0f && x[i] >= 0.0f) ++crossings;
  CHECK(crossings == 100);
}

TEST_CASE("v_oct shifts by octaves") {
  auto x = render("sine", 100.0f, 1.0f, 48000);
  int crossings = 0;
  for (size_t i = 1; i < x.size(); ++i)
    if (x[i - 1] < 0.0f && x[i] >= 0.0f) ++crossings;
  CHECK(crossings == 200);
}

TEST_CASE("saw amplitude within convention") {
  auto x = render("saw", 110.0f, 0.0f, 4800);
  float mn = 1e9f, mx = -1e9f;
  for (float v : x) { mn = std::min(mn, v); mx = std::max(mx, v); }
  // A consistently scaled Fourier saw retains the ideal waveform's bounded
  // Gibbs overshoot instead of changing gain at every table boundary.
  CHECK(mx <= 1.2f);
  CHECK(mn >= -1.2f);
  CHECK(mx > 0.8f);
  CHECK(mn < -0.8f);
}

TEST_CASE("band-limited saw suppresses aliasing") {
  // 5000 Hz saw at 48k: harmonic 5 (25 kHz) aliases to 23 kHz.
  auto x = render("saw", 5000.0f, 0.0f, 1 << 15);
  double fundamental = goertzel(x, 5000.0, 48000.0);
  double alias = goertzel(x, 23000.0, 48000.0);
  // The selected Fourier table contains no partial at or above Nyquist.
  CHECK(20.0 * std::log10(alias / fundamental) < -60.0);
}

TEST_CASE("saw fundamental level is stable across table boundaries") {
  const auto two_harmonics = render("saw", 8000.0f, 0.0f, 48000);
  const auto one_harmonic = render("saw", 12000.0f, 0.0f, 48000);
  const double a = goertzel(two_harmonics, 8000.0, 48000.0);
  const double b = goertzel(one_harmonic, 12000.0, 48000.0);
  CHECK(a == doctest::Approx(b).epsilon(0.01));
}

TEST_CASE("saw morphs continuously when a harmonic becomes available") {
  const auto& bank = BandlimitedOsc::instance();
  constexpr float phase = 0.125f;
  const float below_boundary = bank.saw(phase, 11999.0f, 48000.0f);
  const float above_boundary = bank.saw(phase, 12001.0f, 48000.0f);
  CHECK(std::abs(below_boundary - above_boundary) < 0.001f);
}

TEST_CASE("lowest saw table does not fold harmonics above table Nyquist") {
  constexpr int n = 2048;
  // Harmonics above 1023 fold onto ordinary table bins when they are summed
  // into a 2048-point table. Bin 500 exposes that contamination directly.
  constexpr int bin = 500;
  std::vector<float> table(n);
  const auto& bank = BandlimitedOsc::instance();
  for (int i = 0; i < n; ++i)
    table[static_cast<std::size_t>(i)] =
        bank.saw(static_cast<float>(i) / static_cast<float>(n), 0.0f, 48000.0f);
  const double expected = 2.0 / (std::numbers::pi * static_cast<double>(bin));
  const double measured =
      goertzel(table, static_cast<double>(bin), static_cast<double>(n));
  CHECK(measured / expected == doctest::Approx(1.0).epsilon(0.01));
}

TEST_CASE("saw matches band-limited reference across the high register") {
  for (int f : {1000, 4000, 8000}) {
    CAPTURE(f);
    const auto x = render("saw", static_cast<float>(f), 0.0f, 48000);
    CHECK(bandlimited_error_db(x, f, false) < -60.0);
  }
}

TEST_CASE("triangle matches band-limited reference across the high register") {
  for (int f : {1000, 4000, 8000}) {
    CAPTURE(f);
    const auto x = render("tri", static_cast<float>(f), 0.0f, 48000);
    CHECK(bandlimited_error_db(x, f, true) < -70.0);
  }
}

TEST_CASE("band-limited pulse preserves width DC and signal convention") {
  const ModuleInfo* info = find_module("vco");
  REQUIRE(info != nullptr);
  for (float pw : {0.05f, 0.10f, 0.25f, 0.5f, 0.75f, 0.90f, 0.95f}) {
    CAPTURE(pw);
    auto m = info->create();
    Config cfg;
    cfg.push_back({"wave", ConfigValue{"pulse", 0, {}, false}});
    m->init(48000.0, cfg);
    float ins[7] = {1000.f, 0.f, 0.f, pw, 0.f, 0.f, 0.f};
    float out[1]{};
    double mean = 0.0;
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 48000; ++i) {
      m->process(ins, out);
      REQUIRE(std::isfinite(out[0]));
      mean += out[0];
      lo = std::min(lo, out[0]);
      hi = std::max(hi, out[0]);
    }
    mean /= 48000.0;
    CHECK(mean == doctest::Approx(2.0f * pw - 1.0f).epsilon(0.01));
    // A truly band-limited step has bounded Gibbs ringing. Do not hard-clip
    // it back to nominal +/-1: that would recreate the aliases we removed.
    CHECK(lo >= -1.3f);
    CHECK(hi <= 1.3f);
    CHECK(lo < -0.5f);
    CHECK(hi > 0.5f);
  }
}

TEST_CASE("sync restarts the cycle wherever the slave was") {
  // Two saws synced at different points of their cycles agree exactly once
  // the restart's minBLEP has settled (32 samples).
  const ModuleInfo* info = find_module("vco");
  Config cfg;
  cfg.push_back({"wave", ConfigValue{"saw", 0, {}, false}});
  auto a = info->create();
  auto b = info->create();
  a->init(48000.0, cfg);
  b->init(48000.0, cfg);
  float ins[7] = {100.f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f};
  float oa[1], ob[1];
  for (int i = 0; i < 100; ++i) a->process(ins, oa);
  ins[5] = 1.0f;  // sync rising edge, on a's 101st sample and b's first
  a->process(ins, oa);
  b->process(ins, ob);
  CHECK(oa[0] != doctest::Approx(ob[0]));  // the BLEP still differs
  for (int i = 0; i < 40; ++i) {
    a->process(ins, oa);
    b->process(ins, ob);
  }
  CHECK(oa[0] == ob[0]);
  CHECK(oa[0] == doctest::Approx(-1.0f + 2.0f * 40.5f * 100.0f / 48000.0f).epsilon(1e-4));
}

TEST_CASE("hard sync is band-limited and keeps sub-sample timing") {
  // A 1712 Hz saw synced to a 440 Hz sine: the output is periodic at 440 Hz,
  // so all energy off its harmonics is aliasing. A bare phase reset left
  // -15 dB of it; the minBLEP restart at the interpolated edge time, -62 dB.
  const ModuleInfo* info = find_module("vco");
  Config sine, saw;
  sine.push_back({"wave", ConfigValue{"sine", 0, {}, false}});
  saw.push_back({"wave", ConfigValue{"saw", 0, {}, false}});
  auto m = info->create();
  auto s = info->create();
  m->init(48000.0, sine);
  s->init(48000.0, saw);
  float mi[7] = {440.f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f};
  float si[7] = {1712.f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f};
  constexpr int n = 48000;
  std::vector<float> x(n);
  float mo[1], so[1];
  for (int i = 0; i < 2 * n; ++i) {
    m->process(mi, mo);
    si[5] = mo[0];
    s->process(si, so);
    if (i >= n) x[static_cast<size_t>(i - n)] = so[0];
  }
  // Energy at the 440 Hz harmonics vs total, Goertzel per harmonic over
  // exactly 440 cycles (one second): harmonic bins are exact.
  double total = 0.0, mean = 0.0;
  for (float v : x) total += double(v) * v, mean += v;
  mean /= n;
  total -= n * mean * mean;  // DC is neither harmonic nor alias
  double harm = 0.0;
  for (int k = 1; k * 440 < 24000; ++k) {
    const double w = 2.0 * std::numbers::pi * k * 440.0 / 48000.0;
    double re = 0.0, im = 0.0;
    for (int i = 0; i < n; ++i) {
      re += x[static_cast<size_t>(i)] * std::cos(w * i);
      im -= x[static_cast<size_t>(i)] * std::sin(w * i);
    }
    harm += 2.0 * (re * re + im * im) / n;
  }
  const double alias_db = 10.0 * std::log10(std::max(1e-30, (total - harm) / total));
  CHECK(alias_db < -55.0);
}

TEST_CASE("band-limited vco survives hostile inputs and recovers") {
  const ModuleInfo* info = find_module("vco");
  REQUIRE(info != nullptr);
  auto m = info->create();
  Config cfg;
  cfg.push_back({"wave", ConfigValue{"saw", 0, {}, false}});
  m->init(48000.0, cfg);
  float hostile[7] = {NAN, NAN, NAN, NAN, NAN, NAN, NAN};
  float out[1]{};
  m->process(hostile, out);
  CHECK(std::isfinite(out[0]));

  float valid[7] = {440.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f};
  bool audible = false;
  for (int i = 0; i < 128; ++i) {
    m->process(valid, out);
    REQUIRE(std::isfinite(out[0]));
    audible = audible || std::abs(out[0]) > 0.1f;
  }
  CHECK(audible);
}

TEST_CASE("vco phase is an offset in cycles including when stopped") {
  const auto* info = find_module("vco");
  auto m = info->create();
  m->init(48000, {});
  float ins[7] = {0,0,0,0.5f,0,0,0.25f}, out[1];
  m->process(ins, out);
  CHECK(out[0] == doctest::Approx(1.0f));
  ins[6] = -0.25f;
  m->process(ins, out);
  CHECK(out[0] == doctest::Approx(-1.0f));
}

TEST_CASE("vco fm is through-zero: the sidebands are phase modulation's") {
  // f(t) = fc (1 + D cos wt) integrates to index D fc / fm, so the line at
  // |fc + n fm| has level |J_n|. At 0 Hz a clamped oscillator stops instead,
  // which raises the mean frequency and puts energy off these values.
  auto m = find_module("vco")->create();
  m->init(48000.0, {});
  constexpr double fc = 1000.0, fm = 300.0, depth = 2.5;
  std::vector<float> x(48000);
  float ins[7] = {1000.f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f};
  for (size_t i = 0; i < x.size(); ++i) {
    // Half a sample early: the module integrates by rectangles.
    ins[2] = static_cast<float>(depth * std::cos(2.0 * std::numbers::pi * fm *
                                                 (static_cast<double>(i) + 0.5) / 48000.0));
    m->process(ins, &x[i]);
  }
  double mean = 0.0, worst = 0.0;
  for (float v : x) {
    mean += static_cast<double>(v) / 48000.0;
    CHECK(std::abs(v) <= 1.0f);
  }
  for (int n = -14; n <= 14; ++n) {
    const double want = std::cyl_bessel_j(static_cast<double>(std::abs(n)), depth * fc / fm);
    worst = std::max(worst, std::abs(goertzel(x, std::abs(fc + n * fm), 48000.0) - std::abs(want)));
  }
  CHECK(worst < 2e-3);
  CHECK(std::abs(mean) < 1e-4);
}

TEST_CASE("vco runs every wave backwards at a negative frequency") {
  // fm = -2 makes 1000 Hz into -1000 Hz: the time reverse of the wave.
  for (const char* wave : {"sine", "tri", "saw", "pulse"}) {
    CAPTURE(wave);
    auto a = find_module("vco")->create(), b = find_module("vco")->create();
    const Config cfg{{"wave", ConfigValue{wave, 0, {}, false}}};
    a->init(48000.0, cfg);
    b->init(48000.0, cfg);
    const float fwd[7] = {1000.f, 0.f, 0.f, 0.3f, 0.f, 0.f, 0.f};
    const float back[7] = {1000.f, 0.f, -2.f, 0.3f, 0.f, 0.f, 0.f};
    float x[96], y[96];
    for (float& v : x) a->process(fwd, &v);
    for (float& v : y) b->process(back, &v);
    // Phase k/48 forwards is phase (48 - k)/48 backwards.
    for (int k = 1; k < 48; ++k) CHECK(y[k - 1] == doctest::Approx(x[47 - k]).epsilon(1e-3));
  }
}

TEST_CASE("hard sync is band-limited in reverse too") {
  // A slave at -1712 Hz synced at 440 Hz: periodic at 440 Hz, so energy off
  // its harmonics is aliasing. A saw's reverse is the negated saw, so this
  // must do as well as the forward case and mirror it.
  auto run = [](const char* wave, float fm, float phase) {
    auto m = find_module("vco")->create(), s = find_module("vco")->create();
    m->init(48000.0, {});
    s->init(48000.0, {{"wave", ConfigValue{wave, 0, {}, false}}});
    float mi[7] = {440.f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f};
    float si[7] = {1712.f, 0.f, fm, 0.5f, 0.f, 0.f, phase};
    std::vector<float> x;
    float v;
    for (int i = 0; i < 96000; ++i) {
      m->process(mi, &si[5]);
      s->process(si, &v);
      REQUIRE(std::abs(v) < 3.0f);
      if (i >= 48000) x.push_back(v);
    }
    return x;
  };
  auto alias_db = [](const std::vector<float>& x) {
    double total = 0.0, mean = 0.0, harm = 0.0;
    for (float v : x) total += double(v) * v, mean += v;
    total = total / 48000.0 - mean * mean / 48000.0 / 48000.0;
    for (int k = 1; k * 440 < 24000; ++k) harm += 0.5 * std::pow(goertzel(x, k * 440.0, 48000.0), 2);
    return 10.0 * std::log10(std::max(1e-30, (total - harm) / total));
  };
  const auto fwd = run("saw", 0.f, 0.f), back = run("saw", -2.f, 0.f);
  CHECK(alias_db(back) < -55.0);
  CHECK(alias_db(run("pulse", -2.f, 0.f)) < -55.0);
  for (size_t i = 0; i < 2000; ++i) REQUIRE(back[i] == doctest::Approx(-fwd[i]).epsilon(1e-2));
}

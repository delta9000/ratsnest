#pragma once
#include <array>
#include <cmath>
#include <cstddef>

// 4x oversampling by two polyphase IIR half-band stages: each half-band is
// two chains of first-order allpasses (in the low-rate domain), one per
// phase, so a stage costs one multiply per coefficient per input sample.
// Coefficients by tools/design_halfband.py (elliptic half-band closed form,
// Valenzuela & Constantinides 1983, as in de Soras's hiir; WTFPL). See
// docs/attribution.md.

namespace ms::dsp {
namespace halfband {

// Stage 1 (1x <-> 2x): 8 coefficients, transition 0.04: flat to 0.23 of the
// 2x rate (22 kHz at 48k, 20.3 kHz at 44.1k), -99 dB past 0.27.
inline constexpr std::array<float, 8> kStage1{
    0.040633461f, 0.150505129f, 0.300757056f, 0.460774505f,
    0.609524315f, 0.738503841f, 0.849223810f, 0.949742784f};
// Stage 2 (2x <-> 4x): 4 coefficients, transition 0.27: flat to 0.115 of
// the 4x rate, -124 dB past 0.385 (the image of 22 kHz).
inline constexpr std::array<float, 4> kStage2{
    0.040341223f, 0.163791932f, 0.382821593f, 0.738750125f};

// One phase's allpass chain: the even (path 0) or odd (path 1) coefficients.
template <const auto& C, std::size_t Path>
class Chain {
 public:
  float run(float x) {
    for (std::size_t i = 0; i < kN; ++i) {
      const float a = C[2 * i + Path];
      const float y = a * x + s_[i];
      s_[i] = x - a * y;
      if (std::abs(s_[i]) < 1e-20f) s_[i] = 0.0f;  // flush denormals
      x = y;
    }
    return x;
  }

 private:
  static constexpr std::size_t kN = C.size() / 2;
  std::array<float, kN> s_{};
};

// H(z) = (A0(z^2) + z^-1 A1(z^2)) / 2.
template <const auto& C>
class Stage {
 public:
  // 1 sample in -> 2 out (gain 2 restores the zero-stuffed level).
  void up(float x, float& y0, float& y1) {
    y0 = up0_.run(x);
    y1 = up1_.run(x);
  }
  // 2 samples in -> 1 out.
  float down(float x0, float x1) {
    const float v = 0.5f * (dn0_.run(x0) + dn1_.run(odd_));
    odd_ = x1;
    return v;
  }

 private:
  Chain<C, 0> up0_, dn0_;
  Chain<C, 1> up1_, dn1_;
  float odd_ = 0.0f;
};

}  // namespace halfband

// Runs `shape` at 4x on each sample's four oversampled values and returns
// the decimated result. Linear shapes pass flat to 20 kHz; whatever the
// shape adds between 22 kHz and the 4x Nyquist is removed before it folds.
class Oversampler4x {
 public:
  template <typename Shape>
  float process(float x, Shape&& shape) {
    float a, b, u[4];
    s1_up_.up(x, a, b);
    s2_up_.up(a, u[0], u[1]);  // one stage, fed the 2x stream in order
    s2_up_.up(b, u[2], u[3]);
    for (float& v : u) v = shape(v);
    const float lo = s2_dn_.down(u[0], u[1]);
    const float hi = s2_dn_.down(u[2], u[3]);
    return s1_dn_.down(lo, hi);
  }

  void reset() { *this = Oversampler4x{}; }

 private:
  halfband::Stage<halfband::kStage1> s1_up_, s1_dn_;
  halfband::Stage<halfband::kStage2> s2_up_, s2_dn_;
};

}  // namespace ms::dsp

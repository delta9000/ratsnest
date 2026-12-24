#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ms::engine {

// Physical device boundary only; graph processing and float WAVs keep headroom.
inline float clamp_device_sample(float x) {
  if (!std::isfinite(x)) return 0.0f;
  return std::clamp(x, -1.0f, 1.0f);
}

inline void clamp_device_buffer(float* channel, std::size_t frames) {
  for (std::size_t i = 0; i < frames; ++i) channel[i] = clamp_device_sample(channel[i]);
}

}  // namespace ms::engine

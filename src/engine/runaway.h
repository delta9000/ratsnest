#pragma once
#include <string>
#include "engine/engine.h"

namespace ms::engine {

// Offline watch on the mix for a signal that has run away. The limit is
// +40 dBFS: a merely hot mix is tens of dB below it, while a feedback loop
// with gain above 1 passes it on its way to overflow. Not for the RT thread
// (it builds a string).
class Runaway {
 public:
  static constexpr float kLimit = 100.0f;

  // Engine::process, watching the result until it first passes the limit.
  void process(Engine& e, float* const* out, size_t channels, size_t frames);
  void process(Engine& e, float* left, float* right, size_t frames) {
    float* const out[] = {left, right};
    process(e, out, 2, frames);
  }
  // What happened, when and through which nodes; "" if nothing did.
  const std::string& message() const { return message_; }

 private:
  size_t done_ = 0;
  std::string message_;
};

}  // namespace ms::engine

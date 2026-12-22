#include <algorithm>
#include <array>
#include <cstddef>
#include "dsp/modules.h"
#include "dsp/util.h"

namespace ms::dsp {
namespace {

constexpr OutputInfo kOuts[] = {{"out"}};

// External audio capture source. The engine delivers captured samples via
// on_audio_in at block start; process() doles them out one per sample. Both run
// on the audio thread, so the internal ring needs no atomics. Underrun (capture
// slower than playback, or none at all offline) emits silence; overrun (capture
// faster) drops the oldest samples. Samples that pile up while playback stalls
// would delay everything after them for good, so whatever sat unused through a
// whole kWindow, beyond kSlack for jitter, is skipped.
class Extin final : public Module {
 public:
  void init(double rate, const Config&) override {
    window_ = static_cast<size_t>(kWindow * rate);
    slack_ = static_cast<size_t>(kSlack * rate);
    fade_ = kFade * static_cast<float>(rate);
  }

  void on_audio_in(const float* samples, size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      ring_[head_] = samples[i];
      head_ = (head_ + 1) & kMask;
      if (count_ < kCap) {
        ++count_;
      } else {
        tail_ = (tail_ + 1) & kMask;  // full: drop the oldest sample
      }
    }
  }

  void process(const float* /*ins*/, float* outs) override {
    float v = 0.0f;
    if (count_ > 0) {
      v = ring_[tail_];
      tail_ = (tail_ + 1) & kMask;
      --count_;
    }
    spare_ = std::min(spare_, count_);
    if (++seen_ >= window_) {
      if (spare_ > slack_) skip(spare_ - slack_, v);
      seen_ = 0;
      spare_ = kCap;
    }
    outs[0] = seam_(v);
  }

  void copy_state_from(const Module& other) override {
    const auto& o = static_cast<const Extin&>(other);
    ring_ = o.ring_;
    head_ = o.head_;
    tail_ = o.tail_;
    count_ = o.count_;
    spare_ = o.spare_;
    seen_ = o.seen_;
    seam_ = o.seam_;
  }

 private:
  // Moves the read head on by n samples, sloping out the step.
  void skip(size_t n, float now) {
    tail_ = (tail_ + n) & kMask;
    count_ -= n;
    seam_.jump(now, ring_[tail_], fade_);
  }

  static constexpr double kWindow = 2.0, kSlack = 0.005;  // seconds
  static constexpr float kFade = 0.005f;
  static constexpr size_t kCap = 16384;  // power of two, over RtRunner::kMaxBlock
  static constexpr size_t kMask = kCap - 1;
  std::array<float, kCap> ring_{};
  size_t head_ = 0, tail_ = 0, count_ = 0;
  size_t window_ = 96000, slack_ = 240, seen_ = 0;
  size_t spare_ = kCap;  // the fewest samples left waiting in this window
  float fade_ = 240.0f;
  Declick seam_;
};

std::unique_ptr<Module> make() { return std::make_unique<Extin>(); }

}  // namespace

const ModuleInfo extin_info{"extin", {}, {}, kOuts, &make,
                            /*wants_midi=*/false, /*wants_audio_in=*/true};

}  // namespace ms::dsp

#pragma once
// The host's transport as MIDI clock, so `transport { follow: midi }` follows
// a DAW the same way it follows a hardware clock: 24 ticks per quarter at the
// host tempo, a stop when the host stops, and song position + continue when
// it starts or jumps (loop, locate). Clock keeps ticking while the host is
// stopped, as hardware masters do, so the tempo is known before play.
// Header-only and allocation-free: ratsnest.clap calls it on the audio thread.
#include <clap/clap.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ms::plugin {

struct ClockEvent {
  uint8_t data[3];
  uint8_t len;
  uint32_t frame;
};

class HostClock {
 public:
  static constexpr int kPpqn = 24;
  static constexpr uint32_t kMaxEvents = 128;

  // Fills `out` (at most kMaxEvents, in frame order) for one block; returns
  // the count. A host that reports no tempo gets no clock: the transport
  // then free-runs on its own `bpm`.
  uint32_t block(const clap_event_transport_t* t, uint32_t frames, double rate,
                 ClockEvent* out) {
    n_ = 0;
    out_ = out;
    if (t == nullptr || !(t->flags & CLAP_TRANSPORT_HAS_TEMPO) || t->tempo <= 0 ||
        rate <= 0)
      return 0;
    const double per_frame = t->tempo / 60.0 * kPpqn / rate;  // ticks per frame
    const double pos = static_cast<double>(t->song_pos_beats) /
                       static_cast<double>(CLAP_BEATTIME_FACTOR) * kPpqn;
    const bool playing = (t->flags & CLAP_TRANSPORT_IS_PLAYING) &&
                         (t->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) && pos >= 0;
    double start = free_;
    if (playing) {
      if (!playing_ || std::abs(pos - expected_) > 0.5) locate(pos);
      start = pos;
    } else if (playing_) {
      put(0xFC, 0, 0, 0);
    }
    playing_ = playing;
    if (next_ < start) next_ = std::ceil(start);
    const double end = start + frames * per_frame;
    for (; next_ < end; next_ += 1) {
      const double f = std::ceil((next_ - start) / per_frame - 1e-3);  // host positions are rounded
      put(0xF8, 0, 0, static_cast<uint32_t>(std::clamp(f, 0.0, frames - 1.0)));
    }
    expected_ = free_ = end;
    return n_;
  }

 private:
  // Stop if running, song position to the sixteenth at or before `pos`,
  // continue, then the clocks that bring it to the tick at or before `pos`
  // (the first one sounds the song position).
  void locate(double pos) {
    if (playing_) put(0xFC, 0, 0, 0);
    const auto tick = static_cast<int64_t>(std::floor(pos));
    const int64_t spp = std::min<int64_t>(tick / 6, 16383);
    put(0xF2, static_cast<uint8_t>(spp & 0x7f), static_cast<uint8_t>(spp >> 7), 0);
    put(0xFB, 0, 0, 0);
    for (int64_t k = spp * 6; k <= tick && k < spp * 6 + 6; ++k) put(0xF8, 0, 0, 0);
    next_ = static_cast<double>(tick + 1);
  }
  void put(uint8_t status, uint8_t a, uint8_t b, uint32_t frame) {
    if (n_ >= kMaxEvents) return;
    out_[n_++] = {{status, a, b}, static_cast<uint8_t>(status == 0xF2 ? 3 : 1), frame};
  }

  ClockEvent* out_ = nullptr;
  uint32_t n_ = 0;
  bool playing_ = false;
  double next_ = 0, expected_ = 0, free_ = 0;
};

}  // namespace ms::plugin

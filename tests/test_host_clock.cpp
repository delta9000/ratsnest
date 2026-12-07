// ratsnest.clap's host transport -> MIDI clock (src/plugin/host_clock.h),
// played into a `transport { follow: midi }` the way the plugin does: each
// event on its frame, before that frame is processed.
#include <array>
#include <cstdint>
#include <doctest/doctest.h>
#include <vector>

#include "dsp/modules.h"
#include "plugin/host_clock.h"

using namespace ms::dsp;
using ms::plugin::ClockEvent;
using ms::plugin::HostClock;

namespace {
constexpr double kRate = 4800;

struct Daw {
  const ModuleInfo* info = find_module("transport");
  std::unique_ptr<Module> transport = info->create();
  std::vector<float> in, out;
  HostClock clock;
  clap_event_transport_t t{};
  long now = 0;
  std::vector<long> beats, bars;

  Daw() {
    Config cfg;
    ConfigValue follow;
    follow.str = "midi";
    cfg.push_back({"follow", follow});
    transport->init(kRate, cfg);
    for (const auto& port : info->inputs) in.push_back(port.def);
    out.resize(info->outputs.size());
    t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE;
    t.tempo = 100;  // 2880 samples a beat at 4800 Hz
  }
  float output(const char* name) const {
    return out[static_cast<size_t>(info->output_index(name))];
  }
  void play(bool on) {
    if (on) t.flags |= CLAP_TRANSPORT_IS_PLAYING;
    else t.flags &= ~static_cast<uint32_t>(CLAP_TRANSPORT_IS_PLAYING);
  }
  void locate(double beat) { t.song_pos_beats = static_cast<clap_beattime>(beat * CLAP_BEATTIME_FACTOR); }
  // One host block; the host advances its song position as a DAW does.
  void block(uint32_t frames) {
    std::array<ClockEvent, HostClock::kMaxEvents> ev;
    const uint32_t n = clock.block(&t, frames, kRate, ev.data());
    uint32_t e = 0;
    for (uint32_t f = 0; f < frames; ++f, ++now) {
      for (; e < n && ev[e].frame == f; ++e) transport->on_midi(ev[e].data, ev[e].len);
      transport->process(in.data(), out.data());
      if (output("beat") > 0) beats.push_back(now);
      if (output("bar") > 0) bars.push_back(now);
    }
    if (t.flags & CLAP_TRANSPORT_IS_PLAYING)
      t.song_pos_beats += static_cast<clap_beattime>(frames * t.tempo / 60.0 / kRate * CLAP_BEATTIME_FACTOR);
  }
};
}  // namespace

TEST_CASE("host clock: a stopped host still gives the tempo, and no beats") {
  Daw d;
  for (int b = 0; b < 20; ++b) d.block(256);
  CHECK(d.output("running") == 0.f);
  CHECK(d.output("bpm") == doctest::Approx(100).epsilon(.01));
  CHECK(d.beats.empty());
}

TEST_CASE("host clock: beats land on the host's beats from play") {
  Daw d;
  for (int b = 0; b < 10; ++b) d.block(256);
  d.play(true);
  const long start = d.now;
  for (int b = 0; b < 100; ++b) d.block(256);  // 25600 samples, 8.9 beats
  REQUIRE(d.beats.size() == 9);
  for (size_t k = 0; k < d.beats.size(); ++k)
    CHECK(static_cast<double>(d.beats[k]) == doctest::Approx(static_cast<double>(start) + 2880.0 * static_cast<double>(k)).epsilon(1e-9));
  CHECK(d.bars.size() == 3);
}

TEST_CASE("host clock: a loop jump relocates to the host's bar") {
  Daw d;
  for (int b = 0; b < 10; ++b) d.block(256);
  d.locate(7.5);  // starting mid-beat: the next beat is beat 8, a downbeat
  d.play(true);
  const long start = d.now;
  for (int b = 0; b < 12; ++b) d.block(256);
  REQUIRE(d.bars.size() == 1);
  CHECK(static_cast<double>(d.bars[0]) == doctest::Approx(static_cast<double>(start) + 1440).epsilon(2e-3));

  d.bars.clear();
  d.locate(4);  // loop back to bar 2 between blocks
  const long jump = d.now;
  d.block(256);
  REQUIRE(d.bars.size() == 1);
  CHECK(d.bars[0] == jump);

  d.play(false);
  d.block(256);
  CHECK(d.output("running") == 0.f);
}

TEST_CASE("host clock: no tempo from the host means no clock") {
  HostClock c;
  clap_event_transport_t t{};
  std::array<ClockEvent, HostClock::kMaxEvents> ev;
  CHECK(c.block(nullptr, 512, kRate, ev.data()) == 0);
  CHECK(c.block(&t, 512, kRate, ev.data()) == 0);
}

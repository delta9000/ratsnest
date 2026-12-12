#include "dsp/mastering.h"
#include "dsp/modules.h"
#include "dsp/util.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ms::dsp {
namespace {
constexpr InputInfo kIns[] = {
    in_bpm("bpm", 120.f), {"run", 1.f, false}, {"reset", 0.f, false}, {"swing", 0.f}};
constexpr const char *kFollow[] = {"off", "midi", nullptr};
constexpr ConfigInfo kCfg[] = {{"beats", nullptr},
                               {"bars", nullptr},
                               {"division", nullptr},
                               {"follow", kFollow}};
constexpr OutputInfo kOuts[] = {{"clock"},     {"gate"},         {"beat"},
                                {"bar"},       {"phrase"},       {"beat_phase"},
                                {"bar_phase"}, {"phrase_phase"}, {"running"},
                                {"bpm"},       {"restart"}};
constexpr int kPpqn = 24; // MIDI clock ticks per quarter note
std::string validate(const Config &cfg) {
  for (const auto &[key, v] : cfg) {
    if (key == "follow")
      continue;
    const double max = key == "bars" ? 256 : 32;
    if (v.num < 1 || v.num > max || std::floor(v.num) != v.num)
      return "'" + key + "' must be an integer in 1.." +
             std::to_string(static_cast<int>(max));
    if (key == "division" && v.num != 1 && static_cast<int>(v.num) % 2)
      return "division must be 1 or even (swing operates on pairs)";
  }
  return {};
}
class Transport final : public Module {
public:
  void init(double rate, const Config &cfg) override {
    rate_ = rate;
    beats_ = static_cast<int>(std::clamp(cfg_num(cfg, "beats", 4), 1.0, 32.0));
    bars_ = static_cast<int>(std::clamp(cfg_num(cfg, "bars", 4), 1.0, 256.0));
    division_ =
        static_cast<int>(std::clamp(cfg_num(cfg, "division", 4), 1.0, 32.0));
    follow_ = cfg_str(cfg, "follow", "off") == "midi";
  }
  // follow: midi. MIDI clock (24 per quarter), start/continue/stop and song
  // position take over tempo, run and position from the first such message
  // on; until then the transport free-runs on its own inputs.
  void on_midi(const uint8_t *data, size_t len) override {
    if (!follow_ || len < 1)
      return;
    switch (data[0]) {
    case 0xF8:
      clock_tick();
      break;
    case 0xFA: // start: from the top, on the next clock
      locate(0);
      [[fallthrough]];
    case 0xFB: // continue: from here, on the next clock
      ext_ = true;
      ext_run_ = false;
      armed_ = true;
      break;
    case 0xFC:
      ext_ = true;
      ext_run_ = armed_ = false;
      break;
    case 0xF2: // song position, in sixteenths
      if (len >= 3) {
        ext_ = true;
        locate(6 * (data[1] | data[2] << 7));
      }
      break;
    default:
      break;
    }
  }
  void process(const float *in, float *out) override {
    const bool reset = in[2] > .5f;
    if (reset && !reset_)
      restart();
    reset_ = reset;
    const bool ext = follow_ && ext_;
    const double bpm = ext ? followed_bpm() : sanitize_clamp(in[0], 0, 1000);
    const bool run = ext ? ext_run_ : in[1] > .5f && bpm > 0;
    ++now_;
    if (boundary_)
      swing_ = sanitize_clamp(in[3], 0, .75f);
    double local = 0;
    const int step = swung_step(local);
    const bool beat = run && boundary_;
    const auto beats = static_cast<unsigned>(beats_);
    const auto length = static_cast<unsigned>(beats_ * bars_);
    out[0] = as_gate(run && (boundary_ || step != step_));
    out[1] = as_gate(run && local < .5);
    out[2] = as_gate(beat);
    out[3] = as_gate(beat && beat_ % beats == 0);
    out[4] = as_gate(beat && beat_ % length == 0);
    out[5] = static_cast<float>(phase_);
    out[6] = static_cast<float>(
        (static_cast<double>(beat_ % beats) + phase_) / beats_);
    out[7] = static_cast<float>((static_cast<double>(beat_ % length) + phase_) /
                                length);
    out[8] = as_gate(run);
    out[9] = static_cast<float>(bpm);
    out[10] = as_gate(restarted_);
    restarted_ = false;
    if (run)
      tick(step, bpm, ext);
  }
  void copy_state_from(const Module &other) override {
    const auto &o = static_cast<const Transport &>(other);
    phase_ = o.phase_;
    beat_ = o.beat_;
    boundary_ = o.boundary_;
    step_ = o.step_;
    reset_ = o.reset_;
    swing_ = o.swing_;
    ext_ = o.ext_;
    ext_run_ = o.ext_run_;
    armed_ = o.armed_;
    ticks_ = o.ticks_;
    now_ = o.now_;
    last_tick_ = o.last_tick_;
    interval_ = o.interval_;
    odd_ = o.odd_;
    restarted_ = o.restarted_;
  }

private:
  void restart() {
    phase_ = 0;
    beat_ = 0;
    boundary_ = true;
    step_ = -1;
    ticks_ = 0;
    restarted_ = true;
  }
  // Jump to a position counted in MIDI clock ticks from the top.
  void locate(std::int64_t ticks) {
    if (ticks == 0)
      return restart();
    ticks_ = ticks;
    beat_ = static_cast<std::uint64_t>(ticks / kPpqn);
    phase_ = static_cast<double>(ticks % kPpqn) / kPpqn;
    boundary_ = ticks % kPpqn == 0;
    double local = 0;
    const int step = swung_step(local);
    step_ = local < 1e-9 ? -1 : step; // landing on a step sounds it
  }
  // Tempo from the smoothed tick interval; 0 until two ticks have arrived.
  double followed_bpm() const {
    return interval_ > 0 ? std::min(1000.0, 60.0 * rate_ / (kPpqn * interval_))
                         : 0.0;
  }
  void clock_tick() {
    ext_ = true;
    const double gap = static_cast<double>(now_ - last_tick_);
    // Smooth small jitter; ignore a lone odd gap (a burst after a locate,
    // the first clock after a pause); three in a row are a new tempo.
    if (last_tick_ > 0 && gap > 0) {
      const bool near = gap > .75 * interval_ && gap < 1.33 * interval_;
      if (near)
        interval_ += .2 * (gap - interval_);
      if (near || ++odd_ >= 3 || interval_ <= 0) {
        if (!near)
          interval_ = gap;
        odd_ = 0;
      }
    }
    last_tick_ = now_;
    if (armed_) { // the first clock after start/continue sounds the position
      armed_ = false;
      ext_run_ = true;
      return;
    }
    if (!ext_run_)
      return;
    ++ticks_;
    // Catch up to the tick if the estimate ran slow; never step back.
    const auto beat = static_cast<std::uint64_t>(ticks_ / kPpqn);
    const double phase = static_cast<double>(ticks_ % kPpqn) / kPpqn;
    if (beat > beat_) {
      beat_ = beat;
      phase_ = phase;
      boundary_ = true;
    } else if (beat == beat_ && phase > phase_) {
      phase_ = phase;
    }
  }
  // Index of the current `division` step within the beat, with every second
  // step of a pair delayed by swing; `local` is the phase within that step.
  int swung_step(double &local) const {
    const double x = phase_ * division_;
    const int pair = static_cast<int>(x / 2);
    const double p = x - 2 * pair;
    const double split = division_ == 1 ? 1 : 1 + swing_;
    const bool second = p >= split;
    local = second ? (p - split) / (2 - split) : p / split;
    return 2 * pair + (second ? 1 : 0);
  }
  void tick(int step, double bpm, bool ext) {
    step_ = step;
    boundary_ = false;
    phase_ += bpm / (60.0 * rate_);
    if (ext) { // between ticks, run no further than the next one
      const double next = static_cast<double>(ticks_ + 1) / kPpqn -
                          static_cast<double>(beat_);
      phase_ = std::min(phase_, next);
    }
    if (phase_ >= 1.0 - 1e-12) {
      phase_ = std::max(0.0, phase_ - 1);
      ++beat_;
      boundary_ = true;
    }
  }

  double rate_ = 48000, phase_ = 0, interval_ = 0;
  std::uint64_t beat_ = 0, now_ = 0, last_tick_ = 0;
  std::int64_t ticks_ = 0;
  int odd_ = 0;
  bool follow_ = false, ext_ = false, ext_run_ = false, armed_ = false;
  bool restarted_ = false;
  int beats_ = 4, bars_ = 4, division_ = 4, step_ = -1;
  float swing_ = 0;
  bool boundary_ = true, reset_ = false;
};
std::unique_ptr<Module> make() { return std::make_unique<Transport>(); }
} // namespace
const ModuleInfo transport_info{"transport", kIns, kCfg,  kOuts,
                                &make,       true, false, &validate};
} // namespace ms::dsp

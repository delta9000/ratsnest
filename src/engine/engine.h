#pragma once
#include <array>
#include <memory>
#include <vector>
#include "dsp/module.h"
#include "graph/graph.h"

namespace ms::engine {

class Engine {
 public:
  explicit Engine(std::unique_ptr<graph::Graph> g);
  // Fills `channels` buffers; those past the patch's own are silent.
  void process(float* const* out, size_t channels, size_t frames);
  void process(float* left, float* right, size_t frames) {
    float* const out[] = {left, right};
    process(out, 2, frames);
  }
  size_t channels() const { return channels_; }  // the patch's own, at least 2
  bool finish();  // non-RT: flush every recorded take and report failures
  double sample_rate() const { return g_->sample_rate; }

  // RT-safe param glide: linear ramp to target over glide_samples (0 = jump).
  void set_param(size_t node, size_t slot, float target, size_t glide_samples);
  // Last processed sample's value on an output port; 0.0f if out of range
  // or non-finite.
  float output_value(size_t node, size_t slot) const;
  const graph::Graph& graph() const { return *g_; }
  // Copy migratable module state from the engine being replaced, following
  // graph().migrate_pairs. RT-called at swap adoption, when the RT thread
  // owns both engines: race-free and allocation-free by construction.
  void migrate_from(const Engine& old);

  // RT-called by RtRunner once per queued MIDI event, in arrival order, at
  // block start (before that block's process() calls): fans the event to
  // every node with ModuleInfo::wants_midi via Module::on_midi. No
  // allocation, no locks, no I/O.
  //
  // The ring this drains lives on RtRunner, not here (see rt_runner.h):
  // a topology hot-reload swaps in a brand-new Engine, and a ring owned by
  // the outgoing Engine would silently drop any events queued at the swap
  // moment (midi spec §4 requires the port/session to survive reload).
  // RtRunner outlives every Engine, so its ring does too.
  void deliver_midi_event(const dsp::MidiEvent& e);

  // RT-called by RtRunner at block start (before that block's process()),
  // fanning captured external audio to every node with
  // ModuleInfo::wants_audio_in via Module::on_audio_in. No alloc, no locks,
  // no I/O. The ring this drains lives on RtRunner (see deliver_midi_event).
  void deliver_audio(const float* samples, size_t n);

 private:
  void step_glides();

  struct Glide {
    size_t node = 0, slot = 0;
    float target = 0.0f, step = 0.0f;
    size_t remaining = 0;
  };
  static constexpr size_t kMaxGlides = 64;

  std::unique_ptr<graph::Graph> g_;
  std::vector<float> outs_;        // flat persistent [node][out_slot]
  std::vector<size_t> out_offset_; // per node
  // Flat persistent [node][in_slot]. An uncabled slot mirrors its
  // input_base (write_base keeps them in step); a cabled slot is rebuilt
  // every sample by its cables, so no per-sample copy of the bases is needed.
  std::vector<float> ins_;
  std::vector<size_t> in_offset_;  // per node
  struct Step {
    dsp::Module* mod = nullptr;
    const float* ins = nullptr;   // the node's slice of ins_
    float* outs = nullptr;        // the node's slice of outs_
    size_t guard_begin = 0, guard_end = 0;  // range in guarded_
    size_t cable_begin = 0, cable_end = 0;  // range in cables_
  };
  // *dst = *init + *src * depth. The first cable into a slot starts from the
  // slot's input_base (init); later ones accumulate (init == dst), so each
  // slot sums in exactly the order the graph lists its cables.
  struct FlatCable {
    float* dst;
    const float* init;
    const float* src;
    float depth;
  };
  void write_base(size_t node, size_t slot, float v);
  std::vector<Step> steps_;        // one per node, in schedule order
  std::vector<FlatCable> cables_;  // grouped by destination node
  std::vector<float*> guarded_;    // outputs that are read, grouped by node
  size_t out_index_ = 0;           // flat outs_ index of the out node's first channel
  size_t channels_ = 2;
  std::array<Glide, kMaxGlides> glides_{};
  size_t n_glides_ = 0;
};

}  // namespace ms::engine

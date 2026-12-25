#include "dsp/modules.h"

namespace ms::dsp {
namespace {
const ModuleInfo* const kRegistry[] = {
    &transport_info, &phrase_info, &scene_info, &channel_info, &vca_info, &out_info, &vco_info, &additive_info, &talbot_info, &dust_info, &lfo_info, &clock_info, &div_info, &func_info,
    &svf_info, &noise_info, &math_info, &xfade_info, &drive_info, &fold_info, &crush_info,
    &sh_info, &ladder_info, &lpg_info, &random_info, &quant_info, &retune_info, &mix_info,
    &scope_info, &delay_info, &echo_info, &adsr_info, &reverb_info, &euclid_info,
    &bern_info, &logic_info, &switch_info, &turing_info, &stepseq_info, &tracker_info,
    &tempo_info, &alloc_info, &chord_info, &midi_info, &dcblock_info, &stereo_info, &compressor_info, &gate_info, &transient_info, &crossover_info, &eq_info, &clipper_info, &saturate_info, &limiter_info, &follow_info, &sampler_info, &rec_info, &extin_info, &grains_info, &modal_info, &string_info, &overdrive_info, &tube_info, &tonestack_info, &poweramp_info, &fm_info, &chorus_info, &phaser_info, &piano_info, &guitar_info, &bass_info, &cello_info, &drum_info, &soundboard_info,
    &place_info, &stage_info,
    &bow_info, &pluck_info, &body_info,
#ifndef __EMSCRIPTEN__
    &plugin_info,
#endif
};
}

const ModuleInfo* find_module(std::string_view type) {
  for (const ModuleInfo* m : kRegistry)
    if (type == m->type) return m;
  return nullptr;
}

std::span<const ModuleInfo* const> all_modules() { return kRegistry; }
}  // namespace ms::dsp

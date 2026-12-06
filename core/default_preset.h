// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// The program a new instance starts on: the first preset of the first factory bank (A-11), as stored in
// ui/presets_native.js (PRESETS_NATIVE[0]). The plugin build checks that this copy still matches that entry.
#pragma once

namespace para {
inline constexpr int DefaultPresetBank = 0, DefaultPresetSlot = 0;
inline constexpr const char* DefaultPresetJson = R"json({"num":11,"group":"PD","name":"PD WARM PARA","p":{"double":1,"dco1_oct":1,"dco1_wave":1,"dco1_16":0,"dco1_8":1,"dco1_4":1,"dco1_2":0,"dco1_level":31,"dco2_oct":1,"dco2_wave":0,"dco2_16":0,"dco2_8":1,"dco2_4":0,"dco2_2":0,"dco2_level":26,"interval":0,"detune":2,"noise":0,"cutoff":40,"resonance":3,"kbd_track":1,"eg_polarity":1,"eg_int":5,"eg_trig":1,"chorus_off":0,"mg_freq":0,"mg_delay":0,"mg_dco":0,"mg_vcf":0,"deg1_attack":22,"deg1_decay":31,"deg1_break":31,"deg1_slope":31,"deg1_sustain":31,"deg1_release":22,"deg2_attack":22,"deg2_decay":31,"deg2_break":31,"deg2_slope":31,"deg2_sustain":31,"deg2_release":22,"deg3_attack":22,"deg3_decay":24,"deg3_break":18,"deg3_slope":26,"deg3_sustain":14,"deg3_release":22},"v":{"v_mg1sync":0,"v_mg1wave":0,"v_mg1freq":6,"v_mg1delay":0,"v_mg1dco1":0,"v_mg1dco2":0,"v_mg1vcf":0,"v_mg1amp":0,"v_gain":-3.5,"v_mode":0,"v_vcf":0,"v_spread":1,"v_drift":2,"v_porta":0,"v_unin":8,"v_udet":3,"v_uwid":5,"v_mgsync":0},"fx":{"dl_on":0,"dl_type":0,"dl_time":39,"dl_fb":35,"dl_tone":50,"dl_mix":25,"rv_on":1,"rv_type":1,"rv_size":55,"rv_pre":15,"rv_damp":40,"rv_mix":30,"rv_shim":0}})json";
}  // namespace para

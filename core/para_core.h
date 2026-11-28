// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// PARA/POLY-800 core: one synth instance (Poly-800 engine + delay / reverb + preset level + sustain) and the bridge to
// the panel (ui/panel.html). Portable C++17; OS bits in core/platform.h. The panel sends JSON messages (handle_json),
// the core answers with JavaScript (js callback, any thread - the GUI layer runs it on the UI thread).
// PURE build (PARA/POLY-800): the unit only - voice settings and effects from the panel are ignored.
#pragma once
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "../engine/p800_dco.h"
#include "../engine/p800_fx.h"
#include "json.h"

namespace para {

class Core {
public:
    explicit Core(bool pure);
    // web view bridge (UI thread)
    std::function<void(const std::string&)> js;
    void handle(const Json& m);
    void handle_json(const std::string& m) { handle(Json::parse(m)); }
    // audio (render thread)
    void set_sample_rate(double sr);
    void render(float* L, float* R, int n);
    void note(int key, bool on);
    void midi(uint8_t st, uint8_t d1, uint8_t d2);          // notes, pitch bend, CC1 (joystick), CC64 (sustain), CC120/123
    void set_host_tempo(double bpm, bool playing, double beats);   // beats: song position (quarter notes) for MG sync
    // plugin state: the current sound (program, voice settings, effects), its bank slot / name, the volume
    std::string get_state();
    bool set_state(const std::string& d);
    std::mutex m;   // guards the engine / effects against the render thread
private:
    bool pure; double sr = 48000;
    p800::Dco eng; p800fx::FX fx;
    float vol = 1, presetGain = 1; double volDb = 0, tune = 440;
    bool sus = false; std::set<int> held, susHeld;
    std::string stProg, stVoice, stFx, stLed, stName; int stB = 0, stS = 0;   // last sound, as the panel sent it (JSON)
    std::string user_file() const;
    void apply_prog(const Json& p, bool programChange);
    void apply_voice(const Json& v);
    void apply_fx(const Json& f);
    void do_import();
    void all_off();
};

std::string json_dump(const Json& j);

}  // namespace para

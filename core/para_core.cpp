// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
#include "para_core.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include "p8_import.h"
#include "platform.h"

namespace fs = std::filesystem;

namespace para {

std::string json_dump(const Json& j) {
    switch (j.type) {
    case Json::Null: return "null";
    case Json::Bool: return j.b ? "true" : "false";
    case Json::Num: { double v = j.n; if (v == std::floor(v) && std::fabs(v) < 1e15) return std::to_string((long long)v); return json_num(v); }
    case Json::Str: return json_quote(j.s);
    case Json::Arr: { std::string s = "["; for (size_t i = 0; i < j.a.size(); i++) { if (i) s += ","; s += json_dump(j.a[i]); } return s + "]"; }
    case Json::Obj: { std::string s = "{"; bool f = true; for (auto& [k, v] : j.o) { if (!f) s += ","; f = false; s += json_quote(k) + ":" + json_dump(v); } return s + "}"; }
    }
    return "null";
}

Core::Core(bool p) : pure(p), eng(48000), fx(48000) {
    double t; if (platform::pref_get("tune", t) && t >= 415 && t <= 465) tune = t;
    eng.a4 = tune;
    p800::Prog P; eng.setProg(P, true);
}
std::string Core::user_file() const {
    return (fs::u8path(platform::user_dir(pure ? "PARA-POLY-800" : "PARA-POLY-800EX")) / "user_presets.json").u8string();
}
void Core::set_sample_rate(double s) {
    std::lock_guard<std::mutex> l(m); sr = s;
    eng.setSampleRate(s); fx.set_sample_rate(s); apply_fx(Json::parse(stFx.empty() ? "{}" : stFx));
}
void Core::render(float* L, float* R, int n) {
    std::lock_guard<std::mutex> l(m);
    for (int i = 0; i < n; i++) { L[i] = (float)eng.tick(); R[i] = (float)eng.right(); }
    fx.process2(L, R, n);
    const float g = vol * presetGain; for (int i = 0; i < n; i++) { L[i] *= g; R[i] *= g; }
}
void Core::all_off() { held.clear(); susHeld.clear(); eng.allOff(); }
void Core::note(int key, bool on) {   // render thread (host events) - the caller does not hold m
    std::lock_guard<std::mutex> l(m);
    if (on) { susHeld.erase(key); held.insert(key); eng.noteOn(key); return; }
    if (sus) { susHeld.insert(key); return; }
    held.erase(key); eng.noteOff(key);
}
void Core::midi(uint8_t st, uint8_t d1, uint8_t d2) {
    const int t = st & 0xF0;
    if (t == 0x90 && d2) { note(d1, true); return; }
    if (t == 0x80 || t == 0x90) { note(d1, false); return; }
    std::lock_guard<std::mutex> l(m);
    if (t == 0xE0) eng.setBend(d2);                                         // MSB only, as the unit
    else if (t == 0xB0 && d1 == 1) eng.setMod(d2);                          // joystick Y+ (MG -> DCO), measured on the unit
    else if (t == 0xB0 && d1 == 64) { sus = d2 >= 64; if (!sus) { for (int k : susHeld) { held.erase(k); eng.noteOff(k); } susHeld.clear(); } }
    else if (t == 0xB0 && (d1 == 120 || d1 == 123)) all_off();
}
void Core::set_host_tempo(double bpm, bool playing, double beats) {
    std::lock_guard<std::mutex> l(m);
    eng.setTempo(bpm); if (playing) eng.setClockBeats(beats);
}

void Core::apply_prog(const Json& p, bool programChange) {   // panel program (raw Poly-800 values) -> engine
    p800::Prog P;
    P.dbl = p["double"].i(); P.interval = p["interval"].i(); P.detune = p["detune"].i();
    const char* ft[4] = {"16", "8", "4", "2"};
    for (int c = 0; c < 2; c++) {
        std::string pre = "dco" + std::to_string(c + 1) + "_";
        P.oct[c] = p[pre + "oct"].i(1); P.wave[c] = p[pre + "wave"].i(); P.level[c] = p[pre + "level"].i(31);
        for (int f = 0; f < 4; f++) P.feet[c][f] = p[pre + ft[f]].i();
    }
    P.cutoff = p["cutoff"].i(99); P.res = p["resonance"].i(); P.kbd = p["kbd_track"].i();
    const char* sn[6] = {"attack", "decay", "break", "slope", "sustain", "release"}; const int dd[6] = {0, 31, 31, 31, 31, 0};
    for (int e = 0; e < 3; e++) for (int i = 0; i < 6; i++) P.deg[e][i] = p["deg" + std::to_string(e + 1) + "_" + sn[i]].i(dd[i]);
    P.mgFreq = p["mg_freq"].i(); P.mgDelay = p["mg_delay"].i(); P.mgDco = p["mg_dco"].i(); P.mgVcf = p["mg_vcf"].i();
    P.egInt = p["eg_int"].i(); P.egPol = p["eg_polarity"].i(); P.egTrig = p["eg_trig"].i(1); P.noiseLv = p["noise"].i();
    P.chorus = p["chorus_off"].i(1) ? 0 : 1;
    if (programChange) { all_off(); eng.setBend(64); eng.setProg(P, true); } else eng.setProg(P, false, false);
}
void Core::apply_voice(const Json& v) {
    p800::VoiceCfg c;
    if (!pure) {
        c.mode = v["v_mode"].i(); c.type = v["v_vcf"].i(); c.spread = v["v_spread"].i(); c.drift = v["v_drift"].i(1);
        c.unin = v["v_unin"].i(8); c.udet = v["v_udet"].i(3); c.uwid = v["v_uwid"].i(5); c.porta = v["v_porta"].i();
        c.mgsync = v["v_mgsync"].i(); c.mg1sync = v["v_mg1sync"].i(); c.mg1wave = v["v_mg1wave"].i(); c.mg1freq = v["v_mg1freq"].i(6);
        c.mg1delay = v["v_mg1delay"].i(); c.mg1dco1 = v["v_mg1dco1"].i(v["v_mg1dco"].i()); c.mg1dco2 = v["v_mg1dco2"].i(v["v_mg1dco"].i());
        c.mg1vcf = v["v_mg1vcf"].i(); c.mg1amp = v["v_mg1amp"].i();
        presetGain = (float)std::pow(10.0, v["v_gain"].num(0) / 20);
    } else { c.drift = 1; presetGain = 1; }
    eng.setVoiceCfg(c);
}
void Core::apply_fx(const Json& f) {   // panel values 0..99, types 0..2, switches 0/1 -> FX 0..65535
    auto u = [&](const char* k, int d) { return (int)std::lround(f[k].i(d) * 65535.0 / 99); };
    auto e3 = [&](const char* k, int d) { return f[k].i(d) * 21846; };
    auto sw = [&](const char* k) { return !pure && f[k].i() ? 65535 : 0; };
    fx.set(0, 0); fx.set(5, sw("dl_on")); fx.set(6, e3("dl_type", 0)); fx.set(7, 0); fx.set(8, u("dl_time", 39)); fx.set(10, u("dl_fb", 35));
    fx.set(11, u("dl_tone", 50)); fx.set(12, u("dl_mix", 25)); fx.set(13, sw("rv_on")); fx.set(14, e3("rv_type", 1)); fx.set(15, u("rv_size", 55));
    fx.set(16, u("rv_pre", 15)); fx.set(17, u("rv_damp", 40)); fx.set(18, u("rv_mix", 25)); fx.set(19, u("rv_shim", 0));
}

static std::string prog_json(const std::array<uint8_t, 21>& r, int num, const std::string& name) {   // Mk I record -> panel values
    auto kv = [](const char* k, int v) { return std::string("\"") + k + "\":" + std::to_string(v); };
    std::string s = "{" + kv("dco1_oct", r[0] & 3) + "," + kv("dco2_oct", (r[0] >> 2) & 3) + "," + kv("dco1_wave", (r[0] >> 4) & 3) + "," +
        kv("dco2_wave", (r[0] >> 6) & 3) + "," + kv("detune", r[2] & 3) + "," + kv("double", (r[2] >> 6) & 1) + "," + kv("chorus_off", (r[2] >> 7) & 1) + "," +
        kv("interval", r[3] & 15) + "," + kv("noise", r[3] >> 4) + "," + kv("eg_int", r[4] & 15) + "," + kv("eg_polarity", (r[4] >> 4) & 1) + "," +
        kv("dco1_level", ((r[4] >> 5) << 2) | (r[5] & 3)) + "," + kv("dco2_level", (r[5] >> 2) & 31) + "," + kv("cutoff", r[6] & 127) + "," +
        kv("eg_trig", r[6] >> 7) + "," + kv("mg_freq", r[7] & 15) + "," + kv("mg_delay", r[7] >> 4) + "," + kv("mg_dco", r[8] & 15) + "," +
        kv("mg_vcf", r[8] >> 4) + "," + kv("resonance", (r[20] >> 2) & 15) + "," + kv("kbd_track", r[20] >> 6);
    const char* ft[4] = {"16", "8", "4", "2"};
    for (int i = 0; i < 4; i++) s += "," + kv(("dco1_" + std::string(ft[i])).c_str(), (r[1] >> i) & 1) + "," + kv(("dco2_" + std::string(ft[i])).c_str(), (r[1] >> (4 + i)) & 1);
    const char* sn[6] = {"attack", "decay", "break", "slope", "sustain", "release"};
    for (int k = 0; k < 18; k++) { int v = 0; for (int b = 0; b < 5; b++) { int q = 5 * k + b; v |= ((r[9 + q / 8] >> (q % 8)) & 1) << b; }
        s += "," + kv(("deg" + std::to_string(k / 6 + 1) + "_" + sn[k % 6]).c_str(), v); }
    return "{\"num\":" + std::to_string(num) + ",\"name\":" + json_quote(name) + ",\"p\":" + s + "}}";
}
void Core::do_import() {
    std::string path = platform::pick_open({"wav", "aif", "aiff", "syx"}); if (path.empty()) return;
    fs::path fp = fs::u8path(path); std::string ext = fp.extension().u8string(), base = fp.stem().u8string();
    for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
    for (auto& c : base) c = (char)std::toupper((unsigned char)c);
    p8imp::Result r;
    if (ext == ".syx") { std::ifstream f(fp, std::ios::binary); std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {}); r = p8imp::decode_sysex(d); }
    else { std::vector<float> x; double fsr = 0; if (!platform::read_audio(path, x, fsr)) r.msg = "cannot read the audio file"; else r = p8imp::decode_tape(x, fsr); }
    std::string arr = "[";
    for (size_t i = 0; i < r.progs.size(); i++) { int num = (int)(i / 8 + 1) * 10 + (int)(i % 8) + 1; if (i) arr += ",";
        arr += prog_json(r.progs[i], num, base.substr(0, 12) + " " + std::to_string(num)); }
    arr += "]";
    if (js) js("imported({\"name\":" + json_quote(base) + ",\"msg\":" + json_quote(r.msg) + ",\"progs\":" + arr + "})");
}

void Core::handle(const Json& msg) {
    const std::string t = msg["t"].str();
    if (t == "ready") {   // panel loaded: user banks, tuning, volume and the saved sound
        std::ifstream f(fs::u8path(user_file())); std::stringstream ss; ss << f.rdbuf(); std::string user = ss.str(); if (user.empty()) user = "null";
        std::string st = stProg.empty() ? "null" : "{\"prog\":" + stProg + ",\"voice\":" + (stVoice.empty() ? "{}" : stVoice) + ",\"fx\":" + (stFx.empty() ? "{}" : stFx) +
            ",\"b\":" + std::to_string(stB) + ",\"s\":" + std::to_string(stS) + ",\"led\":" + json_quote(stLed) + ",\"name\":" + json_quote(stName) + "}";
        if (js) js("hostInit({\"user\":" + user + ",\"tune\":" + json_num(tune) + ",\"vol\":" + json_num(volDb) + ",\"state\":" + st + "})");
        return;
    }
    if (t == "import") { do_import(); return; }
    if (t == "save_user") { std::ofstream f(fs::u8path(user_file()), std::ios::binary | std::ios::trunc); f << msg["json"].str(); return; }
    std::lock_guard<std::mutex> l(m);
    if (t == "preset") {
        stProg = json_dump(msg["p"]); stB = msg["b"].i(); stS = msg["s"].i(); stName = msg["name"].str();
        char led[16]; snprintf(led, sizeof led, "%c-%d", 'A' + std::clamp(stB, 0, 25), msg["num"].i(11)); stLed = led;
        apply_prog(msg["p"], true);
    }
    else if (t == "edit") { stProg = json_dump(msg["p"]); apply_prog(msg["p"], false); }
    else if (t == "voice") { stVoice = json_dump(msg["p"]); apply_voice(msg["p"]); }
    else if (t == "fx") { stFx = json_dump(msg["p"]); apply_fx(msg["p"]); }
    else if (t == "vol") { volDb = msg["db"].num(0); vol = (float)std::pow(10.0, volDb / 20); }
    else if (t == "a4") { tune = std::clamp(msg["hz"].num(440), 415.0, 465.0); eng.a4 = tune; platform::pref_set("tune", tune); }
    else if (t == "panic") all_off();
}

std::string Core::get_state() {
    std::lock_guard<std::mutex> l(m);
    return "{\"v\":1,\"prog\":" + (stProg.empty() ? "null" : stProg) + ",\"voice\":" + (stVoice.empty() ? "null" : stVoice) +
           ",\"fx\":" + (stFx.empty() ? "null" : stFx) + ",\"b\":" + std::to_string(stB) + ",\"s\":" + std::to_string(stS) +
           ",\"led\":" + json_quote(stLed) + ",\"name\":" + json_quote(stName) + ",\"vol\":" + json_num(volDb) + "}";
}
bool Core::set_state(const std::string& d) {
    Json j = Json::parse(d); if (j.type != Json::Obj) return false;
    std::lock_guard<std::mutex> l(m);
    if (j.has("prog")) { stProg = json_dump(j["prog"]); apply_prog(j["prog"], true); }
    if (j.has("voice")) { stVoice = json_dump(j["voice"]); apply_voice(j["voice"]); }
    if (j.has("fx")) { stFx = json_dump(j["fx"]); apply_fx(j["fx"]); }
    stB = j["b"].i(); stS = j["s"].i(); stLed = j["led"].str(); stName = j["name"].str();
    volDb = j["vol"].num(0); vol = (float)std::pow(10.0, volDb / 20);
    if (js) js("location.reload()");   // an open panel picks the restored sound up through 'ready'
    return true;
}

}  // namespace para

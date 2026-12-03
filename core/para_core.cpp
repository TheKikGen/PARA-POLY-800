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
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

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

static double bounded(double value, double minimum, double maximum, double fallback = 0) {
    return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
}

constexpr double MaxGainDb = 6;
static float output_gain(float volume, float presetGain) {
    constexpr float maxGain = 1.9952623f;   // +6 dB for the combined controls
    return std::min(volume * presetGain, maxGain);
}

Core::Core(bool p) : pure(p), eng(48000), fx(48000) {
    double tuning = 440;
    double saved;
    if (platform::pref_get("tune", saved)) tuning = bounded(saved, 415, 465, 440);
    voiceConfig.drift = 1;
    for (unsigned i = 0; i < ParameterCount; ++i) {
        const auto& parameter = Parameters[i];
        const int initial = parameter.group == ParameterGroup::Tune ? parameter.units(tuning) : parameter.initial;
        parameterValues[i].store(initial, std::memory_order_relaxed);
        panelValues[i].store(initial, std::memory_order_relaxed);
        panelChanges[i].store(false, std::memory_order_relaxed);
    }
    appliedParameters.fill(std::numeric_limits<int>::min());
    sync_parameters(true);
}
Core::~Core() {
    if (alive) alive->store(false, std::memory_order_release);
}
static std::mutex& user_file_mutex() { static std::mutex m; return m; }
namespace {
class UserFileLock {
public:
    explicit UserFileLock(const fs::path& path) {
#ifdef _WIN32
        file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        OVERLAPPED range{};
        locked = file != INVALID_HANDLE_VALUE && LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &range);
#else
        file = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        locked = file >= 0 && flock(file, LOCK_EX) == 0;
#endif
    }
    UserFileLock(const UserFileLock&) = delete;
    UserFileLock& operator=(const UserFileLock&) = delete;
    ~UserFileLock() {
#ifdef _WIN32
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
#else
        if (file >= 0) close(file);
#endif
    }
    explicit operator bool() const { return locked; }
private:
#ifdef _WIN32
    HANDLE file;
#else
    int file;
#endif
    bool locked;
};
}

std::string Core::user_file() const {
    const std::string dir = platform::user_dir(pure ? "PARA-POLY-800" : "PARA-POLY-800EX");
    if (dir.empty()) return {};
    return (fs::u8path(dir) / "user_presets.json").u8string();
}
void Core::publish() {
    mailbox[writeSlot] = actions;
    writeSlot = readySlot.exchange(writeSlot | Pending, std::memory_order_acq_rel) & ~Pending;
}
void Core::begin_block() {
    bool preset = false;
    if (readySlot.load(std::memory_order_acquire) & Pending) {
        readSlot = readySlot.exchange(readSlot, std::memory_order_acq_rel) & ~Pending;
        const auto next = mailbox[readSlot];
        preset = next.presetRevision != appliedActions.presetRevision;
        if (preset || next.panicRevision != appliedActions.panicRevision) all_off();
        if (preset) eng.setBend(64);
        appliedActions = next;
    }
    sync_parameters(preset);
}
void Core::reset() {
    sus = false;
    susHeld.reset();
    midiHeld.reset();
    clapNotes.fill(HeldNote{});
    eng.reset();
    if (!pure) fx.reset();
}
int Core::parameter_index(unsigned id) const {
    for (unsigned i = 0; i < parameter_count(); ++i)
        if (Parameters[i].id == id) return (int)i;
    return -1;
}
double Core::parameter_value(unsigned index) const {
    if (index >= parameter_count()) return 0.0;
    return Parameters[index].plain(parameterValues[index].load(std::memory_order_relaxed));
}
bool Core::set_host_parameter(unsigned index, double value) {
    if (index >= parameter_count() || !std::isfinite(value)) return false;
    const auto& parameter = Parameters[index];
    const int units = parameter.units(value);
    if (parameterValues[index].exchange(units, std::memory_order_relaxed) == units) return false;
    if (parameter.group != ParameterGroup::Tune && parameter.group != ParameterGroup::Volume)
        parameterStateChanged.store(true, std::memory_order_relaxed);
    dirtyParameters.store(true, std::memory_order_release);
    return true;
}
void Core::sync_audio_parameters() { sync_parameters(); }

void Core::sync_parameters(bool preset) {
    if (!preset && !dirtyParameters.load(std::memory_order_relaxed)) return;
    dirtyParameters.exchange(false, std::memory_order_acquire);
    bool programChanged = false, filterChanged = false, voiceChanged = false;
    for (unsigned i = 0; i < parameter_count(); ++i) {
        const int value = parameterValues[i].load(std::memory_order_relaxed);
        if (appliedParameters[i] == value) continue;
        appliedParameters[i] = value;
        const auto& parameter = Parameters[i];
        if (parameter.apply) parameter.apply(program, voiceConfig, value);
        switch (parameter.group) {
        case ParameterGroup::Program: programChanged = true; break;
        case ParameterGroup::Filter: filterChanged = true; break;
        case ParameterGroup::Voice: voiceChanged = true; break;
        case ParameterGroup::FX: {
            const int encoded = parameter.is_fx_enum() ? value : (value * 65535 + parameter.max / 2) / parameter.max;
            fx.set(parameter.fxIndex, encoded);
            break;
        }
        case ParameterGroup::Tune: eng.a4 = parameter.plain(value); break;
        case ParameterGroup::Volume:
            volume = (float)std::pow(10.0, parameter.plain(value) / 20);
            break;
        case ParameterGroup::PresetGain:
            presetGain = (float)std::pow(10.0, parameter.plain(value) / 20);
            break;
        }
    }
    if (preset || programChanged) eng.setProg(program, preset, preset);
    else if (filterChanged) eng.set_filter_controls(program.cutoff, program.res, program.chorus != 0);
    if (preset || voiceChanged) eng.setVoiceCfg(voiceConfig);
}

void Core::set_sample_rate(double s) {
    eng.setSampleRate(s);
    fx.set_sample_rate(s);
    gainSmoothing = (float)(1 - std::exp(-1 / (0.005 * s)));
    begin_block();
    sync_parameters();
    if (!pure) fx.reset();
    outputGain = output_gain(volume, presetGain);
}
void Core::render(float* L, float* R, int n) {
    sync_parameters();
    bool invalid = false;
    for (int i = 0; i < n; ++i) {
        const float left = (float)eng.tick(), right = (float)eng.right();
        if (std::isfinite(left) && std::isfinite(right)) { L[i] = left; R[i] = right; }
        else { L[i] = R[i] = 0; invalid = true; }
    }
    if (!pure) fx.process2(L, R, n);
    const float targetGain = output_gain(volume, presetGain);
    for (int i = 0; i < n; ++i) {
        outputGain += gainSmoothing * (targetGain - outputGain);
        const float left = L[i] * outputGain, right = R[i] * outputGain;
        if (std::isfinite(left) && std::isfinite(right)) { L[i] = std::clamp(left, -1.0f, 1.0f); R[i] = std::clamp(right, -1.0f, 1.0f); }
        else { L[i] = R[i] = 0; invalid = true; }
    }
    if (invalid) {
        eng.clear_signal_state();
        if (!pure) fx.reset();
    }
}
void Core::all_off() {
    sus = false;
    susHeld.reset();
    midiHeld.reset();
    clapNotes.fill(HeldNote{});
    eng.allOff();
}
void Core::clap_note_on(int port, int channel, int key, int32_t id) {
    if (port != 0 || channel < 0 || channel >= 16 || key < 0 || key >= 128 || id < -1) return;
    HeldNote* free = nullptr;
    HeldNote* released = nullptr;
    for (auto& held : clapNotes) {
        if (held.key == key && held.channel == channel && held.port == port && held.id == id) {
            held.down = true;
            note(key, true);
            return;
        }
        if (held.key < 0 && !free) free = &held;
        if (!held.down && !released) released = &held;
    }
    auto* slot = free ? free : released;
    if (!slot) return;
    *slot = {port, channel, key, id, true};
    note(key, true);
}
void Core::clap_note_end(int port, int channel, int key, int32_t id, bool choke) {
    if (port < -1 || port > 0 || channel < -1 || channel >= 16 ||
        key < -1 || key >= 128 || id < -1) return;
    std::bitset<128> released, stillHeld;
    for (auto& held : clapNotes) {
        if (held.key < 0) continue;
        const int pitch = p800::fold_key(held.key);
        if ((held.down || choke) && (key == -1 || held.key == key) &&
            (channel == -1 || held.channel == channel) && (port == -1 || held.port == port) &&
            (id == -1 || held.id == id)) {
            released.set(pitch);
            if (choke) held = HeldNote{};
            else held.down = false;
        } else if (held.down) stillHeld.set(pitch);
    }
    released &= ~stillHeld;
    for (int k = p800::KEY_LO; k <= p800::KEY_HI; ++k) if (released.test(k)) {
        if (choke) { susHeld.reset(k); eng.choke(k); }
        else note(k, false);
    }
}
void Core::note(int key, bool on) {
    if (key < 0 || key >= 128) return;
    key = p800::fold_key(key);
    if (on) { susHeld.reset(key); eng.noteOn(key); return; }
    if (sus) { susHeld.set(key); return; }
    eng.noteOff(key);
}
void Core::midi(uint8_t st, uint8_t d1, uint8_t d2) {
    const int t = st & 0xF0;
    d1 &= 0x7F;
    d2 &= 0x7F;
    if (t == 0x90 && d2) { midiHeld.set(d1); note(d1, true); return; }
    if (t == 0x80 || t == 0x90) {
        midiHeld.reset(d1);
        const int target = p800::fold_key(d1);
        for (int k = 0; k < 128; ++k)
            if (midiHeld.test((size_t)k) && p800::fold_key(k) == target) return;
        note(d1, false);
        return;
    }
    if (t == 0xE0) eng.setBend(d2);
    else if (t == 0xB0 && d1 == 1) eng.setMod(d2);
    else if (t == 0xB0 && d1 == 64) {
        sus = d2 >= 64;
        if (!sus) {
            for (int key = 0; key < 128; ++key) if (susHeld.test(key)) eng.noteOff(key);
            susHeld.reset();
        }
    }
    else if (t == 0xB0 && (d1 == 120 || d1 == 123)) all_off();
}
void Core::set_host_tempo(double bpm, bool playing, double beats) {
    eng.setTempo(bpm);
    if (playing && std::isfinite(beats)) eng.setClockBeats(beats);
}

bool Core::set_panel_parameter(unsigned index, double value, bool record) {
    if (index >= parameter_count()) return false;
    const int units = Parameters[index].units(value);
    if (!record) panelChanges[index].store(false, std::memory_order_relaxed);
    if (parameterValues[index].exchange(units, std::memory_order_relaxed) == units) return false;
    if (record) {
        panelValues[index].store(units, std::memory_order_relaxed);
        panelChanges[index].store(true, std::memory_order_release);
        panelDirty.store(true, std::memory_order_release);
    }
    return true;
}

bool Core::apply_panel_parameters(const Json& values, ParameterGroup group, const std::string& key, bool record) {
    bool changed = false;
    for (unsigned i = 0; i < parameter_count(); ++i) {
        const auto& parameter = Parameters[i];
        if (parameter.section() != group || (!key.empty() && key != parameter.key)) continue;
        const bool inverted = parameter.id == 48;
        double fallback = parameter.plain(parameter.initial);
        if (inverted) fallback = 1 - fallback;
        // Early presets used one MG1 pitch depth for both oscillators.
        if (parameter.id == 133 || parameter.id == 134) fallback = values["v_mg1dco"].num(fallback);
        const double raw = values[parameter.key].num(fallback);
        const double plain = std::isfinite(raw) ? (inverted ? 1 - raw : raw) : parameter.plain(parameter.initial);
        changed |= set_panel_parameter(i, plain, record);
    }
    return changed;
}

std::string Core::state_parameters(ParameterGroup group) const {
    Json values;
    values.type = Json::Obj;
    for (unsigned i = 0; i < parameter_count(); ++i) {
        const auto& parameter = Parameters[i];
        if (parameter.section() != group) continue;
        auto& value = values.o[parameter.key];
        value.type = Json::Num;
        value.n = parameter.id == 48 ? 1 - parameter_value(i) : parameter_value(i);
    }
    return json_dump(values);
}
std::string Core::state_program() const {
    return parameterStateChanged.load(std::memory_order_relaxed) ? state_parameters(ParameterGroup::Program) : "null";
}
std::string Core::state_object_json() const {
    return "{\"prog\":" + state_program() +
           ",\"voice\":" + state_parameters(ParameterGroup::Voice) +
           ",\"fx\":" + state_parameters(ParameterGroup::FX) +
           ",\"b\":" + std::to_string(stB) + ",\"s\":" + std::to_string(stS) +
           ",\"led\":" + json_quote(stLed) + ",\"name\":" + json_quote(stName) + "}";
}
void Core::send_parameter_values() {
    const int tuneIdx = parameter_index(90), volIdx = parameter_index(91);
    const double tune = tuneIdx >= 0 ? parameter_value((unsigned)tuneIdx) : 440.0;
    const double vol = volIdx >= 0 ? parameter_value((unsigned)volIdx) : 0.0;
    if (js) js("hostParams(" + state_parameters(ParameterGroup::Program) + "," +
               state_parameters(ParameterGroup::FX) + "," + state_parameters(ParameterGroup::Voice) + "," +
               json_num(tune) + "," + json_num(vol) + ")");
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
    const auto coreAlive = alive;
    std::string path = platform::pick_open({"wav", "aif", "aiff", "syx"});
    if (!coreAlive->load(std::memory_order_acquire) || path.empty()) return;
    fs::path fp = fs::u8path(path); std::string ext = fp.extension().u8string(), base = fp.stem().u8string();
    for (auto& c : ext) if ((unsigned char)c >= 'A' && (unsigned char)c <= 'Z') c = (char)(c + ('a' - 'A'));
    for (auto& c : base) if ((unsigned char)c >= 'a' && (unsigned char)c <= 'z') c = (char)(c - ('a' - 'A'));
    p8imp::Result r;
    if (ext == ".syx") {
        std::ifstream f(fp, std::ios::binary);
        std::vector<uint8_t> data;
        if (p8imp::read_bounded(f, data, p8imp::MaxSysExBytes)) r = p8imp::decode_sysex(data);
        else r.msg = "cannot read the SysEx file or file too large";
    }
    else { std::vector<float> x; double fsr = 0; if (!platform::read_audio(path, x, fsr)) r.msg = "cannot read the audio file"; else r = p8imp::decode_tape(x, fsr); }
    auto utf8_prefix = [](const std::string& s, size_t maxBytes) {
        if (s.size() <= maxBytes) return s;
        size_t n = maxBytes;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) --n;
        return s.substr(0, n);
    };
    const std::string shortBase = utf8_prefix(base, 12);
    std::string arr = "[";
    for (size_t i = 0; i < r.progs.size(); i++) { int num = (int)(i / 8 + 1) * 10 + (int)(i % 8) + 1; if (i) arr += ",";
        arr += prog_json(r.progs[i], num, shortBase + " " + std::to_string(num)); }
    arr += "]";
    if (!coreAlive->load(std::memory_order_acquire)) return;
    if (js) js("imported({\"name\":" + json_quote(base) + ",\"msg\":" + json_quote(r.msg) + ",\"progs\":" + arr + "})");
}

void Core::handle_json(const std::string& msg) {
    if (msg.size() <= 2 * p8imp::MaxStateBytes) handle(Json::parse(msg));
}

void Core::handle(const Json& msg) {
    const std::string t = msg["t"].str();
    if (t == "ready") {   // panel loaded: user banks, tuning, volume and the saved sound
        std::string user = "null";
        const std::string path = user_file();
        if (!path.empty()) {
            std::lock_guard<std::mutex> fl(user_file_mutex());
            std::ifstream f(fs::u8path(path), std::ios::binary);
            std::string raw;
            if (p8imp::read_bounded(f, raw, p8imp::MaxStateBytes)) {
                const auto bank = Json::parse(raw);
                if (bank.type == Json::Obj || bank.type == Json::Arr) user = json_dump(bank);
            }
        }
        std::string jsCmd;
        std::function<void(const std::string&)> jsCallback;
        {
            std::lock_guard<std::mutex> l(controlMutex);
            const int tuneIdx = parameter_index(90), volIdx = parameter_index(91);
            const double tune = tuneIdx >= 0 ? parameter_value((unsigned)tuneIdx) : 440.0;
            const double vol = volIdx >= 0 ? parameter_value((unsigned)volIdx) : 0.0;
            const std::string payload = "{\"user\":" + user +
                                        ",\"tune\":" + json_num(tune) +
                                        ",\"vol\":" + json_num(vol) +
                                        ",\"state\":" + state_object_json() + "}";
            jsCmd = "hostInit(JSON.parse(" + json_quote(payload) + "))";
            jsCallback = js;
        }
        if (jsCallback) jsCallback(jsCmd);
        return;
    }
    if (t == "import") { do_import(); return; }
    if (t == "save_user_slot" || t == "save_user_bank") {
        const int first = pure ? 1 : 2;
        const int index = msg["bank"].i(-1);
        if (index < first || index >= 26) return;
        const bool wholeBank = t == "save_user_bank";
        const int slot = msg["slot"].i(-1);
        const auto& patches = msg["patches"];
        const auto& patch = msg["patch"];
        if (wholeBank) {
            if (patches.type != Json::Arr || patches.a.size() != 64) return;
            for (const auto& entry : patches.a)
                if (entry.type != Json::Obj && entry.type != Json::Null) return;
        } else if (slot < 0 || slot >= 64 || !msg.o.count("patch") ||
                   (patch.type != Json::Obj && patch.type != Json::Null)) return;
        const std::string path = user_file();
        const bool saved = [&] {
            if (path.empty()) return false;
            std::lock_guard<std::mutex> fl(user_file_mutex());
            const UserFileLock lock(fs::u8path(path + ".lock"));
            if (!lock) return false;
            const fs::path dst = fs::u8path(path);
            Json banks;
            banks.type = Json::Obj;
            std::error_code ec;
            if (fs::exists(dst, ec)) {
                std::ifstream f(dst, std::ios::binary);
                std::string raw;
                if (!p8imp::read_bounded(f, raw, p8imp::MaxStateBytes)) return false;
                auto previous = Json::parse(raw);
                if (previous.type == Json::Obj) banks = std::move(previous);
                else if (previous.type == Json::Arr) banks.o[std::string(1, char('A' + first))] = std::move(previous);
                else return false;
            } else if (ec) return false;
            auto& bank = banks.o[std::string(1, char('A' + index))];
            if (wholeBank) bank = patches;
            else {
                if (bank.type != Json::Null && bank.type != Json::Arr) return false;
                bank.type = Json::Arr;
                bank.a.resize(64);
                bank.a[slot] = patch;
            }
            const std::string data = json_dump(banks);
            if (data.size() > p8imp::MaxStateBytes) return false;
            const fs::path tmp = fs::u8path(path + ".tmp");
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            f << data;
            f.close();
            if (f) {
                fs::rename(tmp, dst, ec);
                if (!ec) return true;
            }
            fs::remove(tmp, ec);
            return false;
        }();
        if (!saved && js) js("hostUserWriteFailed()");
        return;
    }
    std::function<void(bool)> notifyChanged;
    bool notifyRecord = false;
    {
        std::lock_guard<std::mutex> l(controlMutex);
        if (t == "preset") {
            stB = std::clamp(msg["b"].i(), 0, 25); stS = std::clamp(msg["s"].i(), 0, 63); stName = msg["name"].str();
            char led[16]; snprintf(led, sizeof led, "%c-%d", 'A' + stB, msg["num"].i(11)); stLed = led;
            apply_panel_parameters(msg["p"], ParameterGroup::Program, {}, false);
            if (msg.has("voice")) apply_panel_parameters(msg["voice"], ParameterGroup::Voice, {}, false);
            if (msg.has("fx")) apply_panel_parameters(msg["fx"], ParameterGroup::FX, {}, false);
            parameterStateChanged.store(true, std::memory_order_relaxed);
            ++actions.presetRevision;
            publish();
            dirtyParameters.store(true, std::memory_order_release);
            notifyChanged = parameters_changed;
            notifyRecord = false;
        } else if (t == "edit" || t == "voice" || t == "fx") {
            const auto group = t == "edit" ? ParameterGroup::Program : t == "voice" ? ParameterGroup::Voice : ParameterGroup::FX;
            const auto& key = msg["key"].str();
            if (t == "edit") {
                if (msg.has("led")) stLed = msg["led"].str();
                if (msg.has("name")) stName = msg["name"].str();
            }
            parameterStateChanged.store(true, std::memory_order_relaxed);
            if (apply_panel_parameters(msg["p"], group, key, !key.empty())) {
                dirtyParameters.store(true, std::memory_order_release);
                notifyChanged = parameters_changed;
                notifyRecord = !key.empty();
            }
        } else if (t == "vol" || t == "a4") {
            const bool tune = t == "a4";
            const int index = parameter_index(tune ? 90 : 91);
            if (index < 0) return;
            const double value = tune ? bounded(msg["hz"].num(440), 415, 465, 440) :
                                        bounded(msg["db"].num(0), -96, MaxGainDb);
            if (!set_panel_parameter((unsigned)index, value, true)) return;
            dirtyParameters.store(true, std::memory_order_release);
            if (tune) platform::pref_set("tune", parameter_value((unsigned)index));
            notifyChanged = parameters_changed;
            notifyRecord = true;
        } else if (t == "panic") {
            ++actions.panicRevision;
            publish();
        }
    }
    if (notifyChanged) notifyChanged(notifyRecord);
}

std::string Core::get_state() {
    std::lock_guard<std::mutex> l(controlMutex);
    const int tuneIdx = parameter_index(90), volIdx = parameter_index(91);
    const double tune = tuneIdx >= 0 ? parameter_value((unsigned)tuneIdx) : 440.0;
    const double vol = volIdx >= 0 ? parameter_value((unsigned)volIdx) : 0.0;
    return "{\"v\":1,\"prog\":" + state_parameters(ParameterGroup::Program) + ",\"voice\":" + state_parameters(ParameterGroup::Voice) +
           ",\"fx\":" + state_parameters(ParameterGroup::FX) +
           ",\"b\":" + std::to_string(stB) + ",\"s\":" + std::to_string(stS) +
           ",\"led\":" + json_quote(stLed) + ",\"name\":" + json_quote(stName) +
           ",\"a4\":" + json_num(tune) +
           ",\"vol\":" + json_num(vol) + "}";
}
bool Core::set_state(const std::string& d) {
    if (d.size() > p8imp::MaxStateBytes) return false;
    const Json j = Json::parse(d);
    if (j.type != Json::Obj) return false;
    std::string jsCmd;
    std::function<void(const std::string&)> jsCallback;
    {
        std::lock_guard<std::mutex> l(controlMutex);
        if (j.o.count("prog")) {
            apply_panel_parameters(j["prog"], ParameterGroup::Program, {}, false);
            parameterStateChanged.store(true, std::memory_order_relaxed);
            ++actions.presetRevision;
        }
        if (j.o.count("voice")) apply_panel_parameters(j["voice"], ParameterGroup::Voice, {}, false);
        if (j.o.count("fx")) apply_panel_parameters(j["fx"], ParameterGroup::FX, {}, false);
        stB = std::clamp(j["b"].i(), 0, 25); stS = std::clamp(j["s"].i(), 0, 63);
        stLed = j["led"].str(); stName = j["name"].str();
        const int tuneIdx = parameter_index(90), volIdx = parameter_index(91);
        if (tuneIdx >= 0 && j.has("a4"))
            set_panel_parameter((unsigned)tuneIdx, bounded(j["a4"].num(440), 415, 465, 440), false);
        if (volIdx >= 0)
            set_panel_parameter((unsigned)volIdx, bounded(j["vol"].num(), -96, MaxGainDb), false);
        publish();
        dirtyParameters.store(true, std::memory_order_release);
        if (js) {
            const double tune = tuneIdx >= 0 ? parameter_value((unsigned)tuneIdx) : 440.0;
            const double vol = volIdx >= 0 ? parameter_value((unsigned)volIdx) : 0.0;
            const std::string payload = "{\"state\":" + state_object_json() +
                                        ",\"tune\":" + json_num(tune) +
                                        ",\"vol\":" + json_num(vol) + "}";
            jsCmd = "hostState(JSON.parse(" + json_quote(payload) + "))";
            jsCallback = js;
        }
    }
    if (jsCallback && !jsCmd.empty()) jsCallback(jsCmd);
    return true;
}

}  // namespace para

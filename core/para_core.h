// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// PARA/POLY-800 core: one synth instance (Poly-800 engine + delay / reverb + preset level + sustain) and the bridge to
// the panel (ui/panel.html). Portable C++17; OS bits in core/platform.h. The panel sends JSON messages (handle_json),
// the core answers with JavaScript (js callback, any thread - the GUI layer runs it on the UI thread).
// PURE build (PARA/POLY-800): the unit only - voice settings and effects from the panel are ignored.
#pragma once
#include <functional>
#include <mutex>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../engine/p800_dco.h"
#include "../engine/p800_fx.h"
#include "../engine/p800_tplimit.h"
#include "json.h"

namespace para {

// IDs are persisted by hosts and remain stable across versions.
enum class ParameterGroup { Program, Filter, Voice, FX, Tune, Volume, PresetGain };
using ParameterSetter = void (*)(p800::Prog&, p800::VoiceCfg&, int);

struct Parameter {
    unsigned id;
    const char* key;
    const char* name;
    const char* module;
    ParameterGroup group;
    int min, max, initial;
    ParameterSetter apply = nullptr;
    int fxIndex = -1;
    unsigned scale = 1;
    const char* const* labels = nullptr;

    double plain(int units) const { return (double)units / scale; }
    bool stepped() const { return scale == 1; }
    bool is_fx_enum() const { return labels != nullptr && max > 1; }
    int units(double value) const {
        return (int)std::lround(std::clamp(value, plain(min), plain(max)) * scale);
    }
    ParameterGroup section() const {
        if (group == ParameterGroup::Filter) return ParameterGroup::Program;
        if (group == ParameterGroup::PresetGain) return ParameterGroup::Voice;
        return group;
    }
};

template<int p800::Prog::*Field>
void set_prog(p800::Prog& p, p800::VoiceCfg&, int value) { p.*Field = value; }
template<int p800::VoiceCfg::*Field>
void set_voice(p800::Prog&, p800::VoiceCfg& v, int value) { v.*Field = value; }
template<auto Field, unsigned I>
void set_dco(p800::Prog& p, p800::VoiceCfg&, int value) { (p.*Field)[I] = value; }
template<auto Field, unsigned I, unsigned J>
void set_prog_cell(p800::Prog& p, p800::VoiceCfg&, int value) { (p.*Field)[I][J] = value; }

inline constexpr const char* Switch[] = {"Off", "On"};
inline constexpr const char* Octave[] = {"Low", "Mid", "High"};
inline constexpr const char* Wave[] = {"Square", "Saw"};
inline constexpr const char* DcoMode[] = {"Whole", "Double"};
inline constexpr const char* Track[] = {"Off", "Half", "Full"};
inline constexpr const char* Polarity[] = {"Down", "Up"};
inline constexpr const char* Trigger[] = {"Single", "Multi"};
inline constexpr const char* VoiceMode[] = {"Poly", "Mono", "Unison"};
inline constexpr const char* VoiceFilter[] = {"Paraphonic", "Polyphonic"};
inline constexpr const char* LfoWave[] = {"Triangle", "Square", "Saw", "Sine", "Sample & Hold"};
inline constexpr const char* DelayType[] = {"Tape", "BBD", "Digital"};
inline constexpr const char* ReverbType[] = {"Plate", "Hall", "Cloud"};

inline constexpr Parameter program(unsigned id, const char* key, const char* name, const char* module,
                                   int max, int initial, ParameterSetter set, const char* const* labels = nullptr) {
    return {id, key, name, module, ParameterGroup::Program, 0, max, initial, set, -1, 1, labels};
}
inline constexpr Parameter voice(unsigned id, const char* key, const char* name, const char* module,
                                 int min, int max, int initial, ParameterSetter set, const char* const* labels = nullptr) {
    return {id, key, name, module, ParameterGroup::Voice, min, max, initial, set, -1, 1, labels};
}
inline constexpr Parameter effect(unsigned id, const char* key, const char* name, const char* module,
                                  int max, int initial, p800fx::Parameter index, const char* const* labels = nullptr) {
    return {id, key, name, module, ParameterGroup::FX, 0, max, initial, nullptr, index, 1, labels};
}

inline constexpr Parameter Parameters[] = {
    {41, "cutoff", "Cutoff", "Filter", ParameterGroup::Filter, 0, 99, 99, set_prog<&p800::Prog::cutoff>},
    {42, "resonance", "Resonance", "Filter", ParameterGroup::Filter, 0, 15, 0, set_prog<&p800::Prog::res>},
    {48, "chorus_off", "Chorus", "", ParameterGroup::Filter, 0, 1, 0, set_prog<&p800::Prog::chorus>, -1, 1, Switch},
    program(11, "dco1_oct", "Octave", "DCO 1", 2, 1, set_dco<&p800::Prog::oct, 0>, Octave),
    program(12, "dco1_wave", "Waveform", "DCO 1", 1, 0, set_dco<&p800::Prog::wave, 0>, Wave),
    program(13, "dco1_16", "16'", "DCO 1", 1, 0, set_prog_cell<&p800::Prog::feet, 0, 0>, Switch),
    program(14, "dco1_8", "8'", "DCO 1", 1, 1, set_prog_cell<&p800::Prog::feet, 0, 1>, Switch),
    program(15, "dco1_4", "4'", "DCO 1", 1, 0, set_prog_cell<&p800::Prog::feet, 0, 2>, Switch),
    program(16, "dco1_2", "2'", "DCO 1", 1, 0, set_prog_cell<&p800::Prog::feet, 0, 3>, Switch),
    program(17, "dco1_level", "Level", "DCO 1", 31, 31, set_dco<&p800::Prog::level, 0>),
    program(21, "dco2_oct", "Octave", "DCO 2", 2, 1, set_dco<&p800::Prog::oct, 1>, Octave),
    program(22, "dco2_wave", "Waveform", "DCO 2", 1, 0, set_dco<&p800::Prog::wave, 1>, Wave),
    program(23, "dco2_16", "16'", "DCO 2", 1, 0, set_prog_cell<&p800::Prog::feet, 1, 0>, Switch),
    program(24, "dco2_8", "8'", "DCO 2", 1, 1, set_prog_cell<&p800::Prog::feet, 1, 1>, Switch),
    program(25, "dco2_4", "4'", "DCO 2", 1, 0, set_prog_cell<&p800::Prog::feet, 1, 2>, Switch),
    program(26, "dco2_2", "2'", "DCO 2", 1, 0, set_prog_cell<&p800::Prog::feet, 1, 3>, Switch),
    program(27, "dco2_level", "Level", "DCO 2", 31, 31, set_dco<&p800::Prog::level, 1>),
    program(18, "double", "DCO mode", "Oscillators", 1, 0, set_prog<&p800::Prog::dbl>, DcoMode),
    program(31, "interval", "Interval", "DCO 2", 12, 0, set_prog<&p800::Prog::interval>),
    program(32, "detune", "Detune", "DCO 2", 3, 0, set_prog<&p800::Prog::detune>),
    program(33, "noise", "Level", "Noise", 15, 0, set_prog<&p800::Prog::noiseLv>),
    program(43, "kbd_track", "Keyboard tracking", "Filter", 2, 0, set_prog<&p800::Prog::kbd>, Track),
    program(44, "eg_polarity", "Envelope polarity", "Filter", 1, 0, set_prog<&p800::Prog::egPol>, Polarity),
    program(45, "eg_int", "Envelope intensity", "Filter", 15, 0, set_prog<&p800::Prog::egInt>),
    program(46, "eg_trig", "Trigger", "Filter", 1, 1, set_prog<&p800::Prog::egTrig>, Trigger),
    program(81, "mg_freq", "Frequency", "MG", 15, 0, set_prog<&p800::Prog::mgFreq>),
    program(82, "mg_delay", "Delay", "MG", 15, 0, set_prog<&p800::Prog::mgDelay>),
    program(83, "mg_dco", "DCO depth", "MG", 15, 0, set_prog<&p800::Prog::mgDco>),
    program(84, "mg_vcf", "VCF depth", "MG", 15, 0, set_prog<&p800::Prog::mgVcf>),
    program(51, "deg1_attack", "Attack", "DEG 1", 31, 0, set_prog_cell<&p800::Prog::deg, 0, 0>),
    program(52, "deg1_decay", "Decay", "DEG 1", 31, 31, set_prog_cell<&p800::Prog::deg, 0, 1>),
    program(53, "deg1_break", "Break point", "DEG 1", 31, 31, set_prog_cell<&p800::Prog::deg, 0, 2>),
    program(54, "deg1_slope", "Slope", "DEG 1", 31, 31, set_prog_cell<&p800::Prog::deg, 0, 3>),
    program(55, "deg1_sustain", "Sustain", "DEG 1", 31, 31, set_prog_cell<&p800::Prog::deg, 0, 4>),
    program(56, "deg1_release", "Release", "DEG 1", 31, 0, set_prog_cell<&p800::Prog::deg, 0, 5>),
    program(61, "deg2_attack", "Attack", "DEG 2", 31, 0, set_prog_cell<&p800::Prog::deg, 1, 0>),
    program(62, "deg2_decay", "Decay", "DEG 2", 31, 31, set_prog_cell<&p800::Prog::deg, 1, 1>),
    program(63, "deg2_break", "Break point", "DEG 2", 31, 31, set_prog_cell<&p800::Prog::deg, 1, 2>),
    program(64, "deg2_slope", "Slope", "DEG 2", 31, 31, set_prog_cell<&p800::Prog::deg, 1, 3>),
    program(65, "deg2_sustain", "Sustain", "DEG 2", 31, 31, set_prog_cell<&p800::Prog::deg, 1, 4>),
    program(66, "deg2_release", "Release", "DEG 2", 31, 0, set_prog_cell<&p800::Prog::deg, 1, 5>),
    program(71, "deg3_attack", "Attack", "DEG 3", 31, 0, set_prog_cell<&p800::Prog::deg, 2, 0>),
    program(72, "deg3_decay", "Decay", "DEG 3", 31, 31, set_prog_cell<&p800::Prog::deg, 2, 1>),
    program(73, "deg3_break", "Break point", "DEG 3", 31, 31, set_prog_cell<&p800::Prog::deg, 2, 2>),
    program(74, "deg3_slope", "Slope", "DEG 3", 31, 31, set_prog_cell<&p800::Prog::deg, 2, 3>),
    program(75, "deg3_sustain", "Sustain", "DEG 3", 31, 31, set_prog_cell<&p800::Prog::deg, 2, 4>),
    program(76, "deg3_release", "Release", "DEG 3", 31, 0, set_prog_cell<&p800::Prog::deg, 2, 5>),
    {90, "a4", "Master tune", "", ParameterGroup::Tune, 4150, 4650, 4400, nullptr, -1, 10},
    {91, "vol", "Volume", "", ParameterGroup::Volume, -960, 60, 0, nullptr, -1, 10},

    effect(100, "dl_on", "Enabled", "Delay", 1, 0, p800fx::DelayOn, Switch),
    effect(101, "dl_type", "Type", "Delay", 2, 0, p800fx::DelayType, DelayType),
    effect(102, "dl_time", "Time", "Delay", 99, 39, p800fx::DelayTime),
    effect(103, "dl_fb", "Feedback", "Delay", 99, 35, p800fx::DelayFeedback),
    effect(104, "dl_tone", "Tone", "Delay", 99, 50, p800fx::DelayTone),
    effect(105, "dl_mix", "Mix", "Delay", 99, 25, p800fx::DelayMix),
    effect(110, "rv_on", "Enabled", "Reverb", 1, 0, p800fx::ReverbOn, Switch),
    effect(111, "rv_type", "Type", "Reverb", 2, 1, p800fx::ReverbType, ReverbType),
    effect(112, "rv_size", "Size", "Reverb", 99, 55, p800fx::ReverbSize),
    effect(113, "rv_pre", "Pre-delay", "Reverb", 99, 15, p800fx::ReverbPredelay),
    effect(114, "rv_damp", "Damping", "Reverb", 99, 40, p800fx::ReverbDamping),
    effect(115, "rv_mix", "Mix", "Reverb", 99, 25, p800fx::ReverbMix),
    effect(116, "rv_shim", "Shimmer", "Reverb", 99, 0, p800fx::ReverbShimmer),
    voice(120, "v_mode", "Mode", "Voice", 0, 2, 0, set_voice<&p800::VoiceCfg::mode>, VoiceMode),
    voice(121, "v_vcf", "Filter routing", "Voice", 0, 1, 0, set_voice<&p800::VoiceCfg::type>, VoiceFilter),
    voice(122, "v_spread", "Spread", "Voice", 0, 10, 0, set_voice<&p800::VoiceCfg::spread>),
    voice(123, "v_drift", "Drift", "Voice", 0, 10, 1, set_voice<&p800::VoiceCfg::drift>),
    voice(124, "v_porta", "Portamento", "Voice", 0, 10, 0, set_voice<&p800::VoiceCfg::porta>),
    voice(125, "v_unin", "Unison voices", "Voice", 2, 8, 8, set_voice<&p800::VoiceCfg::unin>),
    voice(126, "v_udet", "Unison detune", "Voice", 0, 10, 3, set_voice<&p800::VoiceCfg::udet>),
    voice(127, "v_uwid", "Unison width", "Voice", 0, 10, 5, set_voice<&p800::VoiceCfg::uwid>),
    voice(128, "v_mgsync", "Sync", "MG", 0, 1, 0, set_voice<&p800::VoiceCfg::mgsync>, Switch),
    voice(129, "v_mg1sync", "Sync", "MG 1", 0, 1, 0, set_voice<&p800::VoiceCfg::mg1sync>, Switch),
    voice(130, "v_mg1wave", "Waveform", "MG 1", 0, 4, 0, set_voice<&p800::VoiceCfg::mg1wave>, LfoWave),
    voice(131, "v_mg1freq", "Frequency", "MG 1", 0, 15, 6, set_voice<&p800::VoiceCfg::mg1freq>),
    voice(132, "v_mg1delay", "Delay", "MG 1", 0, 15, 0, set_voice<&p800::VoiceCfg::mg1delay>),
    voice(133, "v_mg1dco1", "DCO 1 depth", "MG 1", 0, 15, 0, set_voice<&p800::VoiceCfg::mg1dco1>),
    voice(134, "v_mg1dco2", "DCO 2 depth", "MG 1", 0, 15, 0, set_voice<&p800::VoiceCfg::mg1dco2>),
    voice(135, "v_mg1vcf", "VCF depth", "MG 1", 0, 15, 0, set_voice<&p800::VoiceCfg::mg1vcf>),
    voice(136, "v_mg1amp", "Amplitude depth", "MG 1", 0, 15, 0, set_voice<&p800::VoiceCfg::mg1amp>),
    {137, "v_gain", "Preset gain", "Voice", ParameterGroup::PresetGain, -960, 60, 0, nullptr, -1, 10},
};
inline constexpr unsigned ParameterCount = sizeof(Parameters) / sizeof(*Parameters);
inline constexpr unsigned PureParameterCount = 49;
static_assert(Parameters[PureParameterCount - 1].group == ParameterGroup::Volume);
static_assert(Parameters[PureParameterCount].group == ParameterGroup::FX);

class Core {
public:
    struct NoteRef {
        int port = -1, channel = -1, key = -1;
        int32_t id = -1;
    };

    explicit Core(bool pure);
    ~Core();
    // web view bridge (UI thread). Set it with set_js(): the editor can open or close while the host restores
    // state on another thread, so every read takes a copy under jsMutex and calls it outside the lock.
    std::function<void(const std::string&)> js;
    void set_js(std::function<void(const std::string&)> callback) {
        std::lock_guard<std::mutex> l(jsMutex);
        js = std::move(callback);
    }
    std::function<void(const std::string&)> js_callback() {
        std::lock_guard<std::mutex> l(jsMutex);
        return js;
    }
    void call_js(const std::string& command) {
        if (auto callback = js_callback()) callback(command);
    }
    void handle(const Json& m);
    void handle_json(const std::string& m);
    // audio (render thread)
    void set_sample_rate(double sr);
    void begin_block();
    void reset();
    unsigned parameter_count() const { return pure ? PureParameterCount : ParameterCount; }
    int parameter_index(unsigned id) const;
    // How long the output can keep sounding after the last note-off for the current settings (seconds, without the
    // output latency): the slowest DEG release plus the delay and reverb tails, an upper bound for the -100 dBFS
    // silence a host waits for. Lock-free; callable from the main and audio threads.
    double tail_seconds() const;
    double parameter_value(unsigned index) const;
    double panel_parameter_value(unsigned index) const {
        return index < ParameterCount ? Parameters[index].plain(panelValues[index].load(std::memory_order_relaxed)) : 0.0;
    }
    bool set_host_parameter(unsigned index, double value);
    bool take_panel_change(unsigned index) { return index < ParameterCount && panelChanges[index].exchange(false, std::memory_order_acquire); }
    bool has_panel_changes() const { return panelDirty.load(std::memory_order_relaxed); }
    void clear_panel_dirty() { panelDirty.exchange(false, std::memory_order_acquire); }
    void retry_panel_changes() { panelDirty.store(true, std::memory_order_release); }
    void sync_audio_parameters();
    bool poll_param_ui();
    void send_parameter_values();
    std::function<void(bool)> parameters_changed;
    std::function<void()> state_changed;
    void render(float* L, float* R, int n);
    // Total output latency reported to hosts: oscillator/decimator delay plus the true-peak limiter look-ahead.
    static constexpr int latency_samples() { return p800::Dco::latencyHostSamples() + p800::TruePeakLimiter::latency(); }
    void note(int key, bool on);
    void clap_note_on(int port, int channel, int key, int32_t id);
    void clap_note_end(int port, int channel, int key, int32_t id, bool choke);
    bool peek_ended_note(NoteRef& out) const;
    void consume_ended_note();
    bool pop_ended_note(NoteRef& out);
    void midi(uint8_t st, uint8_t d1, uint8_t d2);          // notes, pitch bend, CC1 (joystick), CC64 (sustain), CC120/123
    void set_host_tempo(double bpm, bool playing, double beats);   // beats: song position (quarter notes) for MG sync
    // plugin state: the current sound (program, voice settings, effects), its bank slot / name, the volume
    std::string get_state();
    bool set_state(const std::string& d);
private:
    struct ControlSnapshot {
        std::array<int, ParameterCount> values{};
        std::array<uint64_t, ParameterCount> seq{};
        uint64_t presetRevision = 0, panicRevision = 0;
    };
    // A single producer (serialized control calls) and a single audio consumer.
    // Each side owns a slot. The atomic slot holds the latest publication and its dirty bit.
    static constexpr unsigned Pending = 4;
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    std::mutex controlMutex;
    std::mutex jsMutex;   // guards js only; may be taken inside controlMutex, never the other way round
    ControlSnapshot snapshot;
    std::array<ControlSnapshot, 3> mailbox;
    std::atomic<unsigned> readySlot{1};
    unsigned writeSlot = 2, readSlot = 0;
    uint64_t appliedPresetRevision = 0, appliedPanicRevision = 0;
    std::array<uint64_t, ParameterCount> appliedUiSeq{};

    static_assert(std::atomic<int>::is_always_lock_free);
    std::array<std::atomic<int>, ParameterCount> publishedValues, hostValues, panelValues;
    std::array<int, ParameterCount> appliedParameters{};
    static_assert(std::atomic<bool>::is_always_lock_free);
    std::array<std::atomic<bool>, ParameterCount> hostDirty{}, panelChanges{};
    std::atomic<bool> dirtyHost{false}, panelDirty{false}, parameterStateChanged{false}, paramUiDirty{false};
    uint64_t paramUiMs = 0;

    bool pure;
    p800::Dco eng; p800fx::FX fx; p800::TruePeakLimiter truePeak;
    p800::Prog program;
    p800::VoiceCfg voiceConfig;
    float volume = 1, presetGain = 1;
    float outputGain = 1, gainSmoothing = 1;
    struct HeldNote {
        int port = -1, channel = -1, key = -1;
        int32_t id = -1;
        bool down = false;
    };
    static constexpr unsigned EndedCapacity = 256;
    std::array<HeldNote, 128> clapNotes{};
    std::array<NoteRef, EndedCapacity> endedNotes{};
    unsigned endedHead = 0, endedTail = 0;
    bool sus = false;
    std::bitset<128> susHeld;
    std::array<std::bitset<128>, 16> midiHeld{};
    std::string stLed = "INIT", stName = "INIT PROGRAM"; int stB = 0, stS = 0;   // last sound, as the panel sent it (JSON)
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    std::string user_file() const;
    bool set_panel_parameter(unsigned index, double value, bool record);
    bool apply_panel_parameters(const Json& values, ParameterGroup group, const std::string& key, bool record);
    std::string state_parameters(ParameterGroup group) const;
    std::string state_program() const;
    std::string state_object_json() const;
    void apply_parameter_value(unsigned index, int value, bool& programChanged, bool& filterChanged, bool& voiceChanged);
    void finish_audio_parameter_sync(bool preset, bool programChanged, bool filterChanged, bool voiceChanged);
    void sync_host_parameters();
    void push_ended_note(int port, int channel, int key, int32_t id);
    void collect_ended_notes();
    bool key_still_held(int foldedPitch) const;
    void publish();
    void do_import();
    void all_off();
    void all_sound_off();
    void load_default_program();
};

std::string json_dump(const Json& j);

}  // namespace para

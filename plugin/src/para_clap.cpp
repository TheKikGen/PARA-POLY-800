// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800 (plugin glue from PRO8)
// PARA/POLY-800 as a CLAP plugin (VST3 / AU through clap-wrapper): instrument, stereo out, notes (CLAP + MIDI), host tempo
// and position (MG sync), state (the current sound), GUI = ui/panel.html in the system web view (plugin/src/gui.h).
// PARA_PURE = 1: PARA/POLY-800 (the unit only), 0: PARA/POLY-800EX.
#include <clap/clap.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <new>
#include <string>
#include "../../core/para_core.h"
#include "../../core/p8_import.h"
#include "gui.h"

#ifndef PARA_PURE
#define PARA_PURE 0
#endif
#if PARA_PURE
#define PARA_ID "com.mtzvfilm.parapoly800"
#define PARA_NAME "PARA/POLY-800"
#define PARA_DESC "Poly-800 model (the original instrument)"
static const uint32_t STAGE_H = 560;
#else
#define PARA_ID "com.mtzvfilm.parapoly800ex"
#define PARA_NAME "PARA/POLY-800EX"
#define PARA_DESC "Poly-800 model with extensions (poly VCFs, unison, MG1, delay, reverb)"
static const uint32_t STAGE_H = 850;
#endif
#ifndef PARA_VERSION
#define PARA_VERSION "0.2"
#endif

namespace fs = std::filesystem;
static std::string& resources_dir() { static std::string s; return s; }   // function-local: see the AU note in PRO8

struct ParaPlugin {
    clap_plugin_t plugin;
    const clap_host_t* host;
    para::Core* core = nullptr;
    const clap_host_params_t* hostParams = nullptr;
    const clap_host_state_t* hostState = nullptr;
    const clap_host_tail_t* hostTail = nullptr;
    double sampleRate = 48000;
    uint32_t reportedTail = 0;                     // audio thread: the tail the host was last told about
    std::atomic<unsigned> mainUpdates{0};
    enum class GestureStage { Begin, Value, End };
    GestureStage gestureStage = GestureStage::Begin;
    unsigned gestureIndex = para::ParameterCount;
    double gestureValue = 0;
    paragui::View* view = nullptr;
    uint32_t w = 1280, h = 1280 * STAGE_H / 1600;
};
static ParaPlugin* P(const clap_plugin_t* p) noexcept {
    return p ? static_cast<ParaPlugin*>(p->plugin_data) : nullptr;
}
static para::Core* core_of(const clap_plugin_t* p) noexcept {
    ParaPlugin* pl = P(p);
    return pl ? pl->core : nullptr;
}

static const char* FEATURES[] = {CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, nullptr};
static const clap_plugin_descriptor_t DESC = {CLAP_VERSION, PARA_ID, PARA_NAME, "mtzvfilm", "https://instagram.com/mtzv_film", "", "",
                                              PARA_VERSION, PARA_DESC, FEATURES};

// ---------------------------------------------------------------- ports
static uint32_t ap_count(const clap_plugin_t*, bool is_input) { return is_input ? 0 : 1; }
static bool ap_get(const clap_plugin_t*, uint32_t index, bool is_input, clap_audio_port_info_t* info) {
    if (is_input || index || !info) return false;
    info->id = 0; std::snprintf(info->name, sizeof info->name, "Output"); info->channel_count = 2; info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->port_type = CLAP_PORT_STEREO; info->in_place_pair = CLAP_INVALID_ID; return true;
}
static const clap_plugin_audio_ports_t AUDIO_PORTS = {ap_count, ap_get};
static uint32_t np_count(const clap_plugin_t*, bool is_input) { return is_input ? 1 : 0; }
static bool np_get(const clap_plugin_t*, uint32_t index, bool is_input, clap_note_port_info_t* info) {
    if (!is_input || index || !info) return false;
    info->id = 0; info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::snprintf(info->name, sizeof info->name, "Notes"); return true;
}
static const clap_plugin_note_ports_t NOTE_PORTS = {np_count, np_get};

// ---------------------------------------------------------------- state
static bool st_save(const clap_plugin_t* p, const clap_ostream_t* s) {
    para::Core* core = core_of(p);
    if (!core || !s || !s->write) return false;
    try {
        std::string d = core->get_state();
        if (d.size() > p8imp::MaxStateBytes) return false;
        const uint8_t* b = (const uint8_t*)d.data(); int64_t left = (int64_t)d.size();
        while (left > 0) { int64_t k = s->write(s, b, (uint64_t)left); if (k <= 0 || k > left) return false; b += k; left -= k; }
        return true;
    } catch (...) {
        return false;
    }
}
static bool st_load(const clap_plugin_t* p, const clap_istream_t* s) {
    ParaPlugin* pl = P(p);
    if (!pl || !pl->core || !s || !s->read) return false;
    try {
        std::string d; char buf[4096];
        for (;;) {
            const int64_t count = s->read(s, buf, sizeof buf);
            if (count < 0 || count > (int64_t)sizeof buf || (size_t)count > p8imp::MaxStateBytes - d.size()) return false;
            if (!count) break;
            d.append(buf, (size_t)count);
        }
        if (!pl->core->set_state(d)) return false;
        if (pl->hostParams && pl->hostParams->rescan) pl->hostParams->rescan(pl->host, CLAP_PARAM_RESCAN_VALUES);
        return true;
    } catch (...) {
        return false;
    }
}
static const clap_plugin_state_t STATE = {st_save, st_load};

// ---------------------------------------------------------------- GUI
static bool gui_supported(const clap_plugin_t*, const char* api, bool floating) {
    return !floating && api && !strcmp(api, paragui::window_api());
}
static bool gui_preferred(const clap_plugin_t*, const char** api, bool* floating) {
    if (!api || !floating) return false;
    *api = paragui::window_api(); *floating = false; return true;
}
static bool gui_create(const clap_plugin_t* p, const char* api, bool floating) {
    ParaPlugin* pl = P(p);
    if (!pl || !pl->core || floating || !api || strcmp(api, paragui::window_api())) return false;
    if (pl->view) return true;
    try {
        pl->view = paragui::create(pl->core, resources_dir(), pl->w, pl->h);
        return pl->view != nullptr;
    } catch (...) {
        pl->view = nullptr;
        return false;
    }
}
static void gui_destroy(const clap_plugin_t* p) {
    ParaPlugin* pl = P(p);
    if (!pl) return;
    try { paragui::destroy(pl->view); } catch (...) {}
    pl->view = nullptr;
}
static bool gui_set_scale(const clap_plugin_t*, double) { return false; }
static bool gui_get_size(const clap_plugin_t* p, uint32_t* w, uint32_t* h) {
    const ParaPlugin* pl = P(p);
    if (!pl || !w || !h) return false;
    *w = pl->w; *h = pl->h; return true;
}
static bool gui_can_resize(const clap_plugin_t*) { return true; }
static bool gui_get_resize_hints(const clap_plugin_t*, clap_gui_resize_hints_t* r) {
    if (!r) return false;
    r->can_resize_horizontally = r->can_resize_vertically = true; r->preserve_aspect_ratio = true; r->aspect_ratio_width = 1600; r->aspect_ratio_height = STAGE_H; return true;
}
static bool gui_adjust_size(const clap_plugin_t* p, uint32_t* w, uint32_t* h) {
    const ParaPlugin* pl = P(p);
    if (!pl || !w || !h) return false;
    uint32_t width = *w, height = *h;
    if (width == pl->w && height != pl->h) {
        const double scaled = std::round(std::clamp((double)height, 1.0, 16384.0) * 1600.0 / (double)STAGE_H);
        width = (uint32_t)std::lround(scaled);
    }
    width = std::clamp<uint32_t>(width, 800u, 16384u);
    *w = width;
    *h = (uint32_t)std::lround((double)width * (double)STAGE_H / 1600.0);
    return true;
}
static bool gui_set_size(const clap_plugin_t* p, uint32_t w, uint32_t h) {
    ParaPlugin* pl = P(p);
    if (!pl || w == 0 || h == 0) return false;
    pl->w = w; pl->h = h;
    try { paragui::set_size(pl->view, w, h); } catch (...) {}
    return true;
}
static bool gui_set_parent(const clap_plugin_t* p, const clap_window_t* win) {
    ParaPlugin* pl = P(p);
    if (!pl) return false;
    try { return paragui::set_parent(pl->view, win); } catch (...) { return false; }
}
static bool gui_set_transient(const clap_plugin_t*, const clap_window_t*) { return false; }
static void gui_suggest_title(const clap_plugin_t*, const char*) {}
static bool gui_show(const clap_plugin_t* p) {
    ParaPlugin* pl = P(p);
    if (!pl || !pl->view) return false;
    try { paragui::set_visible(pl->view, true); } catch (...) { return false; }
    return true;
}
static bool gui_hide(const clap_plugin_t* p) {
    ParaPlugin* pl = P(p);
    if (!pl || !pl->view) return false;
    try { paragui::set_visible(pl->view, false); } catch (...) { return false; }
    return true;
}
static const clap_plugin_gui_t GUI = {gui_supported, gui_preferred, gui_create, gui_destroy, gui_set_scale, gui_get_size, gui_can_resize,
                                      gui_get_resize_hints, gui_adjust_size, gui_set_size, gui_set_parent, gui_set_transient, gui_suggest_title, gui_show, gui_hide};

// ---------------------------------------------------------------- parameters and latency
static void request_main(ParaPlugin* pl, unsigned update) {
    if (!pl || !pl->host || !pl->host->request_callback) return;
    if (!pl->mainUpdates.fetch_or(update, std::memory_order_acq_rel))
        pl->host->request_callback(pl->host);
}
static uint32_t param_count(const clap_plugin_t* p) {
    const para::Core* core = core_of(p);
    return core ? core->parameter_count() : (PARA_PURE ? para::PureParameterCount : para::ParameterCount);
}
static bool param_info(const clap_plugin_t* p, uint32_t index, clap_param_info_t* info) {
    if (!p || !info || index >= param_count(p)) return false;
    const auto& param = para::Parameters[index];
    *info = {};
    info->id = param.id;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_REQUIRES_PROCESS;
    if (param.stepped()) info->flags |= CLAP_PARAM_IS_STEPPED;
    if (param.labels) info->flags |= CLAP_PARAM_IS_ENUM;
    info->min_value = param.plain(param.min);
    info->max_value = param.plain(param.max);
    info->default_value = param.plain(param.initial);
    std::snprintf(info->name, sizeof info->name, "%s", param.name);
    std::snprintf(info->module, sizeof info->module, "%s", param.module);
    return true;
}
static bool param_value(const clap_plugin_t* p, clap_id id, double* value) {
    const para::Core* core = core_of(p);
    if (!core || !value) return false;
    const int index = core->parameter_index(id);
    if (index < 0) return false;
    *value = core->parameter_value(index);
    return true;
}
static const char* param_unit(const para::Parameter& param) {
    return param.group == para::ParameterGroup::Tune ? " Hz" : param.scale > 1 ? " dB" : "";
}
static bool param_to_text(const clap_plugin_t* p, clap_id id, double value, char* out, uint32_t size) {
    const para::Core* core = core_of(p);
    if (!core) return false;
    const int index = core->parameter_index(id);
    if (index < 0 || !std::isfinite(value) || !out || !size) return false;
    const auto& param = para::Parameters[index];
    const int units = param.units(value);
    int written = -1;
    if (param.labels) {
        written = std::snprintf(out, size, "%s", param.labels[units - param.min]);
    } else if (param.stepped()) {
        written = std::snprintf(out, size, "%d", units);
    } else {
        const long long au = units < 0 ? -(long long)units : (long long)units;
        const long long whole = au / param.scale;
        const long long frac = au % param.scale;
        written = std::snprintf(out, size, "%s%lld.%lld%s", units < 0 ? "-" : "", whole, frac, param_unit(param));
    }
    return written >= 0 && (uint32_t)written < size;
}
static bool same_text(const char* a, const char* b) {   // ASCII case-insensitive equality
    for (; *a && *b; ++a, ++b)
        if (std::tolower((unsigned char)*a) != std::tolower((unsigned char)*b)) return false;
    return *a == *b;
}
static bool param_from_text(const clap_plugin_t* p, clap_id id, const char* text, double* value) {
    const para::Core* core = core_of(p);
    if (!core) return false;
    try {
        const int index = core->parameter_index(id);
        if (index < 0 || !text || !value) return false;
        const auto& param = para::Parameters[index];
        // Hosts pass what the user typed: accept surrounding whitespace and any letter case ("ON", "plate", "3 db").
        std::string trimmed(text);
        const auto first = trimmed.find_first_not_of(" \t");
        if (first == std::string::npos) return false;
        trimmed = trimmed.substr(first, trimmed.find_last_not_of(" \t") - first + 1);
        if (param.labels)
            for (int i = param.min; i <= param.max; ++i)
                if (same_text(trimmed.c_str(), param.labels[i - param.min])) { *value = param.plain(i); return true; }
        const char* s = trimmed.c_str();
        const bool plus = *s == '+';
        if (plus) ++s;
        const size_t avail = std::strlen(s);
        size_t len = 0;
        double v = 0;
        if (!para::detail::scan_json_number(s, avail, len) || !para::detail::parse_json_double(s, len, v)) return false;
        const char* end = s + len;
        const char* unit = param_unit(param);
        const char* trimmedUnit = unit;
        while (*trimmedUnit == ' ') ++trimmedUnit;
        if (*end && !same_text(end, unit) && (*trimmedUnit == '\0' || !same_text(end, trimmedUnit))) return false;
        if (!std::isfinite(v) || v < param.plain(param.min) || v > param.plain(param.max)) return false;
        if (param.stepped() && v != std::floor(v)) return false;   // a step count, not a value to round
        *value = param.plain(param.units(v));
        return true;
    } catch (...) {
        return false;
    }
}
static void receive_param(ParaPlugin* pl, const clap_event_param_value_t& event, bool immediateUi) {
    if (event.note_id != -1 || event.port_index != -1 || event.channel != -1 || event.key != -1) return;
    const int index = pl->core->parameter_index(event.param_id);
    if (index >= 0 && pl->core->set_host_parameter(index, event.value) && immediateUi) request_main(pl, 1);
}
static void send_ended_notes(ParaPlugin* pl, const clap_output_events_t* out) {
    if (!pl || !pl->core || !out || !out->try_push) return;
    para::Core::NoteRef ref;
    while (pl->core->peek_ended_note(ref)) {
        clap_event_note_t ev{};
        ev.header = {sizeof ev, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_END, 0};
        ev.note_id = ref.id;
        ev.port_index = (int16_t)ref.port;
        ev.channel = (int16_t)ref.channel;
        ev.key = (int16_t)ref.key;
        ev.velocity = 0.0;
        if (!out->try_push(out, &ev.header)) return;
        pl->core->consume_ended_note();
    }
}
static bool send_gesture(ParaPlugin* pl, const clap_output_events_t* out) {
    using Stage = ParaPlugin::GestureStage;
    const clap_id id = para::Parameters[pl->gestureIndex].id;
    clap_event_param_gesture_t gesture{};
    gesture.header = {sizeof gesture, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_GESTURE_BEGIN, CLAP_EVENT_IS_LIVE};
    gesture.param_id = id;
    if (pl->gestureStage == Stage::Begin) {
        if (!out->try_push(out, &gesture.header)) return false;
        pl->gestureStage = Stage::Value;
    }
    if (pl->gestureStage == Stage::Value) {
        clap_event_param_value_t event{};
        event.header = {sizeof event, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, CLAP_EVENT_IS_LIVE};
        event.param_id = id;
        event.note_id = event.port_index = event.channel = event.key = -1;
        event.value = pl->gestureValue;
        if (!out->try_push(out, &event.header)) return false;
        pl->gestureStage = Stage::End;
    }
    gesture.header.type = CLAP_EVENT_PARAM_GESTURE_END;
    if (!out->try_push(out, &gesture.header)) return false;
    pl->gestureStage = Stage::Begin;
    pl->gestureIndex = para::ParameterCount;
    return true;
}
static void send_panel_changes(ParaPlugin* pl, const clap_output_events_t* out) {
    if (!out) return;
    if (pl->gestureIndex != para::ParameterCount && !send_gesture(pl, out)) {
        request_main(pl, 2);
        return;
    }
    if (!pl->core->has_panel_changes()) return;
    pl->core->clear_panel_dirty();
    for (unsigned i = 0; i < param_count(&pl->plugin); ++i) {
        if (!pl->core->take_panel_change(i)) continue;
        pl->gestureIndex = i;
        pl->gestureValue = pl->core->panel_parameter_value(i);
        if (!send_gesture(pl, out)) {
            pl->core->retry_panel_changes();
            request_main(pl, 2);
            return;
        }
    }
}
static void param_flush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t* out) {
    auto* pl = P(p);
    if (!pl || !pl->core) return;
    try {
        send_panel_changes(pl, out);
        if (in && in->size && in->get) {
            const uint32_t count = in->size(in);
            for (uint32_t i = 0; i < count; ++i) {
                const auto* e = in->get(in, i);
                if (e && e->size >= sizeof(clap_event_param_value_t) &&
                    e->space_id == CLAP_CORE_EVENT_SPACE_ID && e->type == CLAP_EVENT_PARAM_VALUE)
                    receive_param(pl, *(const clap_event_param_value_t*)e, true);
            }
        }
        send_ended_notes(pl, out);
    } catch (...) {}
}
static const clap_plugin_params_t PARAMS = {param_count, param_info, param_value, param_to_text, param_from_text, param_flush};
static uint32_t latency(const clap_plugin_t*) { return (uint32_t)para::Core::latency_samples(); }
static const clap_plugin_latency_t LATENCY = {latency};
// Tail: release and effect decay for the current settings at the active sample rate, plus the output latency.
static uint32_t tail_samples(const ParaPlugin* pl) {
    // Rounded up to a quarter-octave grid: never shorter than the estimate, and automating a delay or reverb control
    // changes the reported tail (and notifies the host) a few dozen times over its whole range instead of every block.
    double samples = std::ceil(pl->core->tail_seconds() * pl->sampleRate) + para::Core::latency_samples();
    if (samples > 1) samples = std::max(samples, std::ceil(std::exp2(std::ceil(4.0 * std::log2(samples)) / 4.0)));
    return (uint32_t)std::clamp(samples, 0.0, (double)INT32_MAX - 1);
}
static uint32_t tail_get(const clap_plugin_t* p) {
    const ParaPlugin* pl = P(p);
    return pl && pl->core ? tail_samples(pl) : 0;
}
static const clap_plugin_tail_t TAIL = {tail_get};

// ---------------------------------------------------------------- plugin
static bool pl_init(const clap_plugin_t* p) {
    auto* pl = P(p);
    if (!pl) return false;
    if (pl->core) return true;
    try {
        if (pl->host && pl->host->get_extension) {
            pl->hostParams = (const clap_host_params_t*)pl->host->get_extension(pl->host, CLAP_EXT_PARAMS);
            pl->hostState = (const clap_host_state_t*)pl->host->get_extension(pl->host, CLAP_EXT_STATE);
            pl->hostTail = (const clap_host_tail_t*)pl->host->get_extension(pl->host, CLAP_EXT_TAIL);
        }
        pl->core = new para::Core(PARA_PURE != 0);
        pl->core->parameters_changed = [pl](bool record) {
            request_main(pl, record ? 2 : 4);
        };
        pl->core->state_changed = [pl]() {
            request_main(pl, 8);
        };
        return true;
    } catch (...) {
        delete pl->core;
        pl->core = nullptr;
        return false;
    }
}
static void pl_destroy(const clap_plugin_t* p) {
    ParaPlugin* pl = P(p);
    if (!pl) return;
    try { paragui::destroy(pl->view); } catch (...) {}
    pl->view = nullptr;
    delete pl->core;
    pl->core = nullptr;
    delete pl;
}
static bool pl_activate(const clap_plugin_t* p, double sr, uint32_t minFrames, uint32_t maxFrames) {
    para::Core* core = core_of(p);
    if (!core || !std::isfinite(sr) || sr < 8000 || sr > 768000) return false;
    if (minFrames == 0 || maxFrames < minFrames) return false;
    try {
        core->set_sample_rate(sr);
        P(p)->sampleRate = sr;
        P(p)->reportedTail = tail_samples(P(p));
        return true;
    } catch (...) {
        return false;
    }
}
static void pl_deactivate(const clap_plugin_t*) {}
static bool pl_start(const clap_plugin_t*) { return true; }
static void pl_stop(const clap_plugin_t*) {}
static void pl_reset(const clap_plugin_t* p) {
    para::Core* core = core_of(p);
    if (!core) return;
    try { core->reset(); } catch (...) {}
}
static void handle_event(ParaPlugin* pl, const clap_event_header_t* e) {
    if (e->size < sizeof *e || e->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
    switch (e->type) {
    case CLAP_EVENT_NOTE_ON:
    case CLAP_EVENT_NOTE_OFF:
    case CLAP_EVENT_NOTE_CHOKE: {
        if (e->size < sizeof(clap_event_note_t)) break;
        pl->core->sync_audio_parameters();
        const auto* n = (const clap_event_note_t*)e;
        if (e->type == CLAP_EVENT_NOTE_ON)
            pl->core->clap_note_on(n->port_index, n->channel, n->key, n->note_id);
        else pl->core->clap_note_end(n->port_index, n->channel, n->key, n->note_id, e->type == CLAP_EVENT_NOTE_CHOKE);
        break;
    }
    case CLAP_EVENT_PARAM_VALUE:
        if (e->size >= sizeof(clap_event_param_value_t)) receive_param(pl, *(const clap_event_param_value_t*)e, false);
        break;
    case CLAP_EVENT_MIDI: {
        if (e->size < sizeof(clap_event_midi_t)) break;
        pl->core->sync_audio_parameters();
        const auto* m = (const clap_event_midi_t*)e;
        pl->core->midi(m->data[0], m->data[1], m->data[2]);
        break;
    }
    }
}
static clap_process_status pl_process(const clap_plugin_t* p, const clap_process_t* pr) {
    ParaPlugin* pl = P(p);
    if (!pr || !pl || !pl->core) return CLAP_PROCESS_ERROR;
    try {
        pl->core->begin_block();
        send_ended_notes(pl, pr->out_events);
        send_panel_changes(pl, pr->out_events);
        if (pr->transport && (pr->transport->flags & CLAP_TRANSPORT_HAS_TEMPO)) {
            const bool playing = pr->transport->flags & CLAP_TRANSPORT_IS_PLAYING, beats = pr->transport->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE;
            pl->core->set_host_tempo(pr->transport->tempo, playing && beats, beats ? (double)pr->transport->song_pos_beats / CLAP_BEATTIME_FACTOR : 0.0);
        }
        const uint32_t ne = (pr->in_events && pr->in_events->size && pr->in_events->get) ? pr->in_events->size(pr->in_events) : 0;
        const bool hasStereoOut = pr->audio_outputs_count > 0 && pr->audio_outputs &&
                                  pr->audio_outputs[0].channel_count >= 2 &&
                                  pr->audio_outputs[0].data32 &&
                                  pr->audio_outputs[0].data32[0] &&
                                  pr->audio_outputs[0].data32[1];
        if (!hasStereoOut) {
            for (uint32_t ei = 0; ei < ne; ++ei) {
                if (const clap_event_header_t* e = pr->in_events->get(pr->in_events, ei)) handle_event(pl, e);
            }
            send_ended_notes(pl, pr->out_events);
            if (pl->core->poll_param_ui()) request_main(pl, 1);
            return CLAP_PROCESS_CONTINUE;
        }
        float* L = pr->audio_outputs[0].data32[0]; float* R = pr->audio_outputs[0].data32[1];
        const uint32_t N = pr->frames_count; uint32_t pos = 0, ei = 0;
        while (pos < N) {   // render up to the next event, then apply it (sample-accurate notes)
            uint32_t next = N;
            while (ei < ne) { const clap_event_header_t* e = pr->in_events->get(pr->in_events, ei); if (!e) { ++ei; continue; } if (e->time > pos) { next = std::min(N, e->time); break; } handle_event(pl, e); ++ei; }
            if (ei >= ne) next = N;
            if (next > pos) { pl->core->render(L + pos, R + pos, (int)(next - pos)); pos = next; }
        }
        while (ei < ne) {
            if (const clap_event_header_t* e = pr->in_events->get(pr->in_events, ei)) handle_event(pl, e);
            ++ei;
        }
        send_ended_notes(pl, pr->out_events);
        if (pl->core->poll_param_ui()) request_main(pl, 1);
        if (pl->hostTail && pl->hostTail->changed) {   // [audio-thread]: tell the host when settings change the tail
            const uint32_t tail = tail_samples(pl);
            if (tail != pl->reportedTail) { pl->reportedTail = tail; pl->hostTail->changed(pl->host); }
        }
        return CLAP_PROCESS_CONTINUE;
    } catch (...) {
        return CLAP_PROCESS_ERROR;
    }
}
static const void* pl_get_extension(const clap_plugin_t*, const char* id) {
    if (!id) return nullptr;
    if (!strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &AUDIO_PORTS;
    if (!strcmp(id, CLAP_EXT_NOTE_PORTS)) return &NOTE_PORTS;
    if (!strcmp(id, CLAP_EXT_LATENCY)) return &LATENCY;
    if (!strcmp(id, CLAP_EXT_TAIL)) return &TAIL;
    if (!strcmp(id, CLAP_EXT_PARAMS)) return &PARAMS;
    if (!strcmp(id, CLAP_EXT_STATE)) return &STATE;
    if (!strcmp(id, CLAP_EXT_GUI)) return &GUI;
    return nullptr;
}
static void pl_on_main_thread(const clap_plugin_t* p) {
    auto* pl = P(p);
    if (!pl || !pl->core) return;
    try {
        const unsigned updates = pl->mainUpdates.exchange(0, std::memory_order_acq_rel);
        if (updates & 1) pl->core->send_parameter_values();
        if (updates & 2) {
            if (pl->host && pl->hostParams && pl->hostParams->request_flush) pl->hostParams->request_flush(pl->host);
            else if (pl->host && pl->host->request_process) pl->host->request_process(pl->host);
        }
        if ((updates & 4) && pl->host && pl->hostParams && pl->hostParams->rescan)
            pl->hostParams->rescan(pl->host, CLAP_PARAM_RESCAN_VALUES);
        if ((updates & (4 | 8)) && pl->host && pl->hostState && pl->hostState->mark_dirty)
            pl->hostState->mark_dirty(pl->host);
    } catch (...) {}
}
static const clap_plugin_t* create(const clap_host_t* host) {
    ParaPlugin* pl = new (std::nothrow) ParaPlugin();
    if (!pl) return nullptr;
    pl->host = host;
    pl->plugin = {&DESC, pl, pl_init, pl_destroy, pl_activate, pl_deactivate, pl_start, pl_stop, pl_reset, pl_process, pl_get_extension, pl_on_main_thread};
    return &pl->plugin;
}

// ---------------------------------------------------------------- factory / entry
static uint32_t f_count(const clap_plugin_factory_t*) { return 1; }
static const clap_plugin_descriptor_t* f_desc(const clap_plugin_factory_t*, uint32_t i) { return i == 0 ? &DESC : nullptr; }
static const clap_plugin_t* f_create(const clap_plugin_factory_t*, const clap_host_t* host, const char* id) {
    try {
        return host && id && !strcmp(id, DESC.id) && clap_version_is_compatible(host->clap_version) ? create(host) : nullptr;
    } catch (...) {
        return nullptr;
    }
}
static const clap_plugin_factory_t FACTORY = {f_count, f_desc, f_create};
bool para_entry_init(const char* plugin_path) {
    try {
#ifdef __APPLE__
        fs::path b = fs::u8path(plugin_path ? plugin_path : "");   // the .clap / .vst3 / .component bundle -> Contents/Resources
        bool found = false;
        while (!b.empty() && b.has_parent_path() && b != b.parent_path()) {
            auto e = b.extension().u8string();
            if (e == ".clap" || e == ".vst3" || e == ".component") { found = true; break; }
            b = b.parent_path();
        }
        resources_dir() = found ? (b / "Contents" / "Resources").u8string() : "";
#else
        (void)plugin_path;   // Windows: the panel is compiled in (para_embedded.h)
#endif
        return true;
    } catch (...) {
        return false;
    }
}
void para_entry_deinit(void) {
    try { paragui::deinit(); } catch (...) {}
}
const void* para_entry_get_factory(const char* id) { return id && !strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &FACTORY : nullptr; }

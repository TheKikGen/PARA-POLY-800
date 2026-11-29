// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800 (plugin glue from PRO8)
// PARA/POLY-800 as a CLAP plugin (VST3 / AU through clap-wrapper): instrument, stereo out, notes (CLAP + MIDI), host tempo
// and position (MG sync), state (the current sound), GUI = ui/panel.html in the system web view (plugin/src/gui.h).
// PARA_PURE = 1: PARA/POLY-800 (the unit only), 0: PARA/POLY-800EX.
#include <clap/clap.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include "../../core/para_core.h"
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
#define PARA_VERSION "0.0.2"
#endif

namespace fs = std::filesystem;
static std::string& resources_dir() { static std::string s; return s; }   // function-local: see the AU note in PRO8

struct ParaPlugin {
    clap_plugin_t plugin;
    const clap_host_t* host;
    para::Core* core = nullptr;
    paragui::View* view = nullptr;
    uint32_t w = 1280, h = 1280 * STAGE_H / 1600;
};
static ParaPlugin* P(const clap_plugin_t* p) { return (ParaPlugin*)p->plugin_data; }

static const char* FEATURES[] = {CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, nullptr};
static const clap_plugin_descriptor_t DESC = {CLAP_VERSION, PARA_ID, PARA_NAME, "mtzvfilm", "https://instagram.com/mtzv_film", "", "",
                                              PARA_VERSION, PARA_DESC, FEATURES};

// ---------------------------------------------------------------- ports
static uint32_t ap_count(const clap_plugin_t*, bool is_input) { return is_input ? 0 : 1; }
static bool ap_get(const clap_plugin_t*, uint32_t index, bool is_input, clap_audio_port_info_t* info) {
    if (is_input || index) return false;
    info->id = 0; strncpy(info->name, "Output", sizeof(info->name)); info->channel_count = 2; info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->port_type = CLAP_PORT_STEREO; info->in_place_pair = CLAP_INVALID_ID; return true;
}
static const clap_plugin_audio_ports_t AUDIO_PORTS = {ap_count, ap_get};
static uint32_t np_count(const clap_plugin_t*, bool is_input) { return is_input ? 1 : 0; }
static bool np_get(const clap_plugin_t*, uint32_t index, bool is_input, clap_note_port_info_t* info) {
    if (!is_input || index) return false;
    info->id = 0; info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    strncpy(info->name, "Notes", sizeof(info->name)); return true;
}
static const clap_plugin_note_ports_t NOTE_PORTS = {np_count, np_get};

// ---------------------------------------------------------------- state
static bool st_save(const clap_plugin_t* p, const clap_ostream_t* s) {
    std::string d = P(p)->core->get_state(); const uint8_t* b = (const uint8_t*)d.data(); int64_t left = (int64_t)d.size();
    while (left > 0) { int64_t k = s->write(s, b, (uint64_t)left); if (k <= 0) return false; b += k; left -= k; }
    return true;
}
static bool st_load(const clap_plugin_t* p, const clap_istream_t* s) {
    std::string d; char buf[4096];
    for (;;) { int64_t k = s->read(s, buf, sizeof buf); if (k < 0) return false; if (k == 0) break; d.append(buf, (size_t)k); }
    return P(p)->core->set_state(d);
}
static const clap_plugin_state_t STATE = {st_save, st_load};

// ---------------------------------------------------------------- GUI
static bool gui_supported(const clap_plugin_t*, const char* api, bool floating) { return !floating && !strcmp(api, paragui::window_api()); }
static bool gui_preferred(const clap_plugin_t*, const char** api, bool* floating) { *api = paragui::window_api(); *floating = false; return true; }
static bool gui_create(const clap_plugin_t* p, const char* api, bool floating) {
    if (floating || strcmp(api, paragui::window_api())) return false;
    ParaPlugin* pl = P(p); if (pl->view) return true;
    pl->view = paragui::create(pl->core, resources_dir(), pl->w, pl->h); return pl->view != nullptr;
}
static void gui_destroy(const clap_plugin_t* p) { ParaPlugin* pl = P(p); paragui::destroy(pl->view); pl->view = nullptr; }
static bool gui_set_scale(const clap_plugin_t*, double) { return false; }
static bool gui_get_size(const clap_plugin_t* p, uint32_t* w, uint32_t* h) { *w = P(p)->w; *h = P(p)->h; return true; }
static bool gui_can_resize(const clap_plugin_t*) { return true; }
static bool gui_get_resize_hints(const clap_plugin_t*, clap_gui_resize_hints_t* r) {
    r->can_resize_horizontally = r->can_resize_vertically = true; r->preserve_aspect_ratio = true; r->aspect_ratio_width = 1600; r->aspect_ratio_height = STAGE_H; return true;
}
static bool gui_adjust_size(const clap_plugin_t*, uint32_t* w, uint32_t* h) { if (*w < 800) *w = 800; *h = (uint32_t)(*w * (double)STAGE_H / 1600.0); return true; }
static bool gui_set_size(const clap_plugin_t* p, uint32_t w, uint32_t h) { ParaPlugin* pl = P(p); pl->w = w; pl->h = h; paragui::set_size(pl->view, w, h); return true; }
static bool gui_set_parent(const clap_plugin_t* p, const clap_window_t* win) { return paragui::set_parent(P(p)->view, win); }
static bool gui_set_transient(const clap_plugin_t*, const clap_window_t*) { return false; }
static void gui_suggest_title(const clap_plugin_t*, const char*) {}
static bool gui_show(const clap_plugin_t* p) { paragui::set_visible(P(p)->view, true); return true; }
static bool gui_hide(const clap_plugin_t* p) { paragui::set_visible(P(p)->view, false); return true; }
static const clap_plugin_gui_t GUI = {gui_supported, gui_preferred, gui_create, gui_destroy, gui_set_scale, gui_get_size, gui_can_resize,
                                      gui_get_resize_hints, gui_adjust_size, gui_set_size, gui_set_parent, gui_set_transient, gui_suggest_title, gui_show, gui_hide};

// ---------------------------------------------------------------- plugin
static bool pl_init(const clap_plugin_t* p) { P(p)->core = new para::Core(PARA_PURE != 0); return true; }
static void pl_destroy(const clap_plugin_t* p) { ParaPlugin* pl = P(p); paragui::destroy(pl->view); pl->view = nullptr; delete pl->core; delete pl; }
static bool pl_activate(const clap_plugin_t* p, double sr, uint32_t, uint32_t) { P(p)->core->set_sample_rate(sr); return true; }
static void pl_deactivate(const clap_plugin_t*) {}
static bool pl_start(const clap_plugin_t*) { return true; }
static void pl_stop(const clap_plugin_t*) {}
static void pl_reset(const clap_plugin_t* p) { P(p)->core->midi(0xB0, 123, 0); }
static void handle_event(ParaPlugin* pl, const clap_event_header_t* e) {
    if (e->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
    switch (e->type) {
    case CLAP_EVENT_NOTE_ON: { auto* n = (const clap_event_note_t*)e; if (n->key >= 0) pl->core->note(n->key, true); break; }
    case CLAP_EVENT_NOTE_OFF: { auto* n = (const clap_event_note_t*)e; if (n->key >= 0) pl->core->note(n->key, false); break; }
    case CLAP_EVENT_MIDI: { auto* m = (const clap_event_midi_t*)e; pl->core->midi(m->data[0], m->data[1], m->data[2]); break; }
    }
}
static clap_process_status pl_process(const clap_plugin_t* p, const clap_process_t* pr) {
    ParaPlugin* pl = P(p);
    if (pr->transport && (pr->transport->flags & CLAP_TRANSPORT_HAS_TEMPO)) {
        const bool playing = pr->transport->flags & CLAP_TRANSPORT_IS_PLAYING, beats = pr->transport->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE;
        pl->core->set_host_tempo(pr->transport->tempo, playing && beats, beats ? (double)pr->transport->song_pos_beats / CLAP_BEATTIME_FACTOR : 0.0);
    }
    float* L = pr->audio_outputs[0].data32[0]; float* R = pr->audio_outputs[0].data32[1];
    const uint32_t N = pr->frames_count, ne = pr->in_events->size(pr->in_events); uint32_t pos = 0, ei = 0;
    while (pos < N) {   // render up to the next event, then apply it (sample-accurate notes)
        uint32_t next = N;
        while (ei < ne) { const clap_event_header_t* e = pr->in_events->get(pr->in_events, ei); if (e->time > pos) { next = std::min(N, e->time); break; } handle_event(pl, e); ++ei; }
        if (ei >= ne) next = N;
        if (next > pos) { pl->core->render(L + pos, R + pos, (int)(next - pos)); pos = next; }
    }
    return CLAP_PROCESS_CONTINUE;
}
static const void* pl_get_extension(const clap_plugin_t*, const char* id) {
    if (!strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &AUDIO_PORTS;
    if (!strcmp(id, CLAP_EXT_NOTE_PORTS)) return &NOTE_PORTS;
    if (!strcmp(id, CLAP_EXT_STATE)) return &STATE;
    if (!strcmp(id, CLAP_EXT_GUI)) return &GUI;
    return nullptr;
}
static void pl_on_main_thread(const clap_plugin_t*) {}
static const clap_plugin_t* create(const clap_host_t* host) {
    ParaPlugin* pl = new ParaPlugin(); pl->host = host;
    pl->plugin = {&DESC, pl, pl_init, pl_destroy, pl_activate, pl_deactivate, pl_start, pl_stop, pl_reset, pl_process, pl_get_extension, pl_on_main_thread};
    return &pl->plugin;
}

// ---------------------------------------------------------------- factory / entry
static uint32_t f_count(const clap_plugin_factory_t*) { return 1; }
static const clap_plugin_descriptor_t* f_desc(const clap_plugin_factory_t*, uint32_t i) { return i == 0 ? &DESC : nullptr; }
static const clap_plugin_t* f_create(const clap_plugin_factory_t*, const clap_host_t* host, const char* id) {
    return !strcmp(id, DESC.id) && clap_version_is_compatible(host->clap_version) ? create(host) : nullptr;
}
static const clap_plugin_factory_t FACTORY = {f_count, f_desc, f_create};
bool para_entry_init(const char* plugin_path) {
#ifdef __APPLE__
    fs::path b = fs::u8path(plugin_path ? plugin_path : "");   // the .clap / .vst3 / .component bundle -> Contents/Resources
    while (!b.empty() && b.has_parent_path() && b != b.parent_path()) {
        auto e = b.extension().u8string(); if (e == ".clap" || e == ".vst3" || e == ".component") break; b = b.parent_path(); }
    resources_dir() = (b / "Contents" / "Resources").u8string();
#else
    (void)plugin_path;   // Windows: the panel is compiled in (para_embedded.h)
#endif
    return true;
}
void para_entry_deinit(void) {}
const void* para_entry_get_factory(const char* id) { return !strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &FACTORY : nullptr; }

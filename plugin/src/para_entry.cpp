// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// exported clap_entry (recompiled into the CLAP / VST3 / AU wrappers by clap-wrapper's make_clapfirst_plugins)
#include <clap/clap.h>
extern bool para_entry_init(const char* plugin_path);
extern void para_entry_deinit(void);
extern const void* para_entry_get_factory(const char* factory_id);
extern "C" {
const CLAP_EXPORT struct clap_plugin_entry clap_entry = {CLAP_VERSION, para_entry_init, para_entry_deinit, para_entry_get_factory};
}

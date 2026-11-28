// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// The few things the core needs from the operating system. macOS: core/platform_mac.mm, Windows: core/platform_win.cpp.
// Paths are UTF-8 strings.
#pragma once
#include <string>
#include <vector>

namespace para::platform {

// per-user folder: macOS ~/Library/Application Support/<app>, Windows %APPDATA%\<app> (created if missing)
std::string user_dir(const std::string& app);
// file dialog (UI thread); exts without the dot, e.g. {"wav", "syx"}; "" when cancelled
std::string pick_open(const std::vector<std::string>& exts);
// read an audio file (WAV / AIFF) as mono float (first channel); false on failure
bool read_audio(const std::string& path, std::vector<float>& out, double& sr);
// last-used settings shared by all instances (master tune)
bool pref_get(const char* key, double& v);
void pref_set(const char* key, double v);

}  // namespace para::platform

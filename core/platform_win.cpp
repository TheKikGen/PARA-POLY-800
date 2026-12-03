// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800 (from PRO8)
// core/platform.h for Windows: %APPDATA%\<app>, common file dialog, a small RIFF WAV reader, settings in
// %APPDATA%\PARA-POLY-800\settings.json
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include "platform.h"
#include "json.h"
#include "p8_import.h"

namespace fs = std::filesystem;

namespace para::platform {

static std::wstring wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w;
}
static std::string utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr); return s;
}
static fs::path app_dir(const std::string& app) {
    PWSTR p = nullptr; fs::path d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p)) && p && *p) d = fs::path(p) / wide(app);
    CoTaskMemFree(p);
    if (!d.empty()) { std::error_code ec; fs::create_directories(d, ec); }
    return d;
}
std::string user_dir(const std::string& app) { return utf8(app_dir(app).wstring()); }

std::string pick_open(const std::vector<std::string>& exts) {
    std::wstring all, f;
    for (auto& e : exts) { if (!all.empty()) all += L";"; all += L"*." + wide(e); }
    f += L"Poly-800 dumps (" + all + L")"; f.push_back(0); f += all; f.push_back(0); f.push_back(0);
    wchar_t buf[MAX_PATH * 4] = {0};
    HWND owner = GetActiveWindow();
    if (!owner) {
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId()) owner = fg;
    }
    OPENFILENAMEW o = {}; o.lStructSize = sizeof o; o.hwndOwner = owner; o.lpstrFilter = f.c_str();
    o.lpstrFile = buf; o.nMaxFile = (DWORD)(sizeof buf / sizeof buf[0]); o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    return GetOpenFileNameW(&o) ? utf8(buf) : "";
}

bool read_audio(const std::string& path, std::vector<float>& out, double& sr) {
    out.clear();
    std::ifstream f(fs::path(wide(path)), std::ios::binary);
    std::vector<uint8_t> data;
    return f && p8imp::read_bounded(f, data, p8imp::MaxAudioBytes) && p8imp::read_audio_bytes(data, out, sr);
}

static std::mutex& pm() { static std::mutex m; return m; }
static std::map<std::string, double>& pmap() {
    static std::map<std::string, double> m; static bool loaded = false;
    if (!loaded) {
        loaded = true;
        const fs::path dir = app_dir("PARA-POLY-800");
        if (!dir.empty()) {
            std::ifstream f(dir / L"settings.json", std::ios::binary);
            std::string raw;
            if (p8imp::read_bounded(f, raw, p8imp::MaxStateBytes)) {
                Json j = Json::parse(raw); for (auto& [k, v] : j.o) if (v.type == Json::Num || v.type == Json::Bool) m[k] = v.num();
            }
        }
    }
    return m;
}
bool pref_get(const char* key, double& v) {
    if (!key) return false;
    std::lock_guard<std::mutex> l(pm()); auto& m = pmap(); auto it = m.find(key); if (it == m.end()) return false; v = it->second; return true;
}
void pref_set(const char* key, double v) {
    if (!key) return;
    std::lock_guard<std::mutex> l(pm()); auto& m = pmap(); m[key] = v;
    const fs::path dir = app_dir("PARA-POLY-800");
    if (dir.empty()) return;
    std::string s = "{"; bool first = true;
    for (auto& [k, x] : m) { if (!first) s += ","; first = false; s += json_quote(k) + ":" + json_num(x); }
    s += "}";
    static std::atomic<uint64_t> tmpSeq{0};
    fs::path dst = dir / L"settings.json";
    fs::path tmp = dir / (L"settings.json.tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(++tmpSeq));
    bool ok = false;
    { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); f << s; f.flush(); ok = f.good(); }
    std::error_code ec;
    if (ok) fs::rename(tmp, dst, ec);
    if (!ok || ec) fs::remove(tmp, ec);
}

}  // namespace para::platform

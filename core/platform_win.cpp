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
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include "platform.h"
#include "json.h"

namespace fs = std::filesystem;

namespace para::platform {

static std::wstring wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w;
}
static std::string utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr); return s;
}
static fs::path app_dir(const std::string& app) {
    PWSTR p = nullptr; fs::path d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) d = fs::path(p) / wide(app);
    CoTaskMemFree(p);
    std::error_code ec; fs::create_directories(d, ec); return d;
}
std::string user_dir(const std::string& app) { return utf8(app_dir(app).wstring()); }

std::string pick_open(const std::vector<std::string>& exts) {
    std::wstring all, f;
    for (auto& e : exts) { if (!all.empty()) all += L";"; all += L"*." + wide(e); }
    f += L"Poly-800 dumps (" + all + L")"; f.push_back(0); f += all; f.push_back(0); f.push_back(0);
    wchar_t buf[MAX_PATH * 4] = {0};
    OPENFILENAMEW o = {}; o.lStructSize = sizeof o; o.hwndOwner = GetActiveWindow(); o.lpstrFilter = f.c_str();
    o.lpstrFile = buf; o.nMaxFile = (DWORD)(sizeof buf / sizeof buf[0]); o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    return GetOpenFileNameW(&o) ? utf8(buf) : "";
}

// RIFF WAVE: PCM 8 / 16 / 24 / 32 bit or float 32, first channel
bool read_audio(const std::string& path, std::vector<float>& out, double& sr) {
    std::ifstream f(fs::path(wide(path)), std::ios::binary); if (!f) return false;
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < 44 || memcmp(d.data(), "RIFF", 4) || memcmp(d.data() + 8, "WAVE", 4)) return false;
    auto u16 = [&](size_t i) { return (uint32_t)(d[i] | d[i + 1] << 8); };
    auto u32 = [&](size_t i) { return (uint32_t)(d[i] | d[i + 1] << 8 | d[i + 2] << 16 | (uint32_t)d[i + 3] << 24); };
    int fmt = 0, nch = 1, bits = 16; size_t p = 12, data = 0, len = 0;
    while (p + 8 <= d.size()) {
        uint32_t n = u32(p + 4);
        if (!memcmp(&d[p], "fmt ", 4) && p + 24 <= d.size()) { fmt = (int)u16(p + 8); nch = (int)u16(p + 10); sr = u32(p + 12); bits = (int)u16(p + 22);
            if (fmt == 0xFFFE && p + 34 <= d.size()) fmt = (int)u16(p + 32); }
        if (!memcmp(&d[p], "data", 4)) { data = p + 8; len = std::min<size_t>(n, d.size() - data); break; }
        p += 8 + n + (n & 1);
    }
    if (!data || nch < 1) return false;
    const int bps = bits / 8, fr = bps * nch; if (bps < 1) return false;
    for (size_t i = data; i + fr <= data + len; i += fr) {
        const uint8_t* s = &d[i]; float v = 0;
        if (fmt == 3 && bits == 32) memcpy(&v, s, 4);
        else if (bits == 8) v = (s[0] - 128) / 128.0f;
        else if (bits == 16) v = (int16_t)(s[0] | s[1] << 8) / 32768.0f;
        else if (bits == 24) v = ((int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24) >> 8) / 8388608.0f;
        else if (bits == 32) v = (int32_t)(s[0] | s[1] << 8 | s[2] << 16 | (uint32_t)s[3] << 24) / 2147483648.0f;
        out.push_back(v);
    }
    return !out.empty();
}

static std::mutex& pm() { static std::mutex m; return m; }
static std::map<std::string, double>& pmap() {
    static std::map<std::string, double> m; static bool loaded = false;
    if (!loaded) { loaded = true; std::ifstream f(app_dir("PARA-POLY-800") / L"settings.json"); std::stringstream ss; ss << f.rdbuf();
        Json j = Json::parse(ss.str()); for (auto& [k, v] : j.o) if (v.type == Json::Num || v.type == Json::Bool) m[k] = v.num(); }
    return m;
}
bool pref_get(const char* key, double& v) {
    std::lock_guard<std::mutex> l(pm()); auto& m = pmap(); auto it = m.find(key); if (it == m.end()) return false; v = it->second; return true;
}
void pref_set(const char* key, double v) {
    std::lock_guard<std::mutex> l(pm()); auto& m = pmap(); m[key] = v;
    std::string s = "{"; bool first = true;
    for (auto& [k, x] : m) { if (!first) s += ","; first = false; s += json_quote(k) + ":" + json_num(x); }
    s += "}";
    fs::path dst = app_dir("PARA-POLY-800") / L"settings.json", tmp = dst; tmp += L".tmp";
    { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); f << s; }
    std::error_code ec; fs::rename(tmp, dst, ec);
}

}  // namespace para::platform

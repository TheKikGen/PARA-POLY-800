// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800 (from PRO8)
// Minimal JSON value + parser + writer helpers: enough for the panel messages (flat objects) and the plugin state.
#pragma once
#include <cmath>
#include <limits>
#include <cstdint>
#include <locale>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace para {

namespace detail {
inline bool scan_json_number(const char* s, size_t n, size_t& len) {
    size_t i = 0;
    if (i < n && s[i] == '-') ++i;
    if (i >= n) return false;
    if (s[i] == '0') {
        ++i;
    } else if (s[i] >= '1' && s[i] <= '9') {
        while (i < n && s[i] >= '0' && s[i] <= '9') ++i;
    } else {
        return false;
    }
    if (i < n && s[i] == '.') {
        ++i;
        if (i >= n || s[i] < '0' || s[i] > '9') return false;
        while (i < n && s[i] >= '0' && s[i] <= '9') ++i;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < n && (s[i] == '+' || s[i] == '-')) ++i;
        if (i >= n || s[i] < '0' || s[i] > '9') return false;
        while (i < n && s[i] >= '0' && s[i] <= '9') ++i;
    }
    len = i;
    return true;
}

inline bool parse_json_double(const char* s, size_t len, double& out) {
    bool isSimpleInt = len > 0 && len <= 15;
    for (size_t i = 0; i < len && isSimpleInt; ++i) {
        const char c = s[i];
        if (!((c >= '0' && c <= '9') || (i == 0 && c == '-'))) isSimpleInt = false;
    }
    if (isSimpleInt) {
        size_t i = (s[0] == '-') ? 1 : 0;
        if (i < len) {
            int64_t val = 0;
            for (; i < len; ++i) val = val * 10 + (s[i] - '0');
            out = (s[0] == '-') ? -(double)val : (double)val;
            return true;
        }
    }
    std::istringstream iss(std::string(s, len));
    iss.imbue(std::locale::classic());
    double v = 0;
    iss >> v;
    if (iss.fail() || !iss.eof() || !std::isfinite(v)) return false;
    out = v;
    return true;
}
}  // namespace detail

struct Json {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false; double n = 0; std::string s;
    std::vector<Json> a; std::map<std::string, Json> o;

    bool has(const std::string& k) const { return type == Obj && o.count(k) && o.at(k).type != Null; }
    const Json& operator[](const std::string& k) const { static const Json none; auto it = o.find(k); return type == Obj && it != o.end() ? it->second : none; }
    double num(double def = 0) const {
        if (type == Num) return n;
        if (type == Bool) return b ? 1 : 0;
        if (type == Str && !s.empty()) {
            size_t len = 0;
            double v = 0;
            if (detail::scan_json_number(s.data(), s.size(), len) && len == s.size() &&
                detail::parse_json_double(s.data(), len, v))
                return v;
        }
        return def;
    }
    int i(int def = 0) const {
        const double value = num(def);
        return std::isfinite(value) && value >= std::numeric_limits<int>::min() &&
               value <= std::numeric_limits<int>::max() ? (int)value : def;
    }
    bool truthy() const { return num() != 0; }
    const std::string& str() const { return s; }

    static Json parse(const std::string& t) { size_t p = 0; Json v; if (!value(t, p, v, 0)) return Json(); ws(t, p); return p == t.size() ? std::move(v) : Json(); }

private:
    static void ws(const std::string& t, size_t& p) { while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '\n' || t[p] == '\r')) ++p; }
    static void utf8(std::string& o, uint32_t c) {
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
        else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    }
    static bool hex4(const std::string& t, size_t p, uint32_t& out) {
        if (p + 4 > t.size()) return false;
        uint32_t v = 0;
        for (size_t i = 0; i < 4; ++i) {
            const char c = t[p + i];
            uint32_t d;
            if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
            else return false;
            v = (v << 4) | d;
        }
        out = v;
        return true;
    }
    static bool string(const std::string& t, size_t& p, std::string& out) {
        if (p >= t.size() || t[p] != '"') return false; ++p;
        while (p < t.size() && t[p] != '"') {
            char c = t[p++];
            if (c != '\\') {
                if (static_cast<unsigned char>(c) < 0x20) return false;
                out += c;
                continue;
            }
            if (p >= t.size()) return false;
            char e = t[p++];
            switch (e) {
            case '"': case '\\': case '/': out += e; break;
            case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break;
            case 'b': out += '\b'; break; case 'f': out += '\f'; break;
            case 'u': {
                uint32_t c1 = 0;
                if (!hex4(t, p, c1)) return false;
                p += 4;
                if (c1 >= 0xD800 && c1 < 0xDC00) {
                    uint32_t c2 = 0;
                    if (p + 6 <= t.size() && t[p] == '\\' && t[p + 1] == 'u' && hex4(t, p + 2, c2) &&
                        c2 >= 0xDC00 && c2 <= 0xDFFF) {
                        p += 6;
                        c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                    } else {
                        c1 = 0xFFFD;
                    }
                } else if (c1 >= 0xDC00 && c1 <= 0xDFFF) {
                    c1 = 0xFFFD;
                }
                utf8(out, c1);
                break;
            }
            default: return false;
            }
        }
        if (p >= t.size()) return false; ++p; return true;
    }
    static bool value(const std::string& t, size_t& p, Json& v, int depth) {
        if (depth > 32) return false;
        ws(t, p); if (p >= t.size()) return false;
        char c = t[p];
        if (c == '{') {
            v.type = Obj; ++p; ws(t, p); if (p < t.size() && t[p] == '}') { ++p; return true; }
            for (;;) { ws(t, p); std::string k; if (!string(t, p, k)) return false; ws(t, p); if (p >= t.size() || t[p] != ':') return false; ++p;
                Json x; if (!value(t, p, x, depth + 1)) return false; v.o[k] = std::move(x); ws(t, p);
                if (p < t.size() && t[p] == ',') { ++p; continue; } if (p < t.size() && t[p] == '}') { ++p; return true; } return false; }
        }
        if (c == '[') {
            v.type = Arr; ++p; ws(t, p); if (p < t.size() && t[p] == ']') { ++p; return true; }
            for (;;) { Json x; if (!value(t, p, x, depth + 1)) return false; v.a.push_back(std::move(x)); ws(t, p);
                if (p < t.size() && t[p] == ',') { ++p; continue; } if (p < t.size() && t[p] == ']') { ++p; return true; } return false; }
        }
        if (c == '"') { v.type = Str; return string(t, p, v.s); }
        if (!t.compare(p, 4, "true")) { v.type = Bool; v.b = true; p += 4; return true; }
        if (!t.compare(p, 5, "false")) { v.type = Bool; v.b = false; p += 5; return true; }
        if (!t.compare(p, 4, "null")) { v.type = Null; p += 4; return true; }
        size_t len = 0;
        if (!detail::scan_json_number(t.data() + p, t.size() - p, len)) return false;
        if (p + len < t.size()) {
            const char nxt = t[p + len];
            if ((nxt >= '0' && nxt <= '9') || (nxt >= 'a' && nxt <= 'z') || (nxt >= 'A' && nxt <= 'Z') ||
                nxt == '_' || nxt == '.')
                return false;
        }
        double d = 0;
        if (!detail::parse_json_double(t.data() + p, len, d)) return false;
        v.type = Num; v.n = d; p += len; return true;
    }
};

inline std::string json_quote(const std::string& s) {   // a JSON / JS string literal
    static constexpr char Hex[] = "0123456789abcdef";
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c < 0x20) { o += "\\u00"; o += Hex[c >> 4]; o += Hex[c & 15]; }
        else o += (char)c;
    }
    return o + "\"";
}
inline std::string json_num(double v) {
    if (!std::isfinite(v)) return "null";
    if (v == std::trunc(v) && std::fabs(v) < 1e15) {
        const long long iv = (long long)v;
        if (iv == 0) return "0";
        char b[24];
        size_t pos = sizeof b;
        uint64_t u = iv < 0 ? (uint64_t)(-(iv + 1)) + 1u : (uint64_t)iv;
        while (u > 0) { b[--pos] = char('0' + (u % 10)); u /= 10; }
        if (iv < 0) b[--pos] = '-';
        return std::string(b + pos, sizeof b - pos);
    }
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss.precision(17);
    oss << v;
    return oss.str();
}

inline std::string base64_encode(const std::vector<uint8_t>& d) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o; size_t i = 0;
    for (; i + 2 < d.size(); i += 3) { uint32_t v = d[i] << 16 | d[i + 1] << 8 | d[i + 2]; o += T[v >> 18]; o += T[(v >> 12) & 63]; o += T[(v >> 6) & 63]; o += T[v & 63]; }
    if (i + 1 == d.size()) { uint32_t v = d[i] << 16; o += T[v >> 18]; o += T[(v >> 12) & 63]; o += "=="; }
    else if (i + 2 == d.size()) { uint32_t v = d[i] << 16 | d[i + 1] << 8; o += T[v >> 18]; o += T[(v >> 12) & 63]; o += T[(v >> 6) & 63]; o += '='; }
    return o;
}
inline std::vector<uint8_t> base64_decode(const std::string& s) {
    std::vector<uint8_t> o; uint32_t v = 0; int bits = 0;
    for (char c : s) {
        int x = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (x < 0) continue; v = v << 6 | x; bits += 6; if (bits >= 8) { bits -= 8; o.push_back((v >> bits) & 255); }
    }
    return o;
}

}  // namespace para

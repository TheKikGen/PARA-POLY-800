// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// Poly-800 program import: cassette WAV (mk I SAVE format) and SysEx files -> 64 x 21-byte program records.
// Tape format (tools/p8_tape.py, decoded from tape dumps, 27.11.2026): each half-period of the signal is
// one bit (short ~330 us = 1, long ~680 us = 0), byte frame = start 0, 8 data bits LSB first, 2 stop bits 1;
// stream = leader, 640 x FF, header B3 BF, RAM 20E0h..2740h (1633 bytes), 8-bit sum; programs at 2200h, 64 x 21 bytes.
// The comparator switches at -5 % of the 99th-percentile amplitude (needed for a valid checksum on the factory tape).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>
#include <array>
#include <cstdio>
#include <cstring>
#include <istream>

namespace p8imp {

inline constexpr size_t MaxStateBytes = 2 * 1024 * 1024;
inline constexpr size_t MaxSysExBytes = 1024 * 1024;
inline constexpr size_t MaxAudioBytes = 64 * 1024 * 1024;
inline constexpr size_t MaxTapeSamples = 8 * 1024 * 1024;
inline constexpr double Pi = 3.14159265358979323846;

template<class Buffer>
bool read_bounded(std::istream& stream, Buffer& output, size_t limit) {
    if (output.size() > limit) return false;
    char chunk[4096];
    while (stream.read(chunk, sizeof chunk) || stream.gcount()) {
        const auto count = (size_t)stream.gcount();
        if (count > limit - output.size()) return false;
        output.insert(output.end(), chunk, chunk + count);
    }
    return stream.eof() && !stream.bad();
}

inline bool valid_tape_rate(double rate) {
    return std::isfinite(rate) && rate >= 8000 && rate <= 768000;
}

// The Windows backend reads RIFF/WAVE and IFF/AIFF(C) PCM and float, first channel only.
inline bool read_wave(const std::vector<uint8_t>& data, std::vector<float>& out, double& rate) {
    out.clear();
    if (data.size() < 12 || std::memcmp(data.data(), "RIFF", 4) ||
        std::memcmp(data.data() + 8, "WAVE", 4)) return false;
    auto u16 = [&](size_t i) { return uint32_t(data[i]) | (uint32_t(data[i + 1]) << 8); };
    auto u32 = [&](size_t i) { return u16(i) | (u16(i + 2) << 16); };
    const size_t riffLength = u32(4);
    if (riffLength < 4 || riffLength > data.size() - 8) return false;
    const size_t end = riffLength + 8;
    unsigned format = 0, channels = 0, bits = 0, frame = 0;
    size_t audioOffset = 0, audioBytes = 0;
    for (size_t pos = 12; end - pos >= 8;) {
        const size_t size = u32(pos + 4), body = pos + 8;
        if (size > end - body) return false;
        if (!std::memcmp(data.data() + pos, "fmt ", 4)) {
            if (size < 16 || format) return false;
            format = u16(body);
            channels = u16(body + 2);
            rate = u32(body + 4);
            frame = u16(body + 12);
            bits = u16(body + 14);
            if (format == 0xfffe) {
                static constexpr uint8_t WaveSubformatSuffix[] =
                    {0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71};
                if (size < 40 || u16(body + 16) < 22 ||
                    std::memcmp(data.data() + body + 26, WaveSubformatSuffix, sizeof WaveSubformatSuffix)) return false;
                format = u16(body + 24);
            }
        } else if (!std::memcmp(data.data() + pos, "data", 4) && !audioOffset) {
            audioOffset = body;
            audioBytes = size;
        }
        pos = body + size;
        if ((size & 1) && pos < end) ++pos;
    }
    const bool pcm = format == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    if (!pcm && !(format == 3 && bits == 32)) return false;
    if (!audioOffset || !valid_tape_rate(rate) || !channels || frame != channels * (bits / 8) ||
        audioBytes % frame) return false;
    const size_t frames = audioBytes / frame;
    if (!frames || frames > MaxTapeSamples) return false;
    out.reserve(frames);
    for (size_t i = audioOffset; i < audioOffset + audioBytes; i += frame) {
        float value;
        if (format == 3) {
            const uint32_t raw = u32(i);
            std::memcpy(&value, &raw, sizeof value);
            if (!std::isfinite(value)) return false;
        } else if (bits == 8) {
            value = (int(data[i]) - 128) / 128.0f;
        } else if (bits == 16) {
            value = int16_t(u16(i)) / 32768.0f;
        } else if (bits == 24) {
            value = (int32_t((u16(i) << 8) | (uint32_t(data[i + 2]) << 24)) >> 8) / 8388608.0f;
        } else {
            value = int32_t(u32(i)) / 2147483648.0f;
        }
        out.push_back(value);
    }
    return true;
}

inline bool read_aiff(const std::vector<uint8_t>& data, std::vector<float>& out, double& rate) {
    out.clear();
    if (data.size() < 12 || std::memcmp(data.data(), "FORM", 4)) return false;
    const bool aifc = !std::memcmp(data.data() + 8, "AIFC", 4);
    if (!aifc && std::memcmp(data.data() + 8, "AIFF", 4)) return false;
    auto u16b = [&](size_t i) { return (uint32_t(data[i]) << 8) | uint32_t(data[i + 1]); };
    auto u32b = [&](size_t i) { return (u16b(i) << 16) | u16b(i + 2); };
    auto ext80 = [&](size_t i) -> double {
        const uint16_t exp = (uint16_t)((uint16_t(data[i]) << 8) | data[i + 1]);
        uint64_t mant = 0;
        for (int b = 0; b < 8; ++b) mant = (mant << 8) | data[i + 2 + b];
        const int e = int(exp & 0x7FFF) - 16383;
        if (!exp && !mant) return 0.0;
        if ((exp & 0x7FFF) == 0x7FFF) return std::numeric_limits<double>::quiet_NaN();
        double v = std::ldexp((double)mant, e - 63);
        return (exp & 0x8000) ? -v : v;
    };
    const size_t formLen = u32b(4);
    if (formLen < 4 || formLen > data.size() - 8) return false;
    const size_t end = formLen + 8;
    unsigned channels = 0, bits = 0;
    size_t numSampleFrames = 0;
    bool hasComm = false, little = false, isFloat = false;
    size_t audioOffset = 0, audioBytes = 0;
    for (size_t pos = 12; end - pos >= 8;) {
        const size_t size = u32b(pos + 4), body = pos + 8;
        if (size > end - body) return false;
        if (!std::memcmp(data.data() + pos, "COMM", 4)) {
            if (size < 18 || hasComm) return false;
            hasComm = true;
            channels = u16b(body);
            numSampleFrames = u32b(body + 2);
            bits = u16b(body + 6);
            rate = ext80(body + 8);
            if (aifc) {
                if (size < 22) return false;
                const char* comp = reinterpret_cast<const char*>(data.data() + body + 18);
                if (!std::memcmp(comp, "sowt", 4)) little = true;
                else if (!std::memcmp(comp, "fl32", 4) || !std::memcmp(comp, "FL32", 4)) isFloat = true;
                else if (std::memcmp(comp, "NONE", 4)) return false;
            }
        } else if (!std::memcmp(data.data() + pos, "SSND", 4) && !audioOffset) {
            if (size < 8) return false;
            const size_t off = u32b(body);
            if (off > size - 8) return false;
            audioOffset = body + 8 + off;
            audioBytes = size - 8 - off;
        }
        pos = body + size;
        if ((size & 1) && pos < end) ++pos;
    }
    const bool validFmt = isFloat ? (bits == 32) : (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    const size_t bps = (bits + 7) / 8;
    const size_t frame = (size_t)channels * bps;
    if (!hasComm || !validFmt || !audioOffset || !valid_tape_rate(rate) || !channels || !frame ||
        !numSampleFrames || numSampleFrames > MaxTapeSamples || audioBytes / frame < numSampleFrames)
        return false;
    out.reserve(numSampleFrames);
    for (size_t f = 0; f < numSampleFrames; ++f) {
        const size_t i = audioOffset + f * frame;
        float value = 0;
        if (isFloat) {
            const uint32_t raw = u32b(i);
            std::memcpy(&value, &raw, sizeof value);
            if (!std::isfinite(value)) return false;
        } else if (bits == 8) {
            value = int8_t(data[i]) / 128.0f;
        } else if (bits == 16) {
            const uint16_t raw = little ? uint16_t(uint32_t(data[i]) | (uint32_t(data[i + 1]) << 8)) : (uint16_t)u16b(i);
            value = int16_t(raw) / 32768.0f;
        } else if (bits == 24) {
            const uint32_t hi24 = little
                ? ((uint32_t(data[i]) << 8) | (uint32_t(data[i + 1]) << 16) | (uint32_t(data[i + 2]) << 24))
                : ((uint32_t(data[i]) << 24) | (uint32_t(data[i + 1]) << 16) | (uint32_t(data[i + 2]) << 8));
            value = (int32_t(hi24) >> 8) / 8388608.0f;
        } else {
            const uint32_t raw = little
                ? (uint32_t(data[i]) | (uint32_t(data[i + 1]) << 8) | (uint32_t(data[i + 2]) << 16) | (uint32_t(data[i + 3]) << 24))
                : u32b(i);
            value = int32_t(raw) / 2147483648.0f;
        }
        out.push_back(value);
    }
    return true;
}

inline bool read_audio_bytes(const std::vector<uint8_t>& data, std::vector<float>& out, double& rate) {
    return read_wave(data, out, rate) || read_aiff(data, out, rate);
}

struct Result { bool ok = false; bool checksum = false; int framingErrors = 0; std::string msg; std::vector<std::array<uint8_t, 21>> progs; };

inline Result decode_tape(const std::vector<float>& xin, double sr, double level = -0.05) {
    Result R;
    if (!valid_tape_rate(sr) || !std::isfinite(level)) { R.msg = "invalid sample rate or threshold"; return R; }
    const int up = sr < 64000 ? std::max(2, (int)std::ceil(96000 / sr)) : 1;
    if (xin.size() > MaxTapeSamples / up) { R.msg = "audio file too large"; return R; }
    if (std::any_of(xin.begin(), xin.end(), [](float v) { return !std::isfinite(v); })) {
        R.msg = "invalid audio samples"; return R;
    }
    if (xin.size() < 1000) { R.msg = "file too short"; return R; }
    // high-pass 100 Hz (2 x one-pole), then 8 x linear-interpolated crossing search with hysteresis around the level
    std::vector<double> x(xin.begin(), xin.end());
    if (up > 1) {   // band-limited upsampling (Kaiser-windowed sinc, 24 taps each side) so crossings are timed finely
        const int Z = 24; const double beta = 8.0;
        auto i0 = [](double v) { double s = 1, t = 1; for (int k = 1; k < 40; k++) { t *= (v / (2 * k)) * (v / (2 * k)); s += t; } return s; };
        std::vector<std::vector<double>> h(up, std::vector<double>(2 * Z));
        for (int ph = 0; ph < up; ph++) for (int k = -Z + 1; k <= Z; k++) {
            double t = k - (double)ph / up, w = std::fabs(t) < Z ? i0(beta * std::sqrt(1 - (t / Z) * (t / Z))) / i0(beta) : 0;
            h[ph][k + Z - 1] = (t == 0 ? 1.0 : std::sin(Pi * t) / (Pi * t)) * w; }
        std::vector<double> y(x.size() * up);
        for (size_t n = 0; n < x.size(); n++) for (int ph = 0; ph < up; ph++) {
            double acc = 0; for (int k = -Z + 1; k <= Z; k++) { long m = (long)n + k; if (m >= 0 && m < (long)x.size()) acc += x[m] * h[ph][k + Z - 1]; }
            y[n * up + ph] = acc; }
        x.swap(y); sr *= up;
    }
    {   // zero-phase high-pass ~100 Hz: subtract a forward-backward one-pole low-pass (no phase shift of the bit edges)
        double a = std::exp(-2 * Pi * 100.0 / sr); std::vector<double> lp(x.size()); double z = x[0];
        for (size_t i = 0; i < x.size(); i++) { z = a * z + (1 - a) * x[i]; lp[i] = z; }
        z = lp.back(); for (size_t i = x.size(); i-- > 0;) { z = a * z + (1 - a) * lp[i]; lp[i] = z; }
        for (size_t i = 0; i < x.size(); i++) x[i] -= lp[i];
    }
    double p99;
    {
        std::vector<double> magnitudes(x.size());
        for (size_t i = 0; i < x.size(); ++i) magnitudes[i] = std::fabs(x[i]);
        const size_t k99 = (size_t)(0.99 * (magnitudes.size() - 1));
        std::nth_element(magnitudes.begin(), magnitudes.begin() + k99, magnitudes.end());
        p99 = magnitudes[k99];
    } if (p99 <= 0) { R.msg = "silent file"; return R; }
    for (double& v : x) v = v / p99 - level;
    const double hyst = 0.05; int state = 0; double lastT = -1; std::vector<double> dur;
    for (size_t i = 1; i < x.size(); i++) {
        int s = x[i] > hyst ? 1 : x[i] < -hyst ? -1 : 0;
        if (s != 0 && s != state) {
            if (state != 0) {   // find the zero crossing between the last opposite-side sample and here
                size_t j = i; while (j > 0 && ((x[j] > 0) == (x[i] > 0))) j--;
                double t = j + x[j] / (x[j] - x[j + 1]);
                if (lastT >= 0) dur.push_back((t - lastT) / sr * 1e6);
                lastT = t;
            }
            state = s;
        }
    }
    std::vector<int> bits(dur.size()); for (size_t i = 0; i < dur.size(); i++) bits[i] = dur[i] < 500.0 ? 1 : 0;
    std::vector<int> bytes; size_t i = 0; while (i < bits.size() && bits[i] != 1) i++;
    size_t last1 = bits.size(); while (last1 > 0 && bits[last1 - 1] != 1) last1--;
    while (i + 11 <= last1) {
        if (bits[i] == 1) { i++; continue; }
        if (!(bits[i + 9] && bits[i + 10])) R.framingErrors++;
        int v = 0; for (int b = 0; b < 8; b++) v |= bits[i + 1 + b] << b;
        bytes.push_back(v); i += 11;
    }
    const int NDATA = 1633, PROG_OFF = 0x2200 - 0x20E0;
    Result fallback;
    bool hasFallback = false;
    for (size_t k = 0; k + 1 < bytes.size(); k++) {
        if (bytes[k] == 0xB3 && bytes[k + 1] == 0xBF) {
            if (k + 2 + NDATA >= bytes.size()) {
                if (!hasFallback) { fallback = R; fallback.msg = "stream too short"; hasFallback = true; }
                continue;
            }
            int sum = 0; for (int n = 0; n < NDATA; n++) sum += bytes[k + 2 + n];
            Result cand;
            cand.framingErrors = R.framingErrors;
            cand.checksum = (sum & 0xFF) == bytes[k + 2 + NDATA];
            for (int pi = 0; pi < 64; pi++) { std::array<uint8_t, 21> r{}; for (int b = 0; b < 21; b++) r[b] = (uint8_t)bytes[k + 2 + PROG_OFF + pi * 21 + b]; cand.progs.push_back(r); }
            cand.ok = true;
            cand.msg = cand.checksum ? "tape decoded, checksum OK" : "tape decoded, CHECKSUM ERROR";
            if (cand.checksum) return cand;
            if (!hasFallback || !fallback.ok) { fallback = std::move(cand); hasFallback = true; }
        }
    }
    if (hasFallback) return fallback;
    R.msg = "header B3 BF not found"; return R;
}

// SysEx (Poly-800 MkII data dump, read from a dump file 28.11.2026): F0 42 2n 0C 0F 00, then the data as 4-bit nibbles
// (low nibble first), F7. Decoded, the data ends with 64 programs of 26 bytes followed by one byte; the first 21 bytes
// of each program have the Mk I layout (tools/p8_patch.py), bytes 21..25 are MkII additions (digital delay / EQ) that
// this engine does not have and are ignored. The block before the programs (other memory) is not used.
inline bool prog_ok(const uint8_t* r) {   // Mk I record within the panel ranges (2-bit kbd field can be 0..3; unit treats 3 as Off)
    int o1 = r[0] & 3, o2 = (r[0] >> 2) & 3, w1 = (r[0] >> 4) & 3, w2 = (r[0] >> 6) & 3, iv = r[3] & 15, cut = r[6] & 127, kbd = r[20] >> 6;
    return o1 <= 2 && o2 <= 2 && w1 <= 1 && w2 <= 1 && iv <= 12 && cut <= 99 && kbd <= 3;
}
inline Result decode_sysex(const std::vector<uint8_t>& d) {
    Result R;
    if (d.size() > MaxSysExBytes) { R.msg = "SysEx file too large"; return R; }
    std::vector<std::vector<uint8_t>> msgs; size_t i = 0;
    while (i < d.size()) {
        if (d[i] != 0xF0) { i++; continue; }
        size_t j = i + 1;
        while (j < d.size() && d[j] != 0xF7 && d[j] != 0xF0) j++;
        if (j < d.size() && d[j] == 0xF7) {
            msgs.emplace_back(d.begin() + i, d.begin() + j + 1);
            i = j + 1;
        } else {
            i = j;
        }
    }
    for (auto& m : msgs) {
        if (m.size() < 8 || m[1] != 0x42 || (m[2] & 0xF0) != 0x20 || m[3] != 0x0C || m[4] != 0x0F || m[5] != 0x00) continue;   // Korg, Poly-800 MkII
        std::vector<uint8_t> x; for (size_t k = 6; k + 1 < m.size() - 1; k += 2) x.push_back((uint8_t)((m[k] & 15) | ((m[k + 1] & 15) << 4)));
        const int REC = 26, N = 64, need = REC * N;
        if ((int)x.size() < need + 1) continue;
        // programs at the end (one trailing byte); fall back to the best-fitting start if that does not validate
        auto count = [&](size_t s0) { int ok = 0; for (int p = 0; p < N; p++) ok += prog_ok(&x[s0 + p * REC]); return ok; };
        size_t s0 = x.size() - 1 - need; int best = count(s0);
        if (best < N) for (size_t t = 0; t + need <= x.size(); t++) { int c = count(t); if (c > best) { best = c; s0 = t; } }
        if (best < N - 4) continue;
        for (int p = 0; p < N; p++) { std::array<uint8_t, 21> r{}; for (int b = 0; b < 21; b++) r[b] = x[s0 + p * REC + b]; R.progs.push_back(r); }
        R.ok = true; R.checksum = true;
        char b[200]; snprintf(b, sizeof(b), "Poly-800 MkII dump: 64 programs read (%d valid); MkII delay / EQ settings are not part of this engine and were ignored", best);
        R.msg = b; return R;
    }
    char b[160]; snprintf(b, sizeof(b), "SysEx: %d message(s), no Poly-800 MkII program dump found", (int)msgs.size());
    R.msg = b; return R;
}

}  // namespace p8imp

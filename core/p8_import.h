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
#include <string>
#include <vector>
#include <array>
#include <cstdio>

namespace p8imp {

struct Result { bool ok = false; bool checksum = false; int framingErrors = 0; std::string msg; std::vector<std::array<uint8_t, 21>> progs; };

inline Result decode_tape(const std::vector<float>& xin, double sr, double level = -0.05) {
    Result R; if (xin.size() < 1000) { R.msg = "file too short"; return R; }
    // high-pass 100 Hz (2 x one-pole), then 8 x linear-interpolated crossing search with hysteresis around the level
    std::vector<double> x(xin.begin(), xin.end());
    if (sr < 64000) {   // band-limited upsampling (Kaiser-windowed sinc, 24 taps each side) so crossings are timed finely
        const int up = std::max(2, (int)std::ceil(96000 / sr)), Z = 24; const double beta = 8.0;
        auto i0 = [](double v) { double s = 1, t = 1; for (int k = 1; k < 40; k++) { t *= (v / (2 * k)) * (v / (2 * k)); s += t; } return s; };
        std::vector<std::vector<double>> h(up, std::vector<double>(2 * Z));
        for (int ph = 0; ph < up; ph++) for (int k = -Z + 1; k <= Z; k++) {
            double t = k - (double)ph / up, w = std::fabs(t) < Z ? i0(beta * std::sqrt(1 - (t / Z) * (t / Z))) / i0(beta) : 0;
            h[ph][k + Z - 1] = (t == 0 ? 1.0 : std::sin(M_PI * t) / (M_PI * t)) * w; }
        std::vector<double> y(x.size() * up);
        for (size_t n = 0; n < x.size(); n++) for (int ph = 0; ph < up; ph++) {
            double acc = 0; for (int k = -Z + 1; k <= Z; k++) { long m = (long)n + k; if (m >= 0 && m < (long)x.size()) acc += x[m] * h[ph][k + Z - 1]; }
            y[n * up + ph] = acc; }
        x.swap(y); sr *= up;
    }
    {   // zero-phase high-pass ~100 Hz: subtract a forward-backward one-pole low-pass (no phase shift of the bit edges)
        double a = std::exp(-2 * M_PI * 100.0 / sr); std::vector<double> lp(x.size()); double z = x[0];
        for (size_t i = 0; i < x.size(); i++) { z = a * z + (1 - a) * x[i]; lp[i] = z; }
        z = lp.back(); for (size_t i = x.size(); i-- > 0;) { z = a * z + (1 - a) * lp[i]; lp[i] = z; }
        for (size_t i = 0; i < x.size(); i++) x[i] -= lp[i];
    }
    std::vector<double> ab(x.size()); for (size_t i = 0; i < x.size(); i++) ab[i] = std::fabs(x[i]);
    std::vector<double> tmp(ab); size_t k99 = (size_t)(0.99 * (tmp.size() - 1)); std::nth_element(tmp.begin(), tmp.begin() + k99, tmp.end());
    double p99 = tmp[k99]; if (p99 <= 0) { R.msg = "silent file"; return R; }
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
    while (i + 11 < last1) {
        if (bits[i] == 1) { i++; continue; }
        if (!(bits[i + 9] && bits[i + 10])) R.framingErrors++;
        int v = 0; for (int b = 0; b < 8; b++) v |= bits[i + 1 + b] << b;
        bytes.push_back(v); i += 11;
    }
    const int NDATA = 1633, PROG_OFF = 0x2200 - 0x20E0;
    for (size_t k = 0; k + 1 < bytes.size(); k++) {
        if (bytes[k] == 0xB3 && bytes[k + 1] == 0xBF) {
            if (k + 2 + NDATA >= bytes.size()) { R.msg = "stream too short"; return R; }
            int sum = 0; for (int n = 0; n < NDATA; n++) sum += bytes[k + 2 + n];
            R.checksum = (sum & 0xFF) == bytes[k + 2 + NDATA];
            for (int pi = 0; pi < 64; pi++) { std::array<uint8_t, 21> r{}; for (int b = 0; b < 21; b++) r[b] = (uint8_t)bytes[k + 2 + PROG_OFF + pi * 21 + b]; R.progs.push_back(r); }
            R.ok = true; R.msg = R.checksum ? "tape decoded, checksum OK" : "tape decoded, CHECKSUM ERROR";
            return R;
        }
    }
    R.msg = "header B3 BF not found"; return R;
}

// SysEx (Poly-800 MkII data dump, read from a dump file 28.11.2026): F0 42 2n 0C 0F 00, then the data as 4-bit nibbles
// (low nibble first), F7. Decoded, the data ends with 64 programs of 26 bytes followed by one byte; the first 21 bytes
// of each program have the Mk I layout (tools/p8_patch.py), bytes 21..25 are MkII additions (digital delay / EQ) that
// this engine does not have and are ignored. The block before the programs (other memory) is not used.
inline bool prog_ok(const uint8_t* r) {   // Mk I record within the panel ranges
    int o1 = r[0] & 3, o2 = (r[0] >> 2) & 3, w1 = (r[0] >> 4) & 3, w2 = (r[0] >> 6) & 3, iv = r[3] & 15, cut = r[6] & 127, kbd = r[20] >> 6;
    return o1 <= 2 && o2 <= 2 && w1 <= 1 && w2 <= 1 && iv <= 12 && cut <= 99 && kbd <= 2 && (r[2] & 3) <= 3;
}
inline Result decode_sysex(const std::vector<uint8_t>& d) {
    Result R; std::vector<std::vector<uint8_t>> msgs; size_t i = 0;
    while (i < d.size()) { if (d[i] != 0xF0) { i++; continue; } size_t j = i + 1; while (j < d.size() && d[j] != 0xF7) j++; msgs.emplace_back(d.begin() + i, d.begin() + std::min(j + 1, d.size())); i = j + 1; }
    for (auto& m : msgs) {
        if (m.size() < 8 || m[1] != 0x42 || (m[2] & 0xF0) != 0x20 || m[3] != 0x0C) continue;   // Korg, Poly-800 MkII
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

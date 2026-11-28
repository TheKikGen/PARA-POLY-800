// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PRO8 - https://github.com/mtzvfilm/PRO8
// (from PRO8 dsp/p800_fx.h; stereo-input process2 added; PARA/POLY-800 uses the delay and the reverb)
// PRO8 effects: BBD chorus (I / II / I+II, rate, depth, mix), delay (tape / BBD / digital ping-pong, free or tempo-synced),
// reverb (plate / hall / cloud with shimmer). Runs after the voice engine (mono in, stereo out); the engine itself is untouched.
// Parameters are stored with each preset as 20 values 0..65535 (FX_KEYS order), see app/p800app.mm (SysEx block 0x7D, .fxp).
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>
#include <algorithm>
#include <array>

namespace p800fx {

static const char* FX_KEYS[] = {"ch_on", "ch_mode", "ch_rate", "ch_depth", "ch_mix",
                                "dl_on", "dl_type", "dl_sync", "dl_time", "dl_div", "dl_fb", "dl_tone", "dl_mix",
                                "rv_on", "rv_type", "rv_size", "rv_pre", "rv_damp", "rv_mix", "rv_shim"};
constexpr int FX_N = 20;
// delay divisions in beats: 1/2, 1/4 dotted, 1/4, 1/8 dotted, 1/4 triplet, 1/8, 1/8 triplet, 1/16 dotted, 1/16, 1/16 triplet, 1/32
static const double DL_BEATS[11] = {2.0, 1.5, 1.0, 0.75, 2.0 / 3, 0.5, 1.0 / 3, 0.375, 0.25, 1.0 / 6, 0.125};
// defaults (0..65535): chorus off, mode I, rate/depth centre, mix 50 %; delay off, tape, synced 1/8 dotted, fb 35 %,
// tone centre, mix 25 %; reverb off, hall, size 55 %, pre 15 %, damp 40 %, mix 25 %, shimmer 0
// enums: index i is stored as i * 21846 (3 choices) or i * 5958 + 100 (11 delay divisions); switches 0 / 65535
static const uint16_t FX_DEFAULT[FX_N] = {0, 0, 32768, 32768, 32768,
                                          0, 0, 65535, 26000, 3 * 5958 + 100, 23000, 32768, 16384,
                                          0, 21846, 36000, 9830, 26214, 16384, 0};

static const double PI = 3.14159265358979323846;
struct OnePole { double a = 0, z = 0; void lp(double hz, double sr) { a = 1.0 - std::exp(-2 * PI * hz / sr); } double operator()(double x) { z += a * (x - z); return z; } };
struct Line {   // circular delay line with cubic (Hermite) fractional read
    std::vector<float> b; int w = 0, m = 0;
    void init(int n) { int s = 1; while (s < n + 4) s <<= 1; b.assign(s, 0.f); m = s - 1; w = 0; }
    void push(double x) { b[w] = (float)x; w = (w + 1) & m; }
    double tap(double d) const {   // d samples back (>= 1)
        double p = w - d; int i = (int)std::floor(p); double f = p - i;
        double y0 = b[(i - 1) & m], y1 = b[i & m], y2 = b[(i + 1) & m], y3 = b[(i + 2) & m];
        double c1 = 0.5 * (y2 - y0), c2 = y0 - 2.5 * y1 + 2 * y2 - 0.5 * y3, c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
    double at(int d) const { return b[(w - d) & m]; }
};
struct Allpass { Line l; int d = 1; double g = 0.6; void init(int n, double gg) { l.init(n + 2); d = n; g = gg; }
    double operator()(double x) { double v = l.at(d); double u = x + g * v; l.push(u); return v - g * u; } };

// Plate / hall / cloud reverb: Dattorro's figure-of-eight tank (J. Dattorro, "Effect Design Part 1", JAES 1997), delay
// lengths from the paper (29761 Hz) scaled by the sample rate and the room size; input band-limit and 4 input diffusers,
// two modulated decay diffusers, damping, plus a high-pass in the tank (bass decays faster: no low-mid build-up / mud).
struct Tank {
    Line pre, id[4], ap1[2], dl1[2], ap2[2], dl2[2], sh;
    double bw = 0, dmp[2] = {0, 0}, hp[2] = {0, 0}, hpIn = 0, mph = 0, gph = 0, sr = 48000;
    int L_id[4], L_ap1[2], L_dl1[2], L_ap2[2], L_dl2[2]; double k = 1;
    void init(double s) {
        sr = s; const double K = sr / 29761.0 * 2.6;   // room for size scaling up to 2.6
        static const int ID[4] = {142, 107, 379, 277}, AP1[2] = {672, 908}, DL1[2] = {4453, 4217}, AP2[2] = {1800, 2656}, DL2[2] = {3720, 3163};
        pre.init((int)(0.25 * sr) + 8); sh.init((int)(0.2 * sr));
        for (int i = 0; i < 4; i++) id[i].init((int)(ID[i] * K) + 8);
        for (int i = 0; i < 2; i++) { ap1[i].init((int)(AP1[i] * K) + 256); dl1[i].init((int)(DL1[i] * K) + 8); ap2[i].init((int)(AP2[i] * K) + 8); dl2[i].init((int)(DL2[i] * K) + 8); }
    }
    static double apf(Line& l, double d, double x, double g) { double v = l.tap(d); double u = x + g * v; l.push(u); return v - g * u; }
    // in: mono; scale: delay-length factor (1 = paper); decay 0..0.97; damp 0..0.9; modD: excursion (samples at 29761 Hz)
    void process(double in, int preN, double scale, double decay, double damp, double modD, double modHz, double shim, double& outL, double& outR) {
        const double f = sr / 29761.0 * scale;
        pre.push(in); double x = preN > 0 ? pre.at(preN) : in;
        hpIn += (1 - std::exp(-2 * PI * 140.0 / sr)) * (x - hpIn); x -= hpIn;        // input high-pass 140 Hz
        bw += (1 - std::exp(-2 * PI * 9500.0 / sr)) * (x - bw); x = bw;              // input band-limit
        static const double ID[4] = {142, 107, 379, 277}; const double IG[4] = {0.75, 0.75, 0.625, 0.625};
        for (int i = 0; i < 4; i++) x = apf(id[i], ID[i] * f, x, IG[i]);
        mph += modHz / sr; if (mph >= 1) mph -= 1;
        const double m0 = modD * f / scale * std::sin(2 * PI * mph), m1 = modD * f / scale * std::sin(2 * PI * (mph + 0.25));
        const double d2 = std::clamp(decay + 0.15, 0.25, 0.5), ahp = 1 - std::exp(-2 * PI * 110.0 / sr);
        double fbL = dl2[1].tap(3163 * f), fbR = dl2[0].tap(3720 * f), sv = 0;
        if (shim > 0) {   // octave up from the tank (two crossfaded grains at double speed), fed back into both halves
            sh.push(0.5 * (fbL + fbR)); const double G = 0.1 * sr; gph += 1.0 / G; if (gph >= 1) gph -= 1;
            auto grain = [&](double ph) { return sh.tap(G * (1 - ph) + 2) * std::sin(PI * ph); };
            sv = shim * 0.35 * (grain(gph) + grain(std::fmod(gph + 0.5, 1.0)));
        }
        double in2[2] = {x + decay * (fbL + sv), x + decay * (fbR + sv)};
        static const double AP1[2] = {672, 908}, DL1[2] = {4453, 4217}, AP2[2] = {1800, 2656}, DL2[2] = {3720, 3163};
        for (int t = 0; t < 2; t++) {
            double v = apf(ap1[t], AP1[t] * f + (t ? m1 : m0) + 2, in2[t], -0.7);
            dl1[t].push(v); v = dl1[t].tap(DL1[t] * f);
            dmp[t] += (1 - damp) * (v - dmp[t]); v = dmp[t];                           // damping (high frequencies decay faster)
            hp[t] += ahp * (v - hp[t]); v -= hp[t];                                     // bass decays faster (anti-mud)
            v = apf(ap2[t], AP2[t] * f, decay * v, d2);
            dl2[t].push(v);
        }
        auto T = [&](Line& l, double d) { return l.tap(d * f); };
        outL = 0.6 * (T(dl1[1], 266) + T(dl1[1], 2974) - T(ap2[1], 1913) + T(dl2[1], 1996) - T(dl1[0], 1990) - T(ap2[0], 187) - T(dl2[0], 1066));
        outR = 0.6 * (T(dl1[0], 353) + T(dl1[0], 3627) - T(ap2[0], 1228) + T(dl2[0], 2673) - T(dl1[1], 2111) - T(ap2[1], 335) - T(dl2[1], 121));
    }
};

class FX {
public:
    explicit FX(double sr = 48000) { set_sample_rate(sr); for (int k = 0; k < FX_N; ++k) p[k] = FX_DEFAULT[k]; }
    void set_sample_rate(double s) {
        sr = s; ch.init((int)(0.03 * sr)); dlL.init((int)(2.6 * sr)); dlR.init((int)(2.6 * sr)); pre.init((int)(0.25 * sr));
        static const double PL[8] = {0.0213, 0.0279, 0.0331, 0.0397, 0.0437, 0.0491, 0.0553, 0.0617};   // seconds, mutually prime-ish
        for (int i = 0; i < 8; ++i) { fdn[i].init((int)(PL[i] * 2.6 * sr) + 64); base[i] = PL[i]; }
        static const double DF[4] = {0.0047, 0.0036, 0.0127, 0.0093};
        for (int i = 0; i < 4; ++i) dif[i].init((int)(DF[i] * sr), 0.7);
        sh.init((int)(0.2 * sr)); tone_l.lp(9000, sr); tone_r.lp(9000, sr); tank.init(sr);
    }
    void set(int k, int v) { if (k >= 0 && k < FX_N) p[k] = std::clamp(v, 0, 65535); }
    int get(int k) const { return p[k]; }
    void set_tempo(double b) { bpm = std::max(20.0, b); }
    void reset() { for (auto& f : fdn) std::fill(f.b.begin(), f.b.end(), 0.f); std::fill(dlL.b.begin(), dlL.b.end(), 0.f); std::fill(dlR.b.begin(), dlR.b.end(), 0.f); }

    // stereo in -> stereo out (in place safe): the mono path below with x = (l + r) / 2 feeding the effects, l / r kept
    void process2(float* L, float* R, int n) { st = true; process(L, L, R, n, R); st = false; }
    // mono in -> stereo out (in place safe for L == in)
    void process(const float* in, float* L, float* R, int n, const float* inR = nullptr) {
        auto u = [&](int k) { return p[k] / 65535.0; };
        const bool chOn = p[0] > 32767, dlOn = p[5] > 32767, rvOn = p[13] > 32767;
        const int chMode = std::min(2, p[1] * 3 / 65536), dlType = std::min(2, p[6] * 3 / 65536), rvType = std::min(2, p[14] * 3 / 65536);
        // chorus: BBD, two taps modulated in anti-phase (L / R); I slow and shallow, II faster and deeper, I+II both LFOs
        const double rmul = std::pow(4.0, 2 * u(2) - 1), dmul = 2 * u(3), chMix = u(4);
        const double r1 = (chMode == 1 ? 0.83 : 0.5) * rmul, r2 = 0.83 * rmul, dep = (chMode == 1 ? 2.2e-3 : 1.6e-3) * dmul * sr, base_d = 3.6e-3 * sr;
        // delay
        double dsec = p[7] > 32767 ? DL_BEATS[std::min(10, p[9] * 11 / 65536)] * 60.0 / bpm : 0.01 * std::pow(200.0, u(8));
        dsec = std::min(dsec, 2.5); const double dtarget = dsec * sr, fb = 0.95 * u(10), dlMix = u(12);
        double toneHz = dlType == 0 ? 1500 * std::pow(6.0, u(11)) : dlType == 1 ? 900 * std::pow(5.0, u(11)) : 2500 * std::pow(7.0, u(11));
        tone_l.lp(toneHz, sr); tone_r.lp(toneHz, sr); hp_a = 1.0 - std::exp(-2 * PI * 120 / sr);
        // reverb
        const double size = u(15), damp = u(17), rvMix = u(18), shim = rvType == 2 ? u(19) : 0.0;
        const double rt60 = rvType == 0 ? 0.6 + 3.4 * size : rvType == 1 ? 1.2 + 7.0 * size : 3.0 + 17.0 * size;
        const double scale = rvType == 0 ? 0.55 + 0.25 * size : rvType == 1 ? 0.9 + 0.6 * size : 1.4 + 1.2 * size;
        const double dampHz = (rvType == 0 ? 12000 : rvType == 1 ? 8000 : 6000) * std::pow(0.12, damp);
        const double modDepth = (rvType == 2 ? 0.0024 : rvType == 1 ? 0.0006 : 0.0003) * sr;
        const int preN = (int)(u(16) * 0.2 * sr);
        double g[8], dl[8]; for (int i = 0; i < 8; ++i) { dl[i] = base[i] * scale * sr; g[i] = std::pow(10.0, -3.0 * dl[i] / (rt60 * sr)) * (1.0 - 0.12 * shim); }   // shimmer adds loop gain
        const double da = 1.0 - std::exp(-2 * PI * dampHz / sr);
        for (int i = 0; i < 4; ++i) dif[i].g = rvType == 0 ? 0.75 : 0.65;

        for (int i = 0; i < n; ++i) {
            double l = in[i], r = st && inR ? inR[i] : l, x = 0.5 * (l + r);
            if (chOn) {
                ph1 += r1 / sr; if (ph1 >= 1) ph1 -= 1; ph2 += r2 / sr; if (ph2 >= 1) ph2 -= 1;
                auto tri = [](double ph) { return ph < 0.5 ? 4 * ph - 1 : 3 - 4 * ph; };
                double m = chMode == 2 ? 0.6 * tri(ph1) + 0.4 * tri(ph2) : tri(ph1);
                ch.push(x);
                double wl = bbd_l(ch.tap(base_d + dep * (1 + m) * 0.5 + 1)), wr = bbd_r(ch.tap(base_d + dep * (1 - m) * 0.5 + 1));
                l = x + chMix * (wl - x * 0.0); r = x + chMix * (wr - x * 0.0);
                l *= 1.0 / (1 + 0.5 * chMix); r *= 1.0 / (1 + 0.5 * chMix);
            }
            if (dlOn) {
                dcur += (dtarget - dcur) * (dlType == 0 ? 0.00008 : 0.0004);   // tape glides (pitch bend), others move faster
                double wob = 0;
                if (dlType == 0) { wph += 0.55 / sr; fph += 5.8 / sr; if (wph >= 1) wph -= 1; if (fph >= 1) fph -= 1; wob = (0.0011 * std::sin(2 * PI * wph) + 0.00018 * std::sin(2 * PI * fph)) * sr; }
                if (dlType == 1) { wph += 0.3 / sr; if (wph >= 1) wph -= 1; wob = 0.0007 * std::sin(2 * PI * wph) * sr; }
                double d = std::max(2.0, dcur + wob), yl, yr;
                if (dlType == 2) {   // digital ping-pong: L -> R -> L
                    yl = dlL.tap(d); yr = dlR.tap(d);
                    double fl = tone_l(yl), fr = tone_r(yr);
                    fbHpL += hp_a * (fl - fbHpL); fl -= fbHpL; fbHpR += hp_a * (fr - fbHpR); fr -= fbHpR;   // 120 Hz high-pass in the loop
                    dlL.push(0.5 * (l + r) + fb * fr); dlR.push(fb * fl);
                    yl = fl; yr = fr;
                } else {             // tape / BBD: one line, saturated, darker on every pass; R reads a little later for width
                    yl = dlL.tap(d); yr = dlL.tap(d + 0.011 * sr);
                    double f = tone_l(yl); hp_z += hp_a * (f - hp_z); f -= hp_z;
                    double drive = dlType == 0 ? 1.6 : 1.2; f = std::tanh(drive * f) / drive;
                    dlL.push(0.5 * (l + r) + fb * f);
                    yl = tone_r(yl); yr = yr * 0.95;
                }
                l += dlMix * yl; r += dlMix * yr;
            }
            if (rvOn) {   // plate: tight, bright; hall: larger, darker, slower; cloud: huge, modulated, optional shimmer
                const double scale = rvType == 0 ? 0.55 + 0.45 * size : rvType == 1 ? 0.9 + 0.8 * size : 1.4 + 1.2 * size;
                const double decay = rvType == 0 ? 0.45 + 0.45 * size : rvType == 1 ? 0.6 + 0.33 * size : 0.75 + 0.22 * size;
                const double dmpc = std::clamp((rvType == 0 ? 0.05 : rvType == 1 ? 0.2 : 0.3) + 0.6 * damp, 0.0, 0.92);
                double wl, wr;
                tank.process(0.5 * (l + r), preN, scale, decay, dmpc, rvType == 2 ? 24.0 : 8.0, rvType == 2 ? 0.5 : 1.0, shim, wl, wr);
                const double gw = std::sin(0.5 * PI * rvMix), gd = std::cos(0.5 * PI * rvMix * 0.6);   // keep the dry signal present
                l = gd * l + gw * wl; r = gd * r + gw * wr;
            }
            L[i] = (float)l; R[i] = (float)r;
        }
    }
private:
    double sr = 48000, bpm = 120; bool st = false;
    int p[FX_N];
    Tank tank; double fbHpL = 0, fbHpR = 0;
    Line ch, dlL, dlR, pre, sh; std::array<Line, 8> fdn; std::array<Allpass, 4> dif; double base[8] = {};
    double ph1 = 0, ph2 = 0.25, wph = 0, fph = 0, mph = 0, gph = 0, dcur = 12000, hp_a = 0, hp_z = 0, dz[8] = {};
    OnePole tone_l, tone_r;
    double bl1 = 0, bl2 = 0, br1 = 0, br2 = 0;
    double bbd_l(double x) { const double a = 1.0 - std::exp(-2 * PI * 9000 / sr); bl1 += a * (x - bl1); bl2 += a * (bl1 - bl2); return bl2; }   // BBD anti-alias / reconstruction
    double bbd_r(double x) { const double a = 1.0 - std::exp(-2 * PI * 9000 / sr); br1 += a * (x - br1); br2 += a * (br1 - br2); return br2; }
};

}  // namespace p800fx

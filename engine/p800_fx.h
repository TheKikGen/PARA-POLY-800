// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PRO8 - https://github.com/mtzvfilm/PRO8
// Adapted from PRO8. Stereo delay and reverb for PARA/POLY-800EX.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace p800fx {

enum Parameter {
    DelayOn, DelayType, DelayTime, DelayFeedback, DelayTone, DelayMix,
    ReverbOn, ReverbType, ReverbSize, ReverbPredelay, ReverbDamping, ReverbMix, ReverbShimmer,
    FX_N
};

static const double PI = 3.14159265358979323846;
inline double flush_denorm(double x) { return std::fabs(x) < 1e-30 ? 0.0 : x; }
struct OnePole { double a = 0, z = 0; double operator()(double x) { z = flush_denorm(z + a * (x - z)); return z; } };
struct Line {   // circular delay line with cubic (Hermite) fractional read
    std::vector<float> b; int w = 0, m = 0, filled = 0;
    void init(int n) {
        int s = 1;
        while (s < n + 4) s <<= 1;
        b.assign(s, 0.f); m = s - 1; clear();
    }
    void clear() { w = filled = 0; }
    float read(int index) const {
        const int distance = ((w - index - 1) & m) + 1;
        return distance <= filled ? b[index & m] : 0;
    }
    void push(double x) { b[w] = (float)x; w = (w + 1) & m; if (filled <= m) ++filled; }
    double tap(double d) const {   // d samples back (>= 2)
        if (!std::isfinite(d)) return 0;
        d = std::clamp(d, 2.0, (double)std::max(2, m - 2));
        double p = w - d; int i = (int)std::floor(p); double f = p - i;
        double y0 = read(i - 1), y1 = read(i), y2 = read(i + 1), y3 = read(i + 2);
        double c1 = 0.5 * (y2 - y0), c2 = y0 - 2.5 * y1 + 2 * y2 - 0.5 * y3, c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
    double at(int d) const { return read(w - d); }
};
// Plate / hall / cloud reverb: Dattorro's figure-of-eight tank (J. Dattorro, "Effect Design Part 1", JAES 1997), delay
// lengths from the paper (29761 Hz) scaled by the sample rate and the room size; input band-limit and 4 input diffusers,
// two modulated decay diffusers, damping, plus a high-pass in the tank (bass decays faster: no low-mid build-up / mud).
struct Tank {
    Line pre, id[4], ap1[2], dl1[2], ap2[2], dl2[2], sh;
    double bw = 0, dmp[2] = {0, 0}, hp[2] = {0, 0}, hpIn = 0, mph = 0, gph = 0, sr = 48000;
    double inputHighpass = 0, inputLowpass = 0, tankHighpass = 0;
    void init(double s) {
        sr = std::isfinite(s) && s >= 8000.0 && s <= 768000.0 ? s : 48000.0;
        inputHighpass = 1 - std::exp(-2 * PI * std::min(140.0, 0.45 * sr) / sr);
        inputLowpass = 1 - std::exp(-2 * PI * std::min(9500.0, 0.45 * sr) / sr);
        tankHighpass = 1 - std::exp(-2 * PI * std::min(110.0, 0.45 * sr) / sr);
        const double K = sr / 29761.0 * 2.6;   // room for size scaling up to 2.6
        static const int ID[4] = {142, 107, 379, 277}, AP1[2] = {672, 908}, DL1[2] = {4453, 4217}, AP2[2] = {1800, 2656}, DL2[2] = {3720, 3163};
        pre.init((int)(0.25 * sr) + 8); sh.init((int)(0.2 * sr));
        const int modPad = std::max(256, (int)std::ceil(32.0 * sr / 29761.0) + 16);
        for (int i = 0; i < 4; i++) id[i].init((int)(ID[i] * K) + 8);
        for (int i = 0; i < 2; i++) { ap1[i].init((int)(AP1[i] * K) + modPad); dl1[i].init((int)(DL1[i] * K) + 8); ap2[i].init((int)(AP2[i] * K) + 8); dl2[i].init((int)(DL2[i] * K) + 8); }
    }
    void reset() {
        pre.clear(); sh.clear();
        for (auto& line : id) line.clear();
        for (int i = 0; i < 2; ++i) {
            ap1[i].clear(); dl1[i].clear(); ap2[i].clear(); dl2[i].clear();
            dmp[i] = hp[i] = 0;
        }
        bw = hpIn = mph = gph = 0;
    }
    static double apf(Line& l, double d, double x, double g) { double v = l.tap(d); double u = x + g * v; l.push(u); return v - g * u; }
    // in: mono; scale: delay-length factor (1 = paper); decay 0..0.97; damp 0..0.9; modD: excursion (samples at 29761 Hz)
    void process(double in, double preN, double scale, double decay, double damp, double modD, double modHz, double shim, double& outL, double& outR) {
        const double f = sr / 29761.0 * scale;
        pre.push(in);
        const double x0 = preN <= 1 ? in : pre.tap(std::max(3.0, preN));
        double x = preN < 3 ? in + (x0 - in) * std::clamp((preN - 1) / 2, 0.0, 1.0) : x0;
        hpIn = flush_denorm(hpIn + inputHighpass * (x - hpIn)); x -= hpIn;        // input high-pass 140 Hz
        bw = flush_denorm(bw + inputLowpass * (x - bw)); x = bw;              // input band-limit
        static const double ID[4] = {142, 107, 379, 277}; const double IG[4] = {0.75, 0.75, 0.625, 0.625};
        for (int i = 0; i < 4; i++) x = apf(id[i], ID[i] * f, x, IG[i]);
        mph += modHz / sr; if (mph >= 1) mph -= 1;
        const double m0 = modD * f / scale * std::sin(2 * PI * mph), m1 = modD * f / scale * std::sin(2 * PI * (mph + 0.25));
        const double d2 = std::clamp(decay + 0.15, 0.25, 0.5);
        double fbL = dl2[1].tap(3163 * f), fbR = dl2[0].tap(3720 * f), sv = 0;
        sh.push(0.5 * (fbL + fbR));
        const double G = 0.1 * sr;
        if (G > 0) {
            gph += 1.0 / G;
            if (gph >= 1) gph -= 1;
            if (shim > 0) {   // octave up from the tank (two crossfaded grains at double speed), fed back into both halves
                auto grain = [&](double ph) { return sh.tap(G * (1 - ph) + 2) * std::sin(PI * ph); };
                sv = shim * 0.35 * (grain(gph) + grain(std::fmod(gph + 0.5, 1.0)));
            }
        }
        double in2[2] = {x + decay * (fbL + sv), x + decay * (fbR + sv)};
        static const double AP1[2] = {672, 908}, DL1[2] = {4453, 4217}, AP2[2] = {1800, 2656};
        for (int t = 0; t < 2; t++) {
            double v = apf(ap1[t], AP1[t] * f + (t ? m1 : m0) + 2, in2[t], -0.7);
            dl1[t].push(v); v = dl1[t].tap(DL1[t] * f);
            dmp[t] = flush_denorm(dmp[t] + (1 - damp) * (v - dmp[t])); v = dmp[t];                           // damping (high frequencies decay faster)
            hp[t] = flush_denorm(hp[t] + tankHighpass * (v - hp[t])); v -= hp[t];                                     // bass decays faster (anti-mud)
            v = apf(ap2[t], AP2[t] * f, decay * v, d2);
            dl2[t].push(v);
        }
        auto T = [&](Line& l, double d) { return l.tap(d * f); };
        outL = 0.6 * (T(dl1[1], 266) + T(dl1[1], 2974) - T(ap2[1], 1913) + T(dl2[1], 1996) - T(dl1[0], 1990) - T(ap2[0], 187) - T(dl2[0], 1066));
        outR = 0.6 * (T(dl1[0], 353) + T(dl1[0], 3627) - T(ap2[0], 1228) + T(dl2[0], 2673) - T(dl1[1], 2111) - T(ap2[1], 335) - T(dl2[1], 121));
    }
};

// Reverb tank law shared by the processor and the tail estimate: delay-length factor and loop decay per type.
inline double reverb_scale(int type, double size) { return type == 0 ? 0.55 + 0.45 * size : type == 1 ? 0.9 + 0.8 * size : 1.4 + 1.2 * size; }
inline double reverb_decay(int type, double size) { return type == 0 ? 0.45 + 0.45 * size : type == 1 ? 0.6 + 0.33 * size : 0.75 + 0.22 * size; }
inline double delay_time_seconds(double time) { return 0.01 * std::pow(200.0, std::clamp(time, 0.0, 1.0)); }

// Upper bounds on how long each effect rings after its input stops, until it is below `floor` (linear, re. full scale).
// All arguments are normalised 0..1 like the panel values. Every filter in the loops has gain <= 1, so the loop gain
// bounds the decay: delay 0.95 x feedback per pass of the delay time; reverb `decay` twice per pass of the longer tank
// half (plus its modulation excursion), after the pre-delay and input diffusers. Shimmer feeds an octave of the tank
// back in, so its decay is not bounded by the loop gain alone: full shimmer lengthened the measured Cloud tail by
// 17 % (133.6 -> 157.2 s at size 99); the estimate allows 25 %.
inline double delay_tail_seconds(double time, double feedback, double floor) {
    const double g = 0.95 * std::clamp(feedback, 0.0, 1.0), period = delay_time_seconds(time);
    const double passes = g > 1e-3 ? std::ceil(std::log(floor) / std::log(g)) : 1.0;
    return period * (passes + 1);
}
inline double reverb_tail_seconds(int type, double size, double predelay, double shimmer, double floor) {
    type = std::clamp(type, 0, 2); size = std::clamp(size, 0.0, 1.0);
    const double scale = reverb_scale(type, size), decay = reverb_decay(type, size);
    const double half = (908 + 4217 + 2656 + 3163 + 24) * scale / 29761.0;
    const double diffusers = (142 + 107 + 379 + 277) * scale / 29761.0;
    double halves = std::ceil(std::log(floor) / (2 * std::log(decay)));
    if (type == 2) halves *= 1 + 0.25 * std::clamp(shimmer, 0.0, 1.0);
    return 0.2 * std::clamp(predelay, 0.0, 1.0) + diffusers + (halves + 2) * half;
}

class FX {
public:
    explicit FX(double rate = 48000) { set_sample_rate(rate); }
    void set_sample_rate(double rate) {
        if (!std::isfinite(rate) || rate < 8000.0 || rate > 768000.0) rate = 48000.0;
        sr = rate; dampIn = -1;
        dlL.init((int)(2.6 * sr)); dlR.init((int)(2.6 * sr)); tank.init(sr);
        alpha = 1 - std::exp(-1 / (0.008 * sr));
        hpAlpha = 1 - std::exp(-2 * PI * std::min(120.0, 0.45 * sr) / sr);
        delayGlide[0] = 1 - std::exp(-4.0 / sr);
        delayGlide[1] = 1 - std::exp(-20.0 / sr);
        delayTarget = delay_seconds() * sr;
        reset();
    }
    void set(int index, int value) {
        if (index < 0 || index >= FX_N) return;
        const int clamped = (index == DelayOn || index == ReverbOn) ? std::clamp(value, 0, 1)
                          : (index == DelayType || index == ReverbType) ? std::clamp(value, 0, 2)
                                                                          : std::clamp(value, 0, 65535);
        if (p[index] == clamped) return;
        p[index] = clamped;
        if (index == DelayTime) delayTarget = delay_seconds() * sr;
        if (index == DelayTone) update_tone();
    }
    void reset() {
        dlL.clear(); dlR.clear(); tank.reset();
        toneL.z = toneR.z = toneOutL.z = hpL = hpR = wowPhase = flutterPhase = 0;
        activeDelay = lastDelay = p[DelayType]; activeReverb = lastReverb = p[ReverbType];
        // DelayOn/ReverbOn hold 0 or 1 (set() clamps them), not a 0..65535 level.
        delayGate = p[DelayOn] ? 1.0 : 0.0; reverbGate = p[ReverbOn] ? 1.0 : 0.0;
        delayCurrent = delayTarget;
        update_tone();
        for (int i = 0; i < FX_N; ++i) smooth[i] = normalized(i);
        smooth[DelayTone] = toneTarget;
    }
    void process2(float* L, float* R, int n) {
        if (!p[DelayOn] && !p[ReverbOn] && delayGate == 0 && reverbGate == 0) return;
        for (int i = 0; i < n; ++i) {
            double l = L[i], r = R[i];
            const bool delayOn = p[DelayOn] != 0, reverbOn = p[ReverbOn] != 0;
            const bool delayActiveBefore = delayGate > 0;
            if (ramp_gate(delayGate, activeDelay, DelayType, delayOn)) {
                if (activeDelay != lastDelay) {
                    if ((activeDelay == 2) != (lastDelay == 2)) {
                        dlL.clear(); dlR.clear();
                        toneL.z = toneR.z = toneOutL.z = hpL = hpR = 0;
                    }
                    lastDelay = activeDelay;
                    update_tone();
                }
                process_delay(l, r);
            } else if (delayActiveBefore) {
                dlL.clear(); dlR.clear();
                toneL.z = toneR.z = toneOutL.z = hpL = hpR = 0;
            }
            const bool reverbActiveBefore = reverbGate > 0;
            if (ramp_gate(reverbGate, activeReverb, ReverbType, reverbOn)) {
                if (activeReverb != lastReverb) {
                    tank.reset();
                    lastReverb = activeReverb;
                }
                process_reverb(l, r);
            } else if (reverbActiveBefore) {
                tank.reset();
            }
            L[i] = (float)l; R[i] = (float)r;
        }
    }

private:
    double sr = 48000, alpha = 1, hpAlpha = 0;
    std::array<int, FX_N> p{};
    std::array<double, FX_N> smooth{};
    Tank tank;
    Line dlL, dlR;
    OnePole toneL, toneR, toneOutL;
    int activeDelay = 0, activeReverb = 0, lastDelay = 0, lastReverb = 0;
    double dampIn = -1, dampPole = 0;   // reverb damping as voiced at 48 kHz, and its pole at sr
    double delayGate = 0, reverbGate = 0, delayTarget = 0, delayCurrent = 0, delayGlide[2]{};
    double toneTarget = 0, hpL = 0, hpR = 0, wowPhase = 0, flutterPhase = 0;

    double normalized(int index) const { return p[index] / 65535.0; }
    double delay_seconds() const { return delay_time_seconds(normalized(DelayTime)); }
    double ramp(int index, double target) {
        smooth[index] = flush_denorm(smooth[index] + alpha * (target - smooth[index]));
        return smooth[index];
    }
    bool ramp_gate(double& gate, int& activeType, int typeIndex, bool enabled) {
        if (gate < 0.001) {
            if (activeType != p[typeIndex]) {
                activeType = p[typeIndex];
                gate = 0;
            }
            if (!enabled) gate = 0;
        }
        gate = flush_denorm(gate + alpha * ((enabled && activeType == p[typeIndex] ? 1.0 : 0.0) - gate));
        return gate > 0;
    }
    void update_tone() {
        const double u = normalized(DelayTone);
        const double rawHz = activeDelay == 0 ? 1500 * std::pow(6.0, u)
                           : activeDelay == 1 ? 900 * std::pow(5.0, u)
                                              : 2500 * std::pow(7.0, u);
        const double hz = std::min(rawHz, 0.45 * sr);
        toneTarget = 1 - std::exp(-2 * PI * hz / sr);
    }
    void process_delay(double& l, double& r) {
        delayCurrent = flush_denorm(delayCurrent + (delayTarget - delayCurrent) * delayGlide[activeDelay != 0]);
        double wobble = 0;
        if (activeDelay < 2) {
            wowPhase += (activeDelay == 0 ? 0.55 : 0.3) / sr;
            if (wowPhase >= 1) wowPhase -= 1;
            wobble = (activeDelay == 0 ? 0.0011 : 0.0007) * std::sin(2 * PI * wowPhase);
            if (activeDelay == 0) {
                flutterPhase += 5.8 / sr;
                if (flutterPhase >= 1) flutterPhase -= 1;
                wobble += 0.00018 * std::sin(2 * PI * flutterPhase);
            }
        }
        const double d = std::max(2.0, delayCurrent + wobble * sr);
        const double feedback = 0.95 * ramp(DelayFeedback, normalized(DelayFeedback));
        const double mix = delayGate * ramp(DelayMix, normalized(DelayMix));
        toneL.a = toneR.a = toneOutL.a = ramp(DelayTone, toneTarget);
        double yl = dlL.tap(d), yr;
        if (activeDelay == 2) {
            yr = dlR.tap(d);
            yl = toneL(yl); yr = toneR(yr);
            hpL = flush_denorm(hpL + hpAlpha * (yl - hpL)); yl -= hpL;
            hpR = flush_denorm(hpR + hpAlpha * (yr - hpR)); yr -= hpR;
            dlL.push(0.5 * (l + r) + feedback * yr); dlR.push(feedback * yl);
        } else {
            yr = toneR(0.95 * dlL.tap(d + 0.011 * sr));
            double f = toneL(yl);
            hpL = flush_denorm(hpL + hpAlpha * (f - hpL)); f -= hpL;
            const double drive = activeDelay == 0 ? 1.6 : 1.2;
            dlL.push(0.5 * (l + r) + feedback * std::tanh(drive * f) / drive);
            yl = toneOutL(yl);
        }
        l += mix * yl; r += mix * yr;
    }
    void process_reverb(double& l, double& r) {
        const int type = activeReverb;
        const double size = ramp(ReverbSize, normalized(ReverbSize));
        const double damp = ramp(ReverbDamping, normalized(ReverbDamping));
        const double mix = reverbGate * ramp(ReverbMix, normalized(ReverbMix));
        const double shim = ramp(ReverbShimmer, type == 2 ? normalized(ReverbShimmer) : 0);
        const double pre = ramp(ReverbPredelay, normalized(ReverbPredelay)) * 0.2 * sr;
        const double scale = reverb_scale(type, size);
        const double decay = reverb_decay(type, size);
        const double damping = std::clamp((type == 0 ? 0.05 : type == 1 ? 0.2 : 0.3) + 0.6 * damp, 0.0, 0.92);
        double wl, wr;
        // The tank's damping is a per-sample one-pole voiced at 48 kHz: its pole is scaled to the sample rate so the
        // reverb's colour and decay do not change with it (unscaled, 192 kHz rang ~13 dB longer after 80 s).
        if (damping != dampIn) { dampIn = damping; dampPole = std::pow(damping, 48000.0 / sr); }
        tank.process(0.5 * (l + r), pre, scale, decay, dampPole, type == 2 ? 24.0 : 8.0, type == 2 ? 0.5 : 1.0, shim, wl, wr);
        const double wet = std::sin(0.5 * PI * mix), dry = std::cos(0.5 * PI * mix * 0.6);
        l = dry * l + wet * wl; r = dry * r + wet * wr;
    }
};

}  // namespace p800fx

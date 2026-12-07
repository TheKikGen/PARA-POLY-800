// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 mtzvfilm. PARA/POLY-800
// Poly-800 engine - built only from measurements of a real Korg Poly-800 (references to recordings/, analysis/ and docs/
// in the comments point to the private measurement repository).
//
// Runs internally at 2x the host rate:
//   master clock (A4, bend CV smoothed, slow drift) -> CLK1 / CLK2 (detune = pulse removal = frequency x (1 - 2^(k-1)/256))
//   -> MSM5232 dividers N = round(301 * 2^((9-pc)/12)), octaves by /2, footages above C8 fold an octave
//   -> footage counters 16' 8' 4' 2' (free running; 16' edges ~1 us ahead of the others), unipolar 0/1 outputs,
//      every edge a band-limited step (Kaiser-windowed-sinc BLEP at its exact sub-sample time)
//   -> 8 channels = 2 groups x 4: WHOLE voice i -> group i/4, channel i%4; DOUBLE: DCO1 -> group 1, DCO2 -> group 2
//   -> measured footage gains per group (square network 1:1:1:1 / saw ~1, 1/2, 1/4, 1/8) + per-channel deviation
//   -> voice gate (pedestal 7 %; open while the DEG is not silent) x DEG1/DEG2 (CPU envelope, see DEG below)
//   -> + gated noise (measured density) -> DCO level law -> sum -> y = x - 0.0108 x^3
//   -> per-footage line HP (16' 8.2 Hz, 8' 2.4 Hz) -> sum -> fixed path HP2(10.8 Hz, Q .43) HP1(21.7 Hz) LP2(18.8 kHz,
//      Q .67) LP1(10.0 kHz) -> + large-step dips (per group)
//   -> halfband decimator -> host rate
// All tables (dividers, level law, bend curve, BLEP, decimator) are generated from formulas at construction.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace p800 {

inline constexpr double PI = 3.14159265358979323846;

// ---------------------------------------------------------------- measured constants
constexpr double DIV_A = 301.0;
constexpr int KEY_LO = 36, KEY_HI = 84;
constexpr double EPS_LOW = 0.07;            // unipolar low level while a voice is open (note-on pedestal)
constexpr double OFF_TAU = 0.000108;        // s, gate close at release 0
constexpr double BEND_TAU = 0.015;          // s, bend CV smoothing
constexpr double CUBIC = -0.0108;           // after the level control
constexpr double LEAD16 = 1.0e-6;           // s, 16' edges ahead of 8' 4' 2' (edge-glitch fit)
// gated noise: ~-72 dBFS RMS in 20 Hz..20 kHz per open voice at level 31 -> white density per Hz
const double NOISE_DENS = std::pow(10.0, -72.0 / 10.0) / 20000.0;
// footage gains (dBFS bipolar amplitude, level 31) per MSM5232 GROUP [group 1, group 2][16' 8' 4' 2'] (each group has
// its own waveform network): group mean over its 4 channels (analysis/channel_gains.json)
constexpr double GAIN_SQ[2][4] = {{-21.792, -21.359, -21.194, -21.033}, {-21.426, -21.036, -20.797, -20.638}};
constexpr double GAIN_SAW[2][4] = {{-14.152, -19.693, -25.567, -31.318}, {-13.370, -18.920, -24.698, -30.596}};
// per-channel deviation [group][channel][footage] in dB (wave, level and octave independent; voice runs 27.11)
constexpr double CH_DEV[2][4][4] = {{{+0.054, +0.104, +0.144, +0.043}, {+0.026, -0.007, +0.088, +0.130}, {-0.039, +0.022, -0.113, -0.079}, {-0.041, -0.118, -0.119, -0.094}}, {{-0.045, +0.048, -0.069, -0.051}, {-0.020, -0.063, -0.020, -0.029}, {+0.014, -0.038, -0.003, +0.013}, {+0.052, +0.053, +0.092, +0.068}}};
constexpr int FEET_R[4] = {1, 2, 4, 8};
// duty asymmetry: the falling edge of each footage is late by DUTY seconds (high part longer if > 0), from the even
// harmonics of long single-footage notes (28.11): flat even harmonics, constant time over C3..C5, sign from the phase.
// Square 16' is at the noise floor (0); saw 16' even harmonics are the post-edge dip, not a duty shift (0).
// [square, saw][16' 8' 4' 2']
constexpr double DUTY[2][4] = {{0.0, 0.36e-6, 0.26e-6, 0.26e-6}, {0.0, 0.35e-6, 0.24e-6, 0.29e-6}};
// footage bus loading: gain change (dB) of a footage when n footages of the channel are on [footage][n] (15 combos x
// C3..C6 measured, analysis/bus_loading.json)
constexpr double BUS_SQ[4][5] = {{+0.000, +0.000, -0.017, -0.084, -0.094}, {+0.000, +0.000, -0.018, -0.089, -0.093}, {+0.000, +0.000, -0.021, -0.092, -0.096}, {+0.000, +0.000, -0.025, -0.094, -0.100}};
constexpr double BUS_SAW[4][5] = {{+0.000, +0.000, -0.025, -0.034, -0.044}, {+0.000, +0.000, -0.040, -0.089, -0.117}, {+0.000, +0.000, -0.058, -0.137, -0.173}, {+0.000, +0.000, -0.077, -0.207, -0.250}};
constexpr double LV_S = 0.03977, LV_L0 = 4.22031, LV_K = 0.62402, LV_C = 0.05816, LV_FLOOR = 0.00216;
constexpr int BEND_N = 19;
constexpr double BEND_K[BEND_N] = {-64, -48, -32, -24, -16, -12, -8, -4, -2, 0, 2, 4, 8, 12, 16, 24, 32, 48, 63};
constexpr double BEND_C[BEND_N] = {-699.8, -528.3, -357.9, -274.9, -192.2, -151.1, -108.7, -58.3, -23.8, 1.1, 31.4,
                                   63.8, 124.4, 180.8, 234.3, 332.9, 424.7, 602.3, 756.8};
// large-step dip (per MSM5232 group / NJM2069 VCA): when the group's composite step exceeds ~0.36-0.40 FS the output
// dips by a fixed ~10 mFS for ~200 us (threshold measured 28.11 on square / saw / 8+4+2 sums at 16 levels: no dip below
// 0.35 FS, constant above 0.40 FS). Kernel = median measured shape at the output, 4 us grid; mirrored for falling steps
// Rising steps only: a mirrored effect on falling steps would cancel the even harmonics the unit shows (saw 16'
// alone: -61 dBFS). Threshold per channel; single footages trigger too (saw 16' voice 0 at 0.395 FS dips).
constexpr double DIP_AMP = 0.0110, DIP_AMP_F0 = 65.0, DIP_AMP_EXP = -0.186, DIP_DT = 4e-6;   // amplitude at f16 = 65 Hz,
// scaled by (f16 / 65 Hz)^-0.186 (C3 -11, C5 -8.5 mFS on all 8 voices, 28.11)
#ifndef P800_MULTI_TAU
#define P800_MULTI_TAU 0.0     // tested 2..6 us: worse (28.11) -> off
#endif
constexpr double MULTI_TAU = P800_MULTI_TAU;     // s, extra rise time of edges where >= 2 outputs of a group switch at once
// threshold zone per group VCA (measured: group 1 / voice 0 no dip <= 0.39 FS, full >= 0.42; group 2 / voice 4 partial
// 0.34-0.37, full >= 0.38) - each group has its own NJM2069 VCA
// per channel (voice runs 28.11, every voice from 0.31 to 0.84 FS steps): centre of the threshold zone [group][channel]
// Trigger = weighted rising step Q = sum(step_f * DIP_W[wave][f]); fitted on all 8 voices x 12 programs + singles
// with zero misclassifications (analysis/dip_trigger.json, 28.11): a switch, the dip is either full or absent.
constexpr double DIP_W[2][4] = {{0.6, 1.0, 1.0, 1.0}, {1.15, 0.65, 0.65, 0.65}};   // [square, saw][16' 8' 4' 2']
constexpr double DIP_TH[2][4] = {{0.391, 0.358, 0.324, 0.322}, {0.339, 0.339, 0.340, 0.343}};   // [group][channel]
constexpr double DIP_TH_W = 0.006;              // half width of the switch zone (Q units)
// tail (from the first positive sample after 60 us) scales with pitch on its own: hardware lv31-minus-lv16 sweep,
// voice 0, C2-C6 (recordings/low/dipsweep, analysis/dip_vs_pitch.json, 28.11): core ~ f16^-0.189, tail ~ f16^+0.471
// -> tail factor (f16 / DIP_TAIL_F0)^(0.471 + 0.186) on top of the core law
constexpr int DIP_TZ = 46;
constexpr double DIP_TAIL_F0 = 130.0, DIP_TAIL_EXP = 0.657;
constexpr int DIP_N = 251;
// kernel fitted on 75 report cases (tools/p8_dipkernel.py, 28.11): core -12.8 mFS at ~80 us, positive tail +2..+3 mFS
// to ~0.9 ms (the old 300 us kernel had no tail)
constexpr double DIP_K[DIP_N] = {0.0000, -0.4055, -0.4055, -0.4055, -0.4510, -0.5123, -0.5752, -0.6402, -0.7078, -0.7773, -0.8473, -0.9160, -0.9807, -1.0390, -1.0884, -1.1272, -1.1544, -1.1698, -1.1745, -1.1702, -1.1594, -1.1448, -1.1293, -1.1153, -1.1046, -1.0981, -1.0957, -1.0963, -1.0980, -1.0979, -1.0933, -1.0811, -1.0585, -1.0236, -0.9753, -0.9134, -0.8386, -0.7529, -0.6586, -0.5590, -0.4572, -0.3564, -0.2597, -0.1694, -0.0874, -0.0148, 0.0480, 0.1010, 0.1450, 0.1807, 0.2092, 0.2315, 0.2487, 0.2616, 0.2708, 0.2769, 0.2803, 0.2814, 0.2804, 0.2776, 0.2736, 0.2686, 0.2633, 0.2580, 0.2531, 0.2490, 0.2457, 0.2434, 0.2420, 0.2412, 0.2407, 0.2403, 0.2398, 0.2390, 0.2379, 0.2366, 0.2353, 0.2344, 0.2341, 0.2347, 0.2364, 0.2393, 0.2431, 0.2476, 0.2522, 0.2564, 0.2595, 0.2609, 0.2601, 0.2568, 0.2510, 0.2428, 0.2326, 0.2210, 0.2088, 0.1967, 0.1855, 0.1759, 0.1684, 0.1633, 0.1607, 0.1605, 0.1623, 0.1657, 0.1702, 0.1752, 0.1803, 0.1851, 0.1891, 0.1923, 0.1944, 0.1955, 0.1954, 0.1943, 0.1920, 0.1886, 0.1841, 0.1783, 0.1712, 0.1630, 0.1536, 0.1434, 0.1325, 0.1215, 0.1107, 0.1007, 0.0920, 0.0852, 0.0806, 0.0785, 0.0790, 0.0821, 0.0876, 0.0951, 0.1042, 0.1144, 0.1251, 0.1359, 0.1463, 0.1559, 0.1644, 0.1714, 0.1770, 0.1809, 0.1830, 0.1833, 0.1819, 0.1786, 0.1736, 0.1670, 0.1590, 0.1497, 0.1397, 0.1292, 0.1187, 0.1089, 0.1001, 0.0929, 0.0875, 0.0843, 0.0834, 0.0846, 0.0878, 0.0926, 0.0986, 0.1052, 0.1121, 0.1187, 0.1247, 0.1299, 0.1341, 0.1374, 0.1398, 0.1414, 0.1425, 0.1432, 0.1436, 0.1437, 0.1436, 0.1431, 0.1422, 0.1406, 0.1383, 0.1352, 0.1313, 0.1266, 0.1213, 0.1156, 0.1099, 0.1044, 0.0995, 0.0954, 0.0923, 0.0903, 0.0895, 0.0898, 0.0911, 0.0932, 0.0959, 0.0990, 0.1023, 0.1036, 0.1046, 0.1053, 0.1054, 0.1049, 0.1037, 0.1017, 0.0987, 0.0948, 0.0899, 0.0842, 0.0776, 0.0706, 0.0633, 0.0561, 0.0494, 0.0435, 0.0387, 0.0350, 0.0325, 0.0312, 0.0308, 0.0308, 0.0311, 0.0311, 0.0306, 0.0294, 0.0275, 0.0248, 0.0217, 0.0186, 0.0159, 0.0140, 0.0132, 0.0139, 0.0160, 0.0193, 0.0237, 0.0284, 0.0330, 0.0367, 0.0390, 0.0395, 0.0379, 0.0343, 0.0288, 0.0219, 0.0143, 0.0068, 0.0000};
// low-frequency part refitted in the time domain on 50 low-note single-footage periods (28.11): common HP2/HP1 plus a
// first-order HP per footage line before the sum (analysis/fixed_path_lf.json); LP part from the harmonic fit
// VCF (NJM2069 four OTA-C stages, fitted on recordings/vcf/cutoff, res/grid, vcf3 and vcf_drive).
// Resonance reaches k = 2.984 at 15. The feedback gives a DC gain of 1 / (1 + k).
// fc law: log2 fe = q0 + q1 x + q2 x^2 + q3 x^3, x = cutoff / 99,
// fc = fe / (1 + (fe / fm)^p)^(1/p). KBD: offset in cutoff steps, full = +1/semitone from C4, half = +1/2 from C6.
constexpr double VCF_L[6] = {6.8573565, 7.7269255, 0.4697015, -0.4015591, 10.0011533, 13.6151742};
// passband gain vs cutoff: -A / (1 + exp((cutoff - c0) / w)) dB re cutoff 99
constexpr double VCF_G[3] = {0.2408599, 50.2214971, 0.5004423};
constexpr double VCF_K[3] = {0.2305686, 2.0589824, 0.0500008};
// Shared cutoff calibration across the original sweeps and the follow-up drive recordings.
constexpr double VCF_FC_SCALE = 1.012;
// OTA differential input scale in engine units, fitted to the level 8/31 spectral change in vcf_drive.
constexpr double VCF_OTA_DRIVE = 0.45;
// fixed path top end re-fitted with NJM2069 VCF at cutoff 99 (~21.87 kHz) inside
constexpr double P_RLPF = 60700.0, P_RLPQ = 0.3520;
constexpr double P_HP2F = 10.7900, P_HP2Q = 0.4323, P_HP1F = 21.6533, P_LP2F = 18824.3, P_LP2Q = 0.6721, P_LP1F = 10015.9;
// Hz [square, saw][16' 8' 4' 2'] (0 = none). Saw lines measured from long low notes C2-C3 (recordings/low/run1, 28.11):
// phase fit 0.12 deg rms; square re-fit there 8.32 / 2.56 Hz (= the old values within noise)
// small square law on the high-passed lines pre-VCA (normalized to level 16 so two-tone IMD2 & 16' H2 stay constant
// across DCO level 8..31 as on the unit; square 0.025, saw 0.012)
constexpr double LINE_Q[2] = {0.025, 0.012};
constexpr double FOOT_HP[2][4] = {{8.1938, 2.3809, 0.0, 0.0}, {7.64, 1.70, 0.0, 0.0}};

// ---------------------------------------------------------------- formulas
inline int divider(int pc) { return (int)std::lround(DIV_A * std::pow(2.0, (9 - pc) / 12.0)); }
inline double note_freq_8ft(int note, double a4) {
    int pc = ((note % 12) + 12) % 12, octv = (note - pc) / 12 - 5;
    return a4 * DIV_A / divider(pc) * std::pow(2.0, octv);
}
inline double detune_factor(int k) { return k == 0 ? 1.0 : 1.0 - std::pow(2.0, k - 1) / 256.0; }
inline double level_lin(double L) { return LV_S * LV_K * std::log1p(std::exp((L - LV_L0) / LV_K)) * (1 - LV_C * (L / 31) * (L / 31)); }
// measured residual of the level law (dB re level 31; POLY800_CALIB level_v1: square 8', saw 8', saw all feet,
// square 16' x C2..C6 x 5 repeats; levels 4..15 refit on level_v2 (DCO1 and DCO2 alone, square 8', C2/C4/C6, 5 repeats:
// both DCOs share the law within 0.1 dB). Levels 0..3: LV_LOW_DB.
constexpr double LV_CORR_DB[32] = {+0.000, +0.000, +0.000, +0.000, +0.161, +1.346, +0.709, +0.321, +0.086, -0.007, -0.053, -0.073, -0.083, -0.080, -0.072, -0.058, -0.052, -0.034, -0.012, +0.006, +0.028, +0.056, +0.083, +0.113, +0.133, +0.167, +0.199, +0.233, +0.257, +0.298, +0.310, +0.000};
// levels 0..3 re level 4 (level_v2, mean of DCO1 / DCO2 x C2 / C4 / C6, coherent over 5 repeats; holdout saw all feet
// L1 / L2 agree within 3 dB): 0..2 are the VCA leak; 3 is an upper bound (square 8' at the capture floor there)
constexpr double LV_LOW_DB[4] = {-57.9, -52.7, -55.5, -43.7};
inline double level_gain(int L) {
    L = std::clamp(L, 0, 31);
    if (L <= 3) return level_gain(4) * std::pow(10.0, LV_LOW_DB[L] / 20);   // VCA leak / threshold (level_v2)
    double g = level_lin(L) / level_lin(31) * std::pow(10.0, LV_CORR_DB[L] / 20); return std::sqrt(g * g + LV_FLOOR * LV_FLOOR);
}
inline double bend_cents(int msb, double depth) {
    double m = msb - 64;
    if (m <= BEND_K[0]) return depth * BEND_C[0];
    for (int i = 1; i < BEND_N; i++)
        if (m <= BEND_K[i]) return depth * (BEND_C[i - 1] + (BEND_C[i] - BEND_C[i - 1]) * (m - BEND_K[i - 1]) / (BEND_K[i] - BEND_K[i - 1]));
    return depth * BEND_C[BEND_N - 1];
}
inline int fold_key(int n) { while (n < KEY_LO) n += 12; while (n > KEY_HI) n -= 12; return n; }
// DCO1 / DCO2 relative phase in DOUBLE: a new key on a voice starts DCO2 at a UNIFORM random phase re DCO1 (POLY800_CALIB
// dbl_v1: 25 unison note-ons fitted from H1/H3/H5/H7 to 0.01..0.5 dB, phases spread over the whole cycle, chi2 9.8 / 9 dof
// against uniform; the earlier fixed per voice / key hash gave every note the same timbre). The phase is kept while the
// same key is replayed on the same voice (not tested by these data).
inline double bessel_i0(double x) { double s = 1, t = 1; for (int k = 1; k < 50; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; }

inline double flush_denorm(double x) { return std::fabs(x) < 1e-30 ? 0.0 : x; }

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set(const double b[3], const double a[3], double fs, double f0) {   // analog b(s)/a(s), bilinear prewarped at f0
        double w0 = 2 * PI * std::min(f0, 0.45 * fs), k = w0 / std::tan(w0 / (2 * fs));
        double B0 = b[0] * k * k + b[1] * k + b[2], B1 = 2 * b[2] - 2 * b[0] * k * k, B2 = b[0] * k * k - b[1] * k + b[2];
        double A0 = a[0] * k * k + a[1] * k + a[2], A1 = 2 * a[2] - 2 * a[0] * k * k, A2 = a[0] * k * k - a[1] * k + a[2];
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0; z1 = z2 = 0;
    }
    double tick(double x) {
        double y = b0 * x + z1;
        z1 = flush_denorm(b1 * x - a1 * y + z2);
        z2 = flush_denorm(b2 * x - a2 * y);
        return y;
    }
};

// band-limited step residual: Kaiser-windowed sinc (cutoff = internal Nyquist), Z zero crossings each side,
// OVS table points per sample, integrated numerically; residual = bl_step(t) - (t >= 0)
struct Blep {
    static constexpr int Z = 16, OVS = 512, N = 2 * Z * OVS + 1;
    std::vector<double> r;
    Blep() {
        std::vector<double> h(N); const double beta = 9.0, i0b = bessel_i0(beta);
        for (int i = 0; i < N; i++) {
            double t = (double)(i - Z * OVS) / OVS, x = t / Z;
            double w = std::fabs(x) <= 1 ? bessel_i0(beta * std::sqrt(std::max(0.0, 1 - x * x))) / i0b : 0;
            h[i] = (i == Z * OVS ? 1.0 : std::sin(PI * t) / (PI * t)) * w;
        }
        r.assign(N, 0); double s = 0, tot = 0; for (double v : h) tot += v;
        for (int i = 0; i < N; i++) { s += h[i]; r[i] = (s - 0.5 * h[i]) / tot - (i >= Z * OVS ? 1.0 : 0.0); }
    }
    double at(double t) const {   // t in samples
        double u = (t + Z) * OVS; if (!(u > 0 && u < N - 1)) return 0; int i = (int)u; double f = u - i;
        return r[i] + f * (r[i + 1] - r[i]);
    }
    // residual of the band-limited step smoothed by a one-pole of tau (samples): slower multi-output edges
    std::vector<double> rs;
    void makeSlow(double tauSamples) {
        rs.resize(N);
        const double a = std::exp(-1.0 / (tauSamples * OVS));
        double y = 0;
        for (int i = 0; i < N; ++i) {
            const double idealStep = i >= Z * OVS ? 1.0 : 0.0;
            y = a * y + (1 - a) * (r[i] + idealStep);
            rs[i] = y - idealStep;
        }
    }
    double atSlow(double t) const {
        double u = (t + Z) * OVS; if (!std::isfinite(u) || u <= 0) return 0; if (u >= N - 1) return rs[N - 1]; int i = (int)u; double f = u - i;
        return rs[i] + f * (rs[i + 1] - rs[i]);
    }
};

// ---------------------------------------------------------------- program (DCO part), raw values as on the unit
// DEG (envelopes computed by the unit's CPU; recordings/degA, recordings/degB, analysis/degab, docs/LOG.md 28.11):
// every DEG is an 8-bit value U (0 = full, 255 = silent) moved by the CPU once per envelope tick (DEG_TICK, measured
// 5.29 ms; channels are served in turn within the tick: voice channel k at slot k (k < 5) or k + 1, DEG3 at slot 9 of 16).
// Each stage is a RAMP (values 0..24: a fixed step per tick, landing exactly on the target) or a CREEP (values 25..31:
// one step every `rate` ticks), see EnvStage below. Attack 255 -> 0, decay -> level(B), slope -> level(S)
// (also upwards), release -> 255; a new key restarts the attack from the CURRENT value; release starts from the
// current value. The structure reproduces every measured stage (attack / release 0..31, levels, 16 combinations
// incl. presets 85 / 53 / 65 DEG1): stage error median 0.06-0.13 dB.
// Level law (measured, recordings/degB/levels): level(v) = 8 v (v <= 24), 192 + 9 (v - 24) (25..30), 254 (31).
// Rate law (from the measured stage times, analysis/deg_time_full.json; integer step per tick): ceil(255 / (v + 1))
// for v <= 8, 27 at 9, 23 - 2 (v - 10) for 10..18, 25 - v for 19..24; values 25..31 step 1 every 2,3,4,5,6,8,10 ticks.
// The DAC value is held per voice (sample and hold) and smoothed (1-pole, DEG_TAU) before the VCA, whose gain
// law is deg_amp(E), E = 255 - U (fit within +-0.11 dB on the 15 levels 3..31). Note-on / note-off reach the CPU DEG_LON / DEG_LOFF
// later and act from the channel's next tick. While a key is held the VCA leaks the tone at DEG_LEAK_DB (heard with
// sustain 0). DEG3 (VCF / noise) uses the same stages, its output is E / 254 (linear).
// DEG_TAU / DEG_LON refit on POLY800_CALIB env_v1 (07.12.2026, note-on time = MIDI send on the ADC clock, PARA averaged over
// 6 tick phases): fast stages (attack 0..8, release 0..8, decay 0..8) crossing-time rms 3.79 -> 1.86 ms (was 4.3 / 9.5 ms);
// holdout (13 programs x 3 notes) mean -4.36 -> -1.51 ms, rms 6.20 -> 4.62 ms. Known residue: slow attacks 25..27 end one
// creep period early on the unit (10..22 ms of 2.7..5.4 s), slow releases differ by up to 28 ms at -40 dB.
constexpr double DEG_TICK = 5.29e-3, DEG_TAU = 2.5e-3, DEG_LON = 8.0e-3, DEG_LOFF = 7.0e-3, DEG_LEAK_DB = -87.7;
constexpr double DEG_G[4] = {10.61, 2.0776, -0.2355, -0.06594};   // VCA law: ((E - e0) / (254 - e0))^p * exp(k (E/254 - 1)) x 10^(G3/20)
// G3 makes E = 255 unity: the gate envelope (A0 D31 B31 Sl31 S31) stays at U = 0 (E = 255) on the unit, and the DCO
// level calibration (per-voice gains, report) was made with gain 1 at that setting (DCO report median 0.090 -> 0.039 dB)
inline int deg_lvl(int v) { v = std::clamp(v, 0, 31); return v <= 24 ? 8 * v : v < 31 ? 192 + 9 * (v - 24) : 254; }
inline int deg_rate(int v) {
    v = std::clamp(v, 0, 31);
    if (v <= 8) return (int)std::ceil(255.0 / (v + 1)); if (v == 9) return 27; if (v <= 18) return 23 - 2 * (v - 10);
    if (v <= 24) return 25 - v; static const int slow[7] = {2, 3, 4, 5, 6, 8, 10}; return slow[v - 25];
}
inline double deg_amp(double E) {
    double x = (E - DEG_G[0]) / (254.0 - DEG_G[0]); if (x <= 0) return 0.0;
    return std::pow(x, DEG_G[1]) * std::exp(DEG_G[2] * (E / 254.0 - 1)) * std::pow(10.0, DEG_G[3] / 20);
}
// Envelope stages. Each stage moves U either as a RAMP (a fixed step per tick for a number of ticks, then exactly onto
// its target) or, for the slow values 25..31, as a CREEP (one step every `period` ticks, a number of times). Counts are
// derived from the distance to the target and the rate, as measured (recordings/degA, degB): a RAMP of distance D at
// rate r takes D / r + 1 ticks (the last tick lands on the target); a CREEP makes its moves and then hands over without
// a final correction (decay ends one step short of the break level; a rising slope one step short of the sustain).
struct EnvStage { int type = 0, count = 0, step = 0, target = 0, period = 1, dir = 0; };   // type 0 hold, 1 ramp, 2 creep
struct DegTab { EnvStage decay, slope; int attackRate = 1, releaseRate = 1; bool attackCreep = false, releaseCreep = false; };
inline DegTab deg_tab(const int* d) {   // d = attack, decay, break, slope, sustain, release (0..31)
    DegTab t;
    t.attackRate = deg_rate(d[0]); t.attackCreep = d[0] >= 25;
    {   // decay: from full (U = 0) to the break level
        const int r = deg_rate(d[1]), u = 255 - deg_lvl(d[2]);
        t.decay = d[1] < 25 ? EnvStage{1, u / r + 1, r, u, 1, 0} : EnvStage{2, u, 0, 0, r, +1};
    }
    {   // slope: from the break level to the sustain level (either direction)
        const int r = deg_rate(d[3]), from = deg_lvl(d[2]), to = deg_lvl(d[4]), diff = from - to;
        if (d[3] < 25) t.slope = EnvStage{1, std::abs(diff) / r + 1, diff < 0 ? -r : r, 255 - to, 1, 0};
        else t.slope = diff >= 0 ? EnvStage{2, diff + 1, 0, 0, r, +1} : EnvStage{2, -diff, 0, 0, r, -1};
    }
    t.releaseRate = deg_rate(d[5]); t.releaseCreep = d[5] >= 25;
    return t;
}
struct DegCh {                                     // one envelope channel: DAC value U (0 = full, 255 = silent) and its stage
    enum { ATTACK, DECAY, SLOPE, HOLD, RELEASE, IDLE };
    int U = 255, stage = IDLE, type = 0, cnt = 0, step = 0, target = 0, period = 1, pc = 0, dir = 0; double lp = 0;
    void begin(const EnvStage& s, int st) { stage = st; type = s.type; cnt = s.count; step = s.step; target = s.target; period = s.period; pc = s.period; dir = s.dir; }
    void next(const DegTab& t) {
        if (stage == ATTACK) begin(t.decay, DECAY); else if (stage == DECAY) begin(t.slope, SLOPE);
        else { stage = stage == SLOPE ? HOLD : IDLE; type = 0; }
    }
    void on(const DegTab& t) {                     // a key restarts the attack from the current value
        const int r = t.attackRate;
        if (!t.attackCreep) begin(EnvStage{1, U / r + 1, -r, 0, 1, 0}, ATTACK); else begin(EnvStage{2, U + 1, 0, 0, r, -1}, ATTACK);
    }
    void off(const DegTab& t) {                    // release from the current value; nothing to do when already silent
        if (U == 255) { stage = IDLE; type = 0; return; }
        const int r = t.releaseRate;
        if (!t.releaseCreep) begin(EnvStage{1, (255 - U) / r + 1, r, 255, 1, 0}, RELEASE); else begin(EnvStage{2, 256 - U, 0, 0, r, +1}, RELEASE);
    }
    void edit(const int* before, const int* after, const DegTab& t) {
        if (stage == ATTACK && before[0] != after[0]) on(t);
        else if (stage == RELEASE && before[5] != after[5]) off(t);
        else if (stage == DECAY && (before[1] != after[1] || before[2] != after[2]))
            move_to(255 - deg_lvl(after[2]), after[1]);
        else if (stage == SLOPE && (before[3] != after[3] || before[4] != after[4]))
            move_to(255 - deg_lvl(after[4]), after[3]);
        else if (stage == HOLD && before[4] != after[4]) U = 255 - deg_lvl(after[4]);
    }
    void tick(const DegTab& t) {
        if (type == 1) { if (--cnt) U = (U + step) & 255; else { U = target; next(t); } }
        else if (type == 2) { if (--pc == 0) { pc = period; if (--cnt == 0) next(t); else U = (U + dir) & 255; } }
    }
private:
    void move_to(int destination, int rate) {
        const int distance = std::abs(destination - U), direction = destination < U ? -1 : 1;
        const int r = deg_rate(rate);
        if (rate < 25) begin(EnvStage{1, distance / r + 1, direction * r, destination, 1, 0}, stage);
        else begin(EnvStage{2, distance + 1, 0, destination, r, direction}, stage);
    }
};

// MG (recordings/mgx: every value; tools/p8_mgx.py, analysis/mgx.json, mg_law2.json): one global triangle LFO,
// rate = MG_UNIT x N(freq), N = {1,2,3,4,6,8,11,14,17,21,25,30,36,43,52,62} (all 16 within 0.5 %); smoothed by
// a 1-pole low-pass at MG_LP; pitch modulation symmetric in CENTS (exponential): +-MG_DC(depth) cents at the
// triangle peak (before smoothing; predicts the whole rate sweep within 1.5 cents). Delay: on at once after
// MG_DELAY0 + MG_DELAY x steps; the first key restarts the delay and the triangle WAITS at phase 0 until the delay ends
// (POLY800_CALIB mg_v1, 07.12.2026: the first peak always comes a quarter period after the gate opens). Refit there on
// the cents curves around the onset (delay 4 / 8 / 15 x 2 notes): free-running triangle, 85.3 ms steps: rms 45.4 c;
// waiting triangle: 9.3 c; + 84.5 ms steps from 6 ms: 4.8 c. Holdout (delay 6 / 8 x 3 notes): 58.1 -> 4.4 c.
// MG_LP refit 13.05 -> 14.5 Hz on POLY800_CALIB mg_v1 (07.12.2026, pitch depth vs rate 0.37..23 Hz, 15 programs x 2 notes,
// with MG_UNIT below): unit / PARA depth -1 mean +2.26 -> -0.09 %, rms 3.14 -> 1.90 %; holdout +2.62 -> +0.00 %, rms 2.83 -> 1.05 %.
// MG_UNIT refit 0.36912 -> 0.37034 Hz (x1.0033) on POLY800_CALIB mg_v1 (07.12.2026, rate from cents-curve zero crossings,
// freq 3 / 8 / 9 / 12 / 15: unit / PARA 1.0032..1.0036, sd <= 0.005 Hz); holdout freq 10 (not in the fit): 1.0034.
constexpr double MG_UNIT = 0.37034, MG_LP = 14.5, MG_DELAY = 0.0845, MG_DELAY0 = 0.006;
constexpr int MG_N[16] = {1, 2, 3, 4, 6, 8, 11, 14, 17, 21, 25, 30, 36, 43, 52, 62};
constexpr double MG_DC[16] = {0.0, 12.5, 26.0, 38.3, 52.2, 63.9, 76.2, 86.9, 99.9, 110.0, 120.8, 130.7, 142.1, 152.4, 162.1, 171.6};
inline double mg_rate(int v) { return MG_UNIT * MG_N[std::clamp(v, 0, 15)]; }

// DEG3 -> VCF (recordings/fenv2/steady, analysis/deg3_amount.json, vcf_mod_law.json): one global DEG3 (same time
// table), its value maps LINEARLY to cutoff steps (levels S/31, no square law): offset = sign x K(int) x E3,
// K up (polarity 1) = 7.936 int +0.93, K down (polarity 0) = -7.986 int +3.36 (cutoff steps at E3 = 1). Trigger value
// 1 = multi (every note-on restarts DEG3), 0 = single (only when no key is held) (recordings/fenv2/trigger).
// MG -> VCF (recordings/fill/mgvcf, analysis/mg_vcf_swing.json): 7.5 cutoff steps per depth unit (engine band-energy
// swing matched to the unit at depths 1..4, freq 0 and 8), VCF path smoothed at ~20 Hz (freq 15 swings more than
// the pitch path's 13 Hz smoothing gives).
// MG -> VCF: a pure delay MG_VCF_DLY then a 1-pole low-pass MG_VCF_LP (the unit's sweeps lag the pitch path by ~7 ms).
// Fitted on POLY800_CALIB mg_v1 (07.12.2026, H1 / H3 level curves of 14 MG -> VCF programs x 2 notes, floor -55 dB re anchor,
// MG_UNIT below): 20 Hz / 0 ms 5.52 dB rms, 14 / 0 4.29, 25 Hz / 7 ms 2.69 dB (plateau 20..30 Hz / 6..7 ms); holdout
// 14 / 0 3.76 -> 2.34 dB. The deeper notches in PARA at depth 15 are below the measurement floor (unit H3 there is noise,
// ~ -75 dB re anchor), not a model error.
constexpr double MG_VCF_LP = 25.0, MG_VCF_DLY = 7.0e-3;
// master clock FM noise (POLY800_CALIB analysis/jitter_psd.py, sessions dco_v1 a+b, 1204 notes, 07.12.2026): every footage
// and note shows the same edge timing jitter, i.e. the shared master clock; fractional frequency noise S_y(f)
// ~1.3e-10 /Hz to ~10 Hz, then a ~2.4e-11 /Hz shelf to at least 100 Hz -> two first-order low-passed white FM (OU)
// processes, rms sqrt(S fc pi / 2): 4.5e-5 + 7.6e-5. Levels tuned on the residual between harmonics (dco_study). Part of the unit's drift (drift >= 1); drift 0 = a perfectly stable clock.
constexpr double JIT_S0 = 1.3e-10, JIT_FC = 10.0, JIT_S1 = 2.4e-11, JIT_FC1 = 150.0;
// refit 28.11 on fenv2 + vcf3 (analysis/vcf_ceff.json, docs/LOG.md): up rms 1.96 -> 1.14 steps, down 1.08 -> 0.90
constexpr double EG3_UP[2] = {7.9362, 0.9339}, EG3_DN[2] = {-7.9857, 3.3561}, MG_VCF_STEP = 7.5;
// DEG3 -> VCF control voltage smoothing (1-pole), fitted on POLY800_CALIB mg_v1 (07.12.2026, 16 DEG3 -> VCF programs x 2
// notes, H1 / H3 level curves 30..300 ms, PARA averaged over 6 tick phases): rms 1.81 -> 1.42 dB, median 1.58 -> 0.92 dB;
// holdout (4 programs x 3 notes) rms 1.60 -> 1.39 dB, median 0.61 -> 0.30 dB. (The unit's note-on thump dominates 0..30 ms
// and is not modelled, by decision.) Cutoff smoothing 1.5 / 4 ms, DEG3 latency -3 / -6 ms and down depth x1.15 did not help.
constexpr double DEG3_TAU = 5.0e-3;
// lower limit of the summed cutoff (knob + KBD + EG + MG), in cutoff steps of the fc law (recordings/vcf3 41..48: EG down
// int 14/15 at cutoff 60/90/99 all give the same spectrum, c_eff -18.5 = 43 Hz)
constexpr double VCF_CMIN = -18.5;
inline double eg3_k(int ei, int pol) { if (ei <= 0) return 0.0; return pol ? std::max(0.0, EG3_UP[0] * ei + EG3_UP[1]) : -std::max(0.0, -(EG3_DN[0] * ei + EG3_DN[1])); }

// NOISE source (recordings/fenv/noise*): white, before the VCF and the output path, amplitude LINEAR in the value
// (n / 15), gated LINEARLY by DEG3; NOISE_A calibrated so that n = 15 at cutoff 99 gives -21.5 dBFS rms.
constexpr double NOISE_A = 0.25678;

// CHORUS v3 (POLY800_CALIB chorus_v1, 07.12.2026; analysis/chorus_study.py, analysis/chorus_fit/): one 256-stage BBD with
// an NE570-type 2:1 / 1:2 compander. Measured directly on the unit: BBD delay 1.24..5.78 ms (clock line f = 128 / delay,
// N 256.0 +- 0.6) swept by a triangle at 0.5946 Hz (CH_RATE: that rate through the same estimator), wet R / L -0.8845
// (capture R corrected by the chorus-OFF R / L gain). Fitted (analysis/chorus_fit/model.py, the Python twin of this code,
// on wet / dry per harmonic band (chorus_v1: notes 36 / 60 / 84 x 5 levels, chords, pluck / swell wet curves;
// chorus_v2: single notes 40..56). Against the unit (analysis/chorus_fit/verify_para.py, median |d|): calibration v1
// 1.25 -> 0.44 dB (v2 chorus -> this), v2 0.26 dB; holdout v1 0.52 -> 0.22 dB (sd-normalised rms 13.5 -> 6.2), holdout
// v2 (notes 42 / 50 / 54) 0.36 dB. Clock leak 20..40 kHz within 0.5..2 dB, hiss within 0.5..3 dB of the unit.
//   compressor  u = x / sqrt(avg|x|, CH_TC)          -> BBD (cubic interpolation)
//   wet filter  2nd-order HP CH_HP / CH_HP_Q x 2nd-order LP CH_LP / CH_LP_Q x 1st-order LP CH_LP1
//   + clock leak (sine at the BBD clock, CH_LEAK at 22.5 kHz falling as f^-CH_LEAK_SLOPE, set on the unit line read
//     along the clock path: 20..40 kHz re dry H1 -35.0..-56.6 dB; drawn only below 0.47 host
//     rate) + BBD hiss (CH_NOISE96 = sd at 96 kHz, through CH_LP1 only: near-sine program between harmonics), leak
//     in R at the wet ratio
//   expander    gain = max(avg|HP1(CH_DET_HP) w|, CH_TE) - CH_THETA, 0)  (detector after the BBD filters: the note
//               dependence; offset: the low-level mistracking; leak and hiss follow the signal at 0.5 dB / dB)
//   outputs     L = dry + CH_WET wet, R = dry + CH_R CH_WET wet; plus an ungated wet-path floor CH_IDLE96.
constexpr double CH_DLY = 3.51e-3, CH_DEPTH = 2.27e-3, CH_RATE = 0.5933, CH_WET = 0.814567, CH_R = -0.884485;
constexpr double CH_HP = 1.01663, CH_HP_Q = 1.73762, CH_LP = 4241.88, CH_LP_Q = 0.634404, CH_LP1 = 11621.6, CH_DET_HP = 15.5292;
constexpr double CH_THETA = 0.00602222, CH_TC = 0.00879568, CH_TE = 0.0117503;
constexpr double CH_LEAK = 0.00841, CH_LEAK_F0 = 22500.0, CH_LEAK_SLOPE = 3.6, CH_NOISE96 = 0.00126, CH_IDLE96 = 7.37329e-05;
constexpr double CH_STAGES = 256.0;

inline double vcf_fc(double c) {                 // Hz, cutoff value (KBD offset included, may leave 0..99)
    double x = c / 99.0, l = VCF_L[0] + x * (VCF_L[1] + x * (VCF_L[2] + x * VCF_L[3])), fe = std::exp2(l), fm = std::exp(VCF_L[4]);
    return VCF_FC_SCALE * fe / std::pow(1 + std::pow(fe / fm, VCF_L[5]), 1 / VCF_L[5]);
}
inline double vcf_k(double res) { double w = VCF_K[2]; return VCF_K[0] * w * std::log1p(std::exp((res - VCF_K[1]) / w)); }

struct Prog {
    int dbl = 0, interval = 0, detune = 0, cutoff = 99, res = 0, kbd = 0;
    int deg[3][6] = {{0, 31, 31, 31, 31, 0}, {0, 31, 31, 31, 31, 0}, {0, 31, 31, 31, 31, 0}};   // A D B Sl S R
    int mgFreq = 0, mgDelay = 0, mgDco = 0, mgVcf = 0, egInt = 0, egPol = 0, egTrig = 1, noiseLv = 0, chorus = 0;
    int oct[2] = {1, 1}, wave[2] = {0, 0}, level[2] = {31, 31};
    int feet[2][4] = {{0, 1, 0, 0}, {0, 1, 0, 0}};   // 16' 8' 4' 2'
};

struct Voice {
    int idx = 0, key = -1; bool on = false; uint64_t age = 0;
    double ph[2] = {0, 0};          // 16' phase in cycles, [0, 1)
    double gTone = 0, gPed = 0;     // tone gate and pedestal gate
    DegCh eg[2]; double onT = -1, offT = -1; bool held = false, gate = false;   // DEG1/DEG2 channels, pending CPU key events, key held (CPU)
    int ckey = -1; uint64_t cver = 0; double f16[2] = {0, 0}, r[2][4] = {}, g[2][4] = {};
    double pm[2] = {1, 1}, lastMod[2] = {-1, -1}, pan = 0, ug = 1, det = 0, gl = 0, gm = 1;   // + portamento offset (c) and its factor   // pitch factor (spread / drift / unison detune), unison pan, gain, detune (c)
};

// Performance voice settings (not part of the Poly-800 program; extensions beyond the original unless default):
// mode 0 POLY (original allocation), 1 MONO, 2 UNISON (note stack, last-note priority, legato without retrigger);
// type 0 PARA (original: one VCF + one DEG3 after the voice sum, 8 voices WHOLE / 4 DOUBLE), 1 POLY (8 voices also in
// DOUBLE, every voice its own VCF / DEG3 / KBD / noise); spread 0..10: static per-voice / per-DCO tuning offsets
// (1.5 c rms per step; 0 = the unit: all voices share one master clock, recordings/drift); drift 0..10: 1 = measured common drift
// (recordings/drift/drift1: ~0.14 c p-p over 90 s), > 1 adds per-DCO drift 0.8 c rms per step, tau 8 s (not in the unit);
// unison: voices 2..8, detune 0..10 (symmetric fan, 4 c per step at the outer voices), width 0..10 (stereo spread).
// porta 0..10: portamento (extension), exponential glide from the voice's previous key, time constant 8 ms x 1.65^(v-1)
// (1: 8 ms, 5: 59 ms, 10: 0.73 s); 0 = off (the unit has none).
// mgsync (extension): MG rate locked to the host tempo; FREQ 0..15 selects a division (MG_SYNC_BEATS), phase follows the
// host clock (setMgPhase), no restart on the first key.
// MG waves (extension; wave 0 = the unit's triangle): 0 TRI, 1 SQU, 2 SAW (falling ramp), 3 SINE, 4 S/H (random step per
// cycle). Every wave goes through the unit's measured MG smoothing (13 Hz pitch path, 20 Hz VCF path), so steps and corners
// are rounded like the original's. MG2 = the unit's MG (program parameters 81..84) + wave / sync; MG1 = a second MG with the
// same rate / delay / depth laws plus an amplitude (tremolo) depth 0..15 (up to 90 % dip), not part of the unit.
// type POLY + mode POLY (extension): one shared MG phase (free running like a one-LFO poly; restarted only when no
// voice sounds), but every voice has its own MG delay, started by its note-on, on pitch, VCF and amplitude, so an added
// note fades in its modulation without disturbing the held ones. PARA / MONO / UNISON keep the unit's one global MG.
// Delay end: the unit's MG (PARA etc.) switches on at once (measured); MG1 and the per-voice delays fade in over half
// the delay time instead (no step in pitch / amplitude).
struct VoiceCfg { int mode = 0, type = 0, spread = 0, drift = 0, unin = 8, udet = 3, uwid = 5, porta = 0, mgsync = 0, mg2wave = 0,
                  mg1sync = 0, mg1wave = 0, mg1freq = 6, mg1delay = 0, mg1dco1 = 0, mg1dco2 = 0, mg1vcf = 0, mg1amp = 0; };   // MG1 pitch depth per DCO
constexpr double MG_SYNC_BEATS[16] = {16, 8, 4, 2, 4.0 / 3, 1.5, 1, 2.0 / 3, 0.75, 0.5, 1.0 / 3, 0.375, 0.25, 1.0 / 6, 0.125, 1.0 / 12};
inline double spread_pat(int k) { double x = k * 0.6180339887498949 + 0.3141592653589793; x -= std::floor(x); return std::sqrt(3.0) * (2 * x - 1); }   // rms 1

class Dco {
public:
    double a4 = 440.0, bendDepth = 1.0, driftCentsPerMin = 0.0; bool noise = false;   // device background noise model (off by default)

    explicit Dco(double hostRate = 96000.0, uint32_t seed = 1) : rng(seed ? seed : 1) {
        for (int L = 0; L < 32; L++) lvTab[L] = level_gain(L);
        for (int i = 0; i < 8; i++) { voices[i].idx = i; voices[i].ph[0] = voices[i].ph[1] = urand(); }
        stack.reserve(128);  // folded MIDI keys are unique and fit without growing on the audio thread
        for (int e = 0; e < 3; ++e) degTab[e] = deg_tab(p.deg[e]);
        setSampleRate(hostRate);
        for (int c = 0; c < 2; c++) lvCur[c] = lvTab[std::clamp(p.level[c], 0, 31)];
    }
    void setSampleRate(double hostRate) {
        if (!std::isfinite(hostRate) || hostRate < 8000.0 || hostRate > 768000.0) hostRate = 48000.0;   // same range as FX
        fs = 2 * hostRate;
        mgPitchAlpha = 1 - std::exp(-2 * PI * MG_LP / fs);
        mgVcfAlpha = 1 - std::exp(-2 * PI * MG_VCF_LP / fs);
        jitA = std::exp(-2 * PI * JIT_FC * 16 / fs); jitB = std::sqrt(JIT_S0 * JIT_FC * PI / 2) * std::sqrt(1 - jitA * jitA);
        jitA1 = std::exp(-2 * PI * JIT_FC1 * 16 / fs); jitB1 = std::sqrt(JIT_S1 * JIT_FC1 * PI / 2) * std::sqrt(1 - jitA1 * jitA1);
        chMixAlpha = 1 - std::exp(-1 / (0.005 * hostRate));
        chAc = 1 - std::exp(-1 / (CH_TC * hostRate)); chAe = 1 - std::exp(-1 / (CH_TE * hostRate));
        chNoise = CH_NOISE96 * std::sqrt(hostRate / 96000.0); chIdle = CH_IDLE96 * std::sqrt(hostRate / 96000.0);
        chIdleRel = 1.0 - std::exp(-1.0 / (0.2 * hostRate));
        if constexpr (MULTI_TAU > 0) blep.makeSlow(MULTI_TAU * fs);
        const double w = 2 * PI;
        double b0[3] = {1, 0, 0}, a0[3] = {1, w * P_HP2F / P_HP2Q, w * w * P_HP2F * P_HP2F};
        double b1[3] = {0, 1, 0}, a1[3] = {0, 1, w * P_HP1F};
        double b2[3] = {0, 0, w * w * P_RLPF * P_RLPF}, a2[3] = {1, w * P_RLPF / P_RLPQ, w * w * P_RLPF * P_RLPF};
        const double rlpPrewarp = P_RLPF <= 0.45 * fs ? P_RLPF : 0.35 * fs;
        for (auto& C : chains) { C.sec[0].set(b0, a0, fs, P_HP2F); C.sec[1].set(b1, a1, fs, P_HP1F); C.rlp.set(b2, a2, fs, rlpPrewarp); }
        aCut = 1 - std::exp(-1.0 / (0.004 * fs));          // cutoff smoothing (no zipper), 4 ms
        for (int l = 0; l < 8; l++) { double fc = FOOT_HP[l / 4][l % 4]; if (fc > 0) { double bh[3] = {0, 1, 0}, ah[3] = {0, 1, w * fc}; for (auto& C : chains) C.footHp[l].set(bh, ah, fs, std::max(fc, 1.0)); } }
        aOff = std::exp(-1.0 / (OFF_TAU * fs)); aDeg = 1 - std::exp(-1.0 / (DEG_TAU * fs)); aE3v = DEG3_TAU > 0 ? 1 - std::exp(-1.0 / (DEG3_TAU * fs)) : 1.0;
        aBend = 1 - std::exp(-1.0 / (BEND_TAU * fs)); aLvl = 1 - std::exp(-1.0 / (0.005 * fs));
        noiseRms = std::sqrt(NOISE_DENS * fs / 2);
        // halfband decimator 2:1 (Kaiser beta 10, 99 taps), coefficients by formula
        const int T = 99, c = (T - 1) / 2; dec.assign(T, 0); const double beta = 10.0, i0b = bessel_i0(beta);
        for (int k = 0; k < T; k++) {
            double t = k - c, x = t / c, wv = bessel_i0(beta * std::sqrt(std::max(0.0, 1 - x * x))) / i0b;
            // Halfband: every even offset other than the centre is exactly zero (sin(PI*t/2) only rounds to ~1e-17).
            dec[k] = k == c ? 0.5 * wv : ((k - c) & 1) == 0 ? 0.0 : std::sin(PI * t / 2) / (PI * t) * wv;
        }
        double s = 0; for (double v : dec) s += v; for (double& v : dec) v /= s;
        decTaps.clear(); for (int k = 0; k < T; k++) if (dec[k] != 0) decTaps.push_back(k);
        hist.assign(T, 0.0); histR.assign(T, 0.0);
        chBuf.resize((size_t)std::ceil((CH_DLY + CH_DEPTH) * hostRate) + 8);
        const double wh = w * CH_HP, wl = w * CH_LP;
        const double bh[3] = {1, 0, 0}, ah[3] = {1, wh / CH_HP_Q, wh * wh};
        const double bl[3] = {0, 0, wl * wl}, al[3] = {1, wl / CH_LP_Q, wl * wl};
        const double b1l[3] = {0, 0, w * CH_LP1}, a1l[3] = {0, 1, w * CH_LP1};
        const double bd[3] = {0, 1, 0}, ad[3] = {0, 1, w * CH_DET_HP};
        chHp.set(bh, ah, hostRate, CH_HP);
        chLp1.set(bl, al, hostRate, CH_LP);
        chLp2.set(b1l, a1l, hostRate, CH_LP1);
        chDetHp.set(bd, ad, hostRate, CH_DET_HP);
        chLpN.set(b1l, a1l, hostRate, CH_LP1);
        clear_signal_state();
    }
    void setPhase0(double ph) { for (auto& v : voices) v.ph[0] = v.ph[1] = ph - std::floor(ph); }
    // a program change restarts the voice rotation at voice 0 (measured: 16 WHOLE programs, reset model 0.001-0.07 dB vs
    // 0.34-0.85 dB without reset); key ownership is cleared too (assumed). setProg(.., false, false) only edits values.
    void setProg(const Prog& np, bool snap = false, bool programChange = true) {
        const bool voiceCountChanged = np.dbl != p.dbl;
        if (voiceCountChanged) allOff();
        bool recache = voiceCountChanged || np.interval != p.interval || np.detune != p.detune;
        for (int c = 0; c < 2; ++c)
            recache |= np.oct[c] != p.oct[c] || np.wave[c] != p.wave[c] ||
                       !std::equal(np.feet[c], np.feet[c] + 4, p.feet[c]);
        for (int e = 0; e < 3; ++e) {
            if (programChange) {
                degTab[e] = deg_tab(np.deg[e]);
            } else if (!std::equal(np.deg[e], np.deg[e] + 6, p.deg[e])) {
                const auto tab = deg_tab(np.deg[e]);
                if (e == 2) {
                    for (auto& chain : chains) chain.e3ch.edit(p.deg[e], np.deg[e], tab);
                } else if (e == 0 || p.dbl) {
                    for (auto& voice : voices) voice.eg[e].edit(p.deg[e], np.deg[e], tab);
                }
                degTab[e] = tab;
            }
        }
        if (np.res != p.res || programChange) resonanceTarget = vcf_k(np.res);
        p = np;
        if (recache) ++ver;
        if (voiceCountChanged || programChange) {
            nv = vc.type ? 8 : (p.dbl ? 4 : 8);
            layout();
            silenceExtraVoices();
            if (voiceCountChanged) for (auto& v : voices) v.eg[1] = DegCh{};
        }
        if (programChange) {
            rr = 0;
            stack.clear();
            for (auto& v : voices) { v.on = false; v.key = -1; v.gTone = v.gPed = 0; v.eg[0] = v.eg[1] = DegCh(); v.onT = v.offT = -1; v.held = v.gate = false; }
            for (auto& C : chains) { C.e3ch = DegCh{}; C.e3 = C.e3v = 0; C.e3onT = C.e3offT = -1; }
        }
        if (rr >= nv) rr = 0;
        if (snap) { for (int c = 0; c < 2; c++) lvCur[c] = lvTab[std::clamp(p.level[c], 0, 31)]; for (int j = 0; j < 8; j++) { chains[j].cutCur = cutTarget(j); chains[j].kCur = resonanceTarget; } }
    }
    const Prog& prog() const { return p; }
    void setRotation(int v) { rr = ((v % nv) + nv) % nv; }   // tests: next free voice
    void setBend(int msb) { bendTarget = bend_cents(msb, bendDepth); }
    // MIDI CC1 (joystick Y+, MG -> DCO): depth index cc >> 3 on the MG_DC table (recordings/final 61/62, MG freq 8:
    // CC 32/64/96/127 -> +-41/79/112/135 cents = MG_DC[4/8/12/15] after the 13 Hz smoothing, both notes within 2 c).
    // Combination with the program's MG->DCO depth not measured (taken as the larger index).
    void setMod(int cc) { joyDco = std::clamp(cc, 0, 127) >> 3; }
    void setTempo(double bpm) { if (std::isfinite(bpm) && bpm >= 20.0 && bpm <= 400.0) tempo = bpm; }
    void setClockBeats(double beats) {   // host clock position (beats since Start): synced MGs follow it
        if (vc.mgsync) {
            double ph = beats / MG_SYNC_BEATS[std::clamp(p.mgFreq, 0, 15)];
            ph -= std::floor(ph);
            if (vc.mg2wave == 4 && mg2.ph - ph > 0.5) mg2.sh = 2 * urand() - 1;
            mg2.ph = ph;
        }
        if (vc.mg1sync) {
            double ph = beats / MG_SYNC_BEATS[std::clamp(vc.mg1freq, 0, 15)];
            ph -= std::floor(ph);
            if (vc.mg1wave == 4 && mg1.ph - ph > 0.5) mg1.sh = 2 * urand() - 1;
            mg1.ph = ph;
        }
    }
    void allOff() {
        stack.clear();
        for (auto& v : voices) if (v.on) {
            v.on = false;
            v.offT = std::max(DEG_LOFF, v.onT + DEG_TICK);
        }
        for (int j = 0; j < nChains; ++j) chainOff(j);
    }
    void allSoundOff() {
        stack.clear();
        rr = 0;
        for (auto& v : voices) {
            v.on = v.held = v.gate = false;
            v.onT = v.offT = -1;
            v.key = -1;
            v.gTone = v.gPed = 0;
            v.gl = 0; v.gm = 1;
            v.eg[0] = v.eg[1] = DegCh{};
        }
        for (auto& C : chains) {
            C.e3ch = DegCh{};
            C.e3 = C.e3v = 0;
            C.e3onT = C.e3offT = -1;
        }
        clear_signal_state();
    }
    void reset() {
        bendTarget = bendCur = 0;
        joyDco = 0;
        setProg(p, true);
        for (auto& C : chains) {
            C.e3ch = DegCh{};
            C.e3 = C.e3v = 0;
            C.e3onT = C.e3offT = -1;
        }
        clear_signal_state();
    }
    bool isKeyActive(int key) const {
        const int folded = fold_key(key);
        if (vc.mode != 0 && std::find(stack.begin(), stack.end(), folded) != stack.end())
            return true;
        for (int i = 0; i < nv; ++i) {
            const Voice& v = voices[i];
            if (v.key == folded && (v.on || v.gate || v.gTone > 1e-9 || v.gPed > 1e-9))
                return true;
        }
        return false;
    }
    void clear_signal_state() {
        for (int j = 0; j < (int)chains.size(); ++j) clear_chain_signal(j);
        for (auto* filter : {&chHp, &chLp1, &chLp2, &chDetHp, &chLpN}) filter->z1 = filter->z2 = 0;
        std::fill(hist.begin(), hist.end(), 0.0);
        std::fill(histR.begin(), histR.end(), 0.0);
        std::fill(chBuf.begin(), chBuf.end(), 0.0);
        hpos = apos = chPos = 0;
        lastL = lastR = chC = chE = chClk = chIdleG = chLeakAmp = 0; chGHave = false;
        outL = outR = 0;
        chActive = false;
        auto sanitizeMg = [](Mg& m) {
            if (!std::isfinite(m.ph) || m.ph < 0 || m.ph >= 1) m.ph = 0;
            if (!std::isfinite(m.lp)) m.lp = 0;
            if (!std::isfinite(m.lpV)) m.lpV = 0;
            if (!std::isfinite(m.wait)) m.wait = 0;
            if (!std::isfinite(m.sh)) m.sh = 0;
            if (!std::isfinite(m.g)) m.g = 1;
            if (!std::isfinite(m.ft)) m.ft = 0;
        };
        sanitizeMg(mg1);
        sanitizeMg(mg2);
        for (auto& m : vmg1) sanitizeMg(m);
        for (auto& m : vmg2) sanitizeMg(m);
        if (!std::isfinite(chPh) || chPh < 0 || chPh >= 1) chPh = 0;
        if (!std::isfinite(chMix)) chMix = 0;
        if (!std::isfinite(bendCur)) bendCur = 0;
        if (!std::isfinite(driftCom)) driftCom = 0;
        for (double& d : driftV) if (!std::isfinite(d)) d = 0;
        for (int c = 0; c < 2; ++c) if (!std::isfinite(lvCur[c])) lvCur[c] = lvTab[std::clamp(p.level[c], 0, 31)];
        if (!std::isfinite(clk) || !std::isfinite(clkBase) || !std::isfinite(clkCents)) {
            clkCents = 0;
            clk = clkBase = 1.0;
        }
        for (auto& v : voices) {
            for (int c = 0; c < 2; ++c) {
                if (!std::isfinite(v.ph[c]) || v.ph[c] < 0 || v.ph[c] >= 1) v.ph[c] = 0;
                if (!std::isfinite(v.pm[c])) v.pm[c] = 1.0;
                v.lastMod[c] = -1.0;
            }
            if (!std::isfinite(v.gl) || !std::isfinite(v.gm)) { v.gl = 0; v.gm = 1; }
            if (!std::isfinite(v.gTone)) v.gTone = 0;
            if (!std::isfinite(v.gPed)) v.gPed = 0;
        }
    }
    void set_filter_controls(int cutoff, int resonance, bool chorus) {
        p.cutoff = cutoff;
        if (p.res != resonance) {
            p.res = resonance;
            resonanceTarget = vcf_k(resonance);
        }
        p.chorus = chorus;
    }
    static constexpr int latencyHostSamples() { return (Blep::Z + 49) / 2; }   // BLEP delay + decimator group delay

    void setVoiceCfg(const VoiceCfg& c) {
        const bool re = c.mode != vc.mode || c.type != vc.type || c.unin != vc.unin;
        const bool split = !re && !c.type && c.mode == 2 && vc.uwid <= 0 && c.uwid > 0;
        const bool relayout = re || c.udet != vc.udet || c.uwid != vc.uwid;
        if (vc.porta && !c.porta)
            for (auto& v : voices) { v.gl = 0; v.gm = 1; }
        vc = c;
        const int chainsBefore = nChains;
        if (relayout) { nv = vc.type ? 8 : (p.dbl ? 4 : 8); layout(); silenceExtraVoices(); }
        // Chains that were not rendered in the previous layout (PARA -> POLY) still hold the signal and DEG3 state
        // they had when they were last active; start them clean instead of releasing that old level.
        for (int j = chainsBefore; j < nChains; ++j) {
            if (split && j == 1) continue;   // the unison split seeds chain 1 from chain 0 below
            Chain& opened = chains[j];
            opened.e3ch = DegCh{}; opened.e3 = 0; opened.e3v = 0; opened.e3onT = -1; opened.e3offT = -1;
            clear_chain_signal(j);
        }
        if (split) {
            const auto& shared = chains[0];
            auto& right = chains[1];
            const bool hasVoice = uniN() > 1;
            right.lastKey = shared.lastKey;
            right.e3ch = hasVoice ? shared.e3ch : DegCh{};
            right.e3 = hasVoice ? shared.e3 : 0;
            right.e3v = hasVoice ? shared.e3v : 0;
            right.e3onT = hasVoice ? shared.e3onT : -1;
            right.e3offT = hasVoice ? shared.e3offT : -1;
            clear_chain_signal(1);
            if (hasVoice) {
                right.cutCur = shared.cutCur;
                right.kCur = shared.kCur;
            }
        }
        if (re) { rr = 0; stack.clear(); for (auto& v : voices) if (v.on) { v.on = false; v.offT = std::max(DEG_LOFF, v.onT + DEG_TICK); }
                  for (int j = 0; j < 8; j++) chainOff(j); }
    }
    const VoiceCfg& voiceCfg() const { return vc; }

    // voice allocation (measured): a key that still owns a voice reuses it; free voices in turn; else the oldest
    void noteOn(int key) {
        key = fold_key(key);
        if (vc.mode != 0) { stackOn(key); return; }
        { bool held = false; for (int i = 0; i < nv; i++) held |= voices[i].on; if (!held) { mgKey(); } }   // first key: MGs restart (phase 0, rising) and their delays
        Voice* pick = nullptr;
        for (int i = 0; i < nv && !pick; i++) if (voices[i].key == key) pick = &voices[i];
        bool reuse = pick != nullptr;
        if (!pick) {
            int best = 1 << 30;
            for (int i = 0; i < nv; i++) { Voice& v = voices[i]; if (!v.on) { int d = ((v.idx - rr) % nv + nv) % nv; if (d < best) { best = d; pick = &v; } } }
            if (pick) rr = (pick->idx + 1) % nv;
            else { pick = &voices[0]; for (int i = 1; i < nv; i++) if (voices[i].age < pick->age) pick = &voices[i]; }
        }
        const int ci = chainOf(pick->idx);
        if (mgPerVoice()) vmgKey(pick->idx);
        { bool held = false; for (int i = 0; i < nv; i++) if (chainOf(i) == ci) held |= voices[i].on;      // DEG3 of this chain
          if (!held || p.egTrig) { chains[ci].e3onT = DEG_LON; chains[ci].e3offT = -1; } }
        if (reuse) { pick->on = true; pick->age = ++clock; chains[ci].lastKey = key; pick->onT = DEG_LON; pick->offT = -1; return; }
        if (pick->key != key && p.dbl) { pick->ph[1] = pick->ph[0] + urand(); pick->ph[1] -= std::floor(pick->ph[1]); }   // D1/D2 phase: uniform per new key (DCO1 / DCO2 phase note)
        glideTo(*pick, key);
        pick->key = key; pick->on = true; pick->age = ++clock; chains[ci].lastKey = key; pick->onT = DEG_LON; pick->offT = -1;
    }
    void noteOff(int key) {
        key = fold_key(key);
        if (vc.mode != 0) { stackOff(key); return; }
        for (int i = 0; i < nv; i++) if (voices[i].key == key && voices[i].on) { Voice& v = voices[i]; v.on = false; v.offT = std::max(DEG_LOFF, v.onT + DEG_TICK); }
        for (int j = 0; j < nChains; j++) { bool held = false; for (int i = 0; i < nv; i++) if (chainOf(i) == j) held |= voices[i].on; if (!held) chainOff(j); }
    }

    void choke(int key) {
        key = fold_key(key);
        if (vc.mode != 0) stackOff(key);
        for (auto& voice : voices) if (voice.key == key) {
            voice.on = voice.held = voice.gate = false;
            voice.onT = voice.offT = -1;
            voice.key = -1;
            voice.gTone = voice.gPed = 0;
            voice.eg[0] = voice.eg[1] = DegCh{};
        }
        for (int j = 0; j < nChains; ++j) {
            bool held = false;
            for (int i = 0; i < nv; ++i) held |= chainOf(i) == j && voices[i].on;
            if (held) continue;
            auto& C = chains[j];
            C.e3ch = DegCh{};
            C.e3 = C.e3v = 0;
            C.e3onT = C.e3offT = -1;
        }
    }

    // host-rate mono output (dBFS scale of the measurements)
    void render(float* out, int n) { for (int i = 0; i < n; i++) out[i] = (float)tick(); }
    double tick() {
        internalSample(); push(outL, outR); internalSample(); push(outL, outR);
        double y = decimate(hist), yr = stereo ? decimate(histR) : y; lastR = yr;
        chMix += chMixAlpha * (p.chorus - chMix);
        if (chMix > 1e-6) { chActive = true; chorusTick(y, yr); }
        else {
            chMix = 0;
            if (chActive) {
                chActive = false;
                std::fill(chBuf.begin(), chBuf.end(), 0.0);
                chPos = 0; chC = chE = chClk = chIdleG = chLeakAmp = 0; chGHave = false;
                for (auto* filter : {&chHp, &chLp1, &chLp2, &chDetHp, &chLpN}) filter->z1 = filter->z2 = 0;
            }
        }
        return lastL = y; }
    // stereo: L = dry + wet, R = dry - 0.9 wet (call after tick(); without chorus L = R = tick())
    double right() const { return lastR; }

private:
    static constexpr int ACC = 64;                // BLEP accumulator (power of two, >= 2 Z + 1)
    static constexpr unsigned DIP_CAP = 256, DIP_MASK = DIP_CAP - 1;
    struct Dip { double amp = 0, t = 0; int grp = 0; double cut = 1.0, ts = 1.0; };
    Prog p; int nv = 8, rr = 0; uint64_t clock = 0, ver = 1, nInt = 0;
    std::array<Voice, 8> voices;
    double fs = 192000, aOff = 0, aDeg = 0, aE3v = 1, aBend = 0, aLvl = 0, noiseRms = 0;
    double bendTarget = 0, bendCur = 0, clkCents = 1e9, clk = 1, clkBase = 1, a4Cached = -1;
    struct Mg { double ph = 0, lp = 0, lpV = 0, wait = 0, sh = 0, g = 1, ft = 0; };   // g: depth gate (delay / fade-in), ft: fade time (s)
    Mg mg1, mg2; double tempo = 120, ampMod = 1, mg1Pm[2] = {1, 1}; int joyDco = 0;   // MG1 (extension), MG2 (the unit's MG), joystick (CC1) depth index
    std::array<Mg, 8> vmg1, vmg2; double vClk[8] = {1, 1, 1, 1, 1, 1, 1, 1}, vPm[8][2] = {}, vAmp[8] = {1, 1, 1, 1, 1, 1, 1, 1};   // per-voice MG delays (POLY type, POLY mode)
    bool mgPerVoice() const { return vc.type == 1 && vc.mode == 0; }
    // soft (MG1 / per-voice delays while still sounding): a restarted delay ramps the depth down in 5 ms instead of cutting it
    static void delayKey(Mg& m, int steps, bool soft) { m.wait = steps > 0 ? MG_DELAY0 + MG_DELAY * steps : 0.0; if (!soft || steps == 0) m.g = steps > 0 ? 0.0 : 1.0; m.ft = 0.5 * m.wait; }
    void gateStep(Mg& m, bool fade) {   // one internal sample of the delay / fade-in
        if (m.wait > 0) { m.wait -= 1 / fs; m.g = fade ? std::max(0.0, m.g - 1 / (0.005 * fs)) : 0.0; } else if (m.g < 1) m.g = (fade && m.ft > 0) ? std::min(1.0, m.g + 1 / (m.ft * fs)) : 1.0; }
    void vmgKey(int i) { const bool s = voices[i].gate; delayKey(vmg2[i], p.mgDelay, s); delayKey(vmg1[i], vc.mg1delay, s); }
    void mgKey() {
        bool sounding = false; for (int i = 0; i < nv; i++) sounding |= voices[i].gate;
        if (!sounding || !mgPerVoice()) { if (!vc.mgsync) mg2.ph = 0; if (!vc.mg1sync) mg1.ph = 0; }   // per-voice: no phase jump under release tails
        delayKey(mg2, p.mgDelay, false); delayKey(mg1, vc.mg1delay, sounding); }
    double mgStep(Mg& m, int freq, int sync, int wave) {   // advance one internal sample, return the raw wave in [-1, 1]
        const double ph0 = m.ph;
        m.ph += (sync ? tempo / 60.0 / MG_SYNC_BEATS[std::clamp(freq, 0, 15)] : mg_rate(freq)) / fs; m.ph -= std::floor(m.ph);
        if (wave == 4 && m.ph < ph0) m.sh = 2 * urand() - 1;    // new random value each cycle (S/H)
        return mgWave(m, wave);
    }
    static double mgWave(const Mg& m, int wave) {   // the wave at the MG's current phase, in [-1, 1]
        const double ph = m.ph;
        switch (wave) {
            case 1: return ph < 0.5 ? 1.0 : -1.0;
            case 2: return 1 - 2 * ph;
            case 3: return std::sin(2 * PI * ph);
            case 4: return m.sh;
            default: return ph < 0.25 ? 4 * ph : ph < 0.75 ? 2 - 4 * ph : 4 * ph - 4;
        }
    }
    DegTab degTab[3]; double degPh = 0;   // DEG tables, envelope tick phase (s)
    double lvTab[32]; double lvCur[2] = {1, 1};
    double aCut = 0.001, resonanceTarget = 0, mgPitchAlpha = 0, mgVcfAlpha = 0;
    VoiceCfg vc; int nChains = 1; bool stereo = false; std::vector<int> stack; double outL = 0, outR = 0;
    double driftCom = 0, driftV[16] = {}, jitY = 0, jitA = 0, jitB = 0, jitY1 = 0, jitA1 = 0, jitB1 = 0;
    Blep blep;
    std::vector<double> dec, hist, histR; std::vector<int> decTaps; int hpos = 0, apos = 0;
    uint64_t rng;

    double urand() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (rng >> 11) * (1.0 / 9007199254740992.0); }
    double gauss() { double u1 = std::max(urand(), 1e-300), u2 = urand(); return std::sqrt(-2 * std::log(u1)) * std::cos(2 * PI * u2); }

    double chanFreq16(int key, int c) const {
        int k = key + (c == 1 ? p.interval : 0);
        double f8 = note_freq_8ft(k, a4);
        if (c == 1) f8 *= detune_factor(p.detune);
        f8 *= std::pow(2.0, p.oct[c] - 1);
        return f8 / 2;
    }
    void cache(Voice& v) {
        const double top = a4 * std::pow(2.0, (108 - 69) / 12.0);
        for (int c = 0; c < 2; c++) {
            v.f16[c] = chanFreq16(v.key, c); bool saw = p.wave[c] == 1;
            int grp = p.dbl ? c : (v.idx < 4 ? 0 : 1), ch = v.idx % 4;   // MSM5232 group / channel of this voice part
            int nOn = p.feet[c][0] + p.feet[c][1] + p.feet[c][2] + p.feet[c][3];
            for (int f = 0; f < 4; f++) {
                double r = FEET_R[f]; while (v.f16[c] * r > top * 1.0005) r /= 2;
                v.r[c][f] = r;
                double gdb = (saw ? GAIN_SAW[grp][f] : GAIN_SQ[grp][f]) + CH_DEV[grp][ch][f] + (saw ? BUS_SAW[f][nOn] : BUS_SQ[f][nOn]);
                v.g[c][f] = p.feet[c][f] ? 2 * std::pow(10.0, gdb / 20.0) : 0.0;   // unipolar swing
            }
        }
        if (v.ckey != v.key) v.lastMod[0] = v.lastMod[1] = -1.0;
        v.ckey = v.key; v.cver = ver;
    }
    struct Edge { double s, te; int grp, f; };
    struct Chain {   // signal path after the DCOs: footage lines, fixed path, dips, VCF, DEG3 (PARA: one; POLY: one per voice)
        double accF[8][64] = {};                   // per-footage-line BLEP accumulators [wave * 4 + footage]
        Biquad footHp[8], sec[2], rlp;
        Dip dips[DIP_CAP]; unsigned dipHead = 0, dipTail = 0, dipCount = 0;
        double gQ[2] = {0, 0}, gStep[2] = {0, 0}, gStepMax[2] = {0, 0}, gStepT[2] = {0, 0}, gStepF[2] = {0, 0}; int gUp[2] = {0, 0}, gDown[2] = {0, 0}, gStepCh[2] = {0, 0}, gStepW[2] = {0, 0};
        Edge ed[256]; int nEd = 0; double naive = 0, naiveF[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        double vs[4] = {0, 0, 0, 0}, cutCur = 99, kCur = 0;
        double filterCut = -1, filterK = -1, filterG = 0, filterFeedback = 0, filterGain = 1;
        int lastKey = 60;
        DegCh e3ch; double e3 = 0, e3v = 0, e3onT = -1, e3offT = -1;
        double pan = 0, gl = 1, gr = 1;
    };
    void silenceExtraVoices() {
        for (int i = nv; i < 8; ++i) {
            voices[i].on = voices[i].held = voices[i].gate = false;
            voices[i].onT = voices[i].offT = -1;
            voices[i].key = -1;
            voices[i].gTone = voices[i].gPed = 0;
            voices[i].eg[0] = voices[i].eg[1] = DegCh{};
        }
    }
    std::array<Chain, 8> chains;
    void clear_chain_signal(int j) {
        auto& C = chains[j];
        for (auto& line : C.accF) std::fill(std::begin(line), std::end(line), 0.0);
        std::fill(std::begin(C.naiveF), std::end(C.naiveF), 0.0);
        C.naive = 0;
        C.nEd = 0;
        for (auto& filter : C.footHp) filter.z1 = filter.z2 = 0;
        for (auto& filter : C.sec) filter.z1 = filter.z2 = 0;
        C.rlp.z1 = C.rlp.z2 = 0;
        std::fill(std::begin(C.vs), std::end(C.vs), 0.0);
        for (auto& dip : C.dips) dip = Dip{};
        C.dipHead = C.dipTail = C.dipCount = 0;
        const double cut = cutTarget(j);
        C.cutCur = std::isfinite(cut) ? cut : p.cutoff;
        C.filterCut = C.filterK = -1;
        C.kCur = std::isfinite(resonanceTarget) ? resonanceTarget : 0.0;
    }
    void addStep(Chain& C, double amp, double te, int f) {   // band-limited step at internal time te (samples, (-1, 0]) on footage line f
        for (int k = -Blep::Z + 1; k <= Blep::Z; k++) C.accF[f][(apos + Blep::Z + k) & (ACC - 1)] += amp * blep.at(k - te);
    }
    void addStepSlow(Chain& C, double amp, double te, int f) {
        for (int k = -Blep::Z + 1; k <= Blep::Z; k++) C.accF[f][(apos + Blep::Z + k) & (ACC - 1)] += amp * blep.atSlow(k - te);
    }
    // ---- voice layout: chains, pans, unison detune / gain, mono / unison note stack
    int chainOf(int i) const { return vc.type ? i : (vc.mode == 2 && vc.uwid > 0 ? (i & 1) : 0); }
    int uniN() const { return vc.mode == 1 ? 1 : vc.mode == 2 ? std::clamp(vc.unin, 1, nv) : nv; }
    void layout() {
        nChains = vc.type ? nv : (vc.mode == 2 && vc.uwid > 0 ? 2 : 1);
        const int n = uniN(); const double w = std::clamp(vc.uwid, 0, 10) / 10.0;
        for (int i = 0; i < 8; i++) {
            Voice& v = voices[i]; v.pan = 0; v.ug = 1; v.pm[0] = v.pm[1] = 1;
            if (vc.mode == 2 && i < n && n > 1) {
                double x = 2.0 * i / (n - 1) - 1;                                   // detune fan position
                double side = (i & 1) ? -1.0 : 1.0, mag = 0.6 + 0.4 * ((i / 2) / std::max(1.0, (n - 1) / 2.0));
                v.pan = w * side * std::min(1.0, mag); v.ug = 1 / std::sqrt((double)n); v.det = 4.0 * vc.udet * x;
            } else v.det = 0;
        }
        for (int j = 0; j < 8; j++) { Chain& C = chains[j];
            C.pan = vc.type ? voices[j].pan : (nChains == 2 ? (j ? -w : w) : 0.0);
            C.gl = std::sqrt(2.0) * std::cos((C.pan + 1) * PI / 4); C.gr = std::sqrt(2.0) * std::sin((C.pan + 1) * PI / 4); }
        stereo = false; for (int j = 0; j < nChains; j++) stereo |= chains[j].pan != 0;
        if (!vc.type && nChains == 2) for (int i = 0; i < 8; i++) voices[i].pan = 0;   // PARA split: the chain carries the pan
        ver++;
    }
    void glideTo(Voice& v, int key) {   // portamento: start from the voice's current pitch (previous key + remaining glide)
        if (vc.porta <= 0 || v.key < 0 || v.key == key) { if (vc.porta <= 0) { v.gl = 0; v.gm = 1; } return; }
        v.gl += 100.0 * (v.key - key); v.gm = std::exp2(v.gl / 1200);
    }
    void chainOff(int j) { Chain& C = chains[j]; C.e3offT = std::max(DEG_LOFF, C.e3onT + DEG_TICK); }
    void stackOn(int key) {
        stack.erase(std::remove(stack.begin(), stack.end(), key), stack.end()); stack.push_back(key);
        const int n = uniN(); const bool legato = stack.size() > 1;
        if (!legato) { mgKey(); for (int i = 0; i < n; i++) { int ci = chainOf(i); chains[ci].e3onT = DEG_LON; chains[ci].e3offT = -1; } }
        for (int i = 0; i < n; i++) { Voice& v = voices[i];
            if (v.key != key && p.dbl) { v.ph[1] = v.ph[0] + urand(); v.ph[1] -= std::floor(v.ph[1]); }
            glideTo(v, key); v.key = key; v.on = true; v.age = ++clock; chains[chainOf(i)].lastKey = key;
            if (!legato) { v.onT = DEG_LON; v.offT = -1; } }
    }
    void stackOff(int key) {
        const bool top = !stack.empty() && stack.back() == key;
        stack.erase(std::remove(stack.begin(), stack.end(), key), stack.end());
        const int n = uniN();
        if (stack.empty()) { for (int i = 0; i < n; i++) { Voice& v = voices[i]; if (v.on) { v.on = false; v.offT = std::max(DEG_LOFF, v.onT + DEG_TICK); } }
                             for (int j = 0; j < nChains; j++) chainOff(j); }
        else if (top) { int k = stack.back(); for (int i = 0; i < n; i++) { glideTo(voices[i], k); voices[i].key = k; chains[chainOf(i)].lastKey = k; } }   // legato back to the previous key
    }
    void updatePitch() {   // every 256 internal samples: spread (static), drift (OU), unison detune -> per-voice pitch factors
        const double T = 256 / fs;
        if (vc.drift > 0) {
            const double ac = std::exp(-T / 60.0), sc = 0.05 * vc.drift;            // common: rms 0.05 c per step, tau 60 s
            driftCom = ac * driftCom + sc * std::sqrt(1 - ac * ac) * gauss();
            const double av = std::exp(-T / 8.0), sv = 0.8 * std::max(0, vc.drift - 1);    // per DCO (beyond the unit)
            for (int k = 0; k < 16; k++) driftV[k] = sv > 0 ? av * driftV[k] + sv * std::sqrt(1 - av * av) * gauss() : 0.0;
        } else { driftCom = 0; for (double& d : driftV) d = 0; }
        for (int i = 0; i < 8; i++) for (int c = 0; c < 2; c++) {
            double cents = 1.5 * vc.spread * spread_pat(2 * i + c) + driftCom + driftV[2 * i + c] + voices[i].det;
            voices[i].pm[c] = cents == 0 ? 1.0 : std::exp2(cents / 1200);
        }
    }
    void internalSample() {
        nInt++;
        if ((nInt & 255) == 1 || nInt == 1) updatePitch();
        if ((nInt & 15) == 0 && vc.porta > 0) {
            const double a = std::exp(-16 / (fs * 0.008 * std::pow(1.65, vc.porta - 1)));
            for (auto& v : voices) if (v.gl != 0) { v.gl *= a; if (std::fabs(v.gl) < 0.01) v.gl = 0; v.gm = std::exp2(v.gl / 1200); }
        }
        bendCur += aBend * (bendTarget - bendCur);
        double cents = bendCur + driftCentsPerMin * (nInt / fs) / 60.0;
        if (cents != clkCents) { clkCents = cents; clkBase = std::pow(2.0, cents / 1200.0); }
        {   // MG: triangle -> 1-pole LP -> linear frequency modulation of the master clock
            const double a1 = mgPitchAlpha, a2 = mgVcfAlpha;
            double w2 = mgStep(mg2, p.mgFreq, vc.mgsync, vc.mg2wave);
            double w2v = w2;   // MG -> VCF reads the wave MG_VCF_DLY earlier (deterministic waves; S/H undelayed)
            if (MG_VCF_DLY > 0 && vc.mg2wave != 4 && (p.mgVcf > 0 || mgPerVoice())) { Mg t = mg2; t.ph -= (vc.mgsync ? tempo / 60.0 / MG_SYNC_BEATS[std::clamp(p.mgFreq, 0, 15)] : mg_rate(p.mgFreq)) * MG_VCF_DLY; t.ph -= std::floor(t.ph); w2v = mgWave(t, vc.mg2wave); }
            mg2.lp += a1 * (w2 - mg2.lp); mg2.lpV += a2 * (w2v - mg2.lpV); gateStep(mg2, false);
            if (mg2.wait > 0 && !vc.mgsync && !mgPerVoice()) mg2.ph = 0;   // the unit's MG waits at phase 0 during the delay (MG_DELAY note)
            double cents = mg2.g * MG_DC[std::clamp(std::max(p.mgDco, joyDco), 0, 15)] * mg2.lp;
            if (vc.mg1dco1 || vc.mg1dco2 || vc.mg1vcf || vc.mg1amp) {
                double w1 = mgStep(mg1, vc.mg1freq, vc.mg1sync, vc.mg1wave);
                mg1.lp += a1 * (w1 - mg1.lp); mg1.lpV += a2 * (w1 - mg1.lpV); gateStep(mg1, true);
                for (int c = 0; c < 2; c++) { int d = c ? vc.mg1dco2 : vc.mg1dco1;   // MG1 -> DCO1 / DCO2 separately
                    mg1Pm[c] = !d ? 1.0 : std::exp2(mg1.g * MG_DC[std::clamp(d, 0, 15)] * mg1.lp / 1200.0); }
                ampMod = 1 - mg1.g * 0.9 * (vc.mg1amp / 15.0) * 0.5 * (1 - mg1.lp);
            } else { ampMod = 1; mg1Pm[0] = mg1Pm[1] = 1; }
            clk = clkBase * (cents == 0 ? 1.0 : std::exp2(cents / 1200.0));
            if (mgPerVoice()) {   // shared MG phase, per-voice delay / fade-in
                clk = clkBase; ampMod = 1; mg1Pm[0] = mg1Pm[1] = 1;
                const bool m1 = vc.mg1dco1 || vc.mg1dco2 || vc.mg1vcf || vc.mg1amp; const double c2 = MG_DC[std::clamp(std::max(p.mgDco, joyDco), 0, 15)] * mg2.lp;
                for (int i = 0; i < nv; i++) { Mg& a = vmg2[i]; Mg& b = vmg1[i];
                    gateStep(a, true); if (m1) gateStep(b, true);
                    vClk[i] = c2 == 0 ? 1.0 : std::exp2(a.g * c2 / 1200.0);
                    for (int c = 0; c < 2; c++) { int d = c ? vc.mg1dco2 : vc.mg1dco1;
                        vPm[i][c] = (!m1 || !d) ? 1.0 : std::exp2(b.g * MG_DC[std::clamp(d, 0, 15)] * mg1.lp / 1200.0); }
                    vAmp[i] = m1 ? 1 - b.g * 0.9 * (vc.mg1amp / 15.0) * 0.5 * (1 - mg1.lp) : 1.0;
                }
            }
        }
        if (vc.drift > 0) {   // master clock FM noise, updated every 16 internal samples
            if ((nInt & 15) == 0) { jitY = jitA * jitY + jitB * gauss(); jitY1 = jitA1 * jitY1 + jitB1 * gauss(); }
            clk *= 1.0 + jitY + jitY1;
        } else jitY = jitY1 = 0;
        if (a4 != a4Cached) { a4Cached = a4; ver++; }
        const int nch = p.dbl ? 2 : 1;
        for (int c = 0; c < nch; c++) lvCur[c] += aLvl * (lvTab[std::clamp(p.level[c], 0, 31)] - lvCur[c]);
        const double ped = EPS_LOW / (1 - EPS_LOW);
        for (int j = 0; j < nChains; j++) { Chain& C = chains[j];
            C.gQ[0] = C.gQ[1] = 0; C.gStep[0] = C.gStep[1] = C.gStepMax[0] = C.gStepMax[1] = 0; C.gStepT[0] = C.gStepT[1] = 0; C.gUp[0] = C.gUp[1] = C.gDown[0] = C.gDown[1] = 0; C.naive = 0; }
        stepDegs();
        for (int i = 0; i < nv; i++) {
            Voice& v = voices[i];
            if (v.key < 0) continue;
            if (v.ckey != v.key || v.cver != ver) cache(v);
            Chain& C = chains[chainOf(i)];
            const bool pvm = mgPerVoice(); const double vk = pvm ? clk * vClk[i] : clk;
            double pedBefore = v.gPed;
            if (v.gate) { v.gTone = 1.0; v.gPed = 1.0; } else { v.gTone = flush_denorm(v.gTone * aOff); v.gPed = flush_denorm(v.gPed * aOff); }
            bool audible = v.gTone > 1e-9 || v.gPed > 1e-9;
            for (int c = 0; c < nch; c++) {
                double mod = v.f16[c] * vk * v.pm[c] * v.gm * (pvm ? vPm[i][c] : mg1Pm[c]);
                double dph = mod / fs, ph0 = v.ph[c];
                if (!std::isfinite(dph) || !std::isfinite(ph0) || dph < 0) { v.ph[c] = 0; v.lastMod[c] = -1; continue; }
                double mod0 = v.lastMod[c] >= 0 ? v.lastMod[c] : mod;
                v.lastMod[c] = mod;
                v.ph[c] = ph0 + dph - std::floor(ph0 + dph);
                if (!std::isfinite(v.ph[c])) v.ph[c] = 0;
                if (!audible) continue;
                double ea = deg_amp(v.eg[c].lp), lv = lvCur[c] * v.ug * (v.held ? std::sqrt(ea * ea + DEG_LEAK2) : ea);
                double pedDelta = v.gPed - pedBefore;
                for (int f = 0; f < 4; f++) {
                    double gf = v.g[c][f]; if (gf == 0) continue;
                    double r = v.r[c][f];
                    double a = ph0 * r + (f == 0 ? LEAD16 * mod0 : 0.0), b = (ph0 + dph) * r + (f == 0 ? LEAD16 * mod : 0.0);
                    double hi0 = 0.5 + DUTY[p.wave[c]][f] * mod0 * r;
                    double hi1 = 0.5 + DUTY[p.wave[c]][f] * mod * r;     // high part of the footage cycle
                    // edges in (fa, fb]: rising at integers, falling at k + hi
                    if (std::isfinite(a) && std::isfinite(b)) {
                      for (int pass = 0; pass < 2; pass++) {
                        double fa = pass == 0 ? a : a - hi0;
                        double fb = pass == 0 ? b : b - hi1;
                        if (!(fb > fa && (fb - fa) < 32.0)) continue;
                        for (double e = std::floor(fa) + 1; e <= fb; e += 1) {
                          double te = (e - fa) / (fb - fa) - 1.0;
                          double s = (pass == 0 ? 1.0 : -1.0) * gf * lv * v.gTone;
                          int grp = p.dbl ? c : (v.idx < 4 ? 0 : 1);
                          if (C.nEd < 256) C.ed[C.nEd++] = {s, te, grp, f + 4 * p.wave[c]};
                          C.gStep[grp] += s; C.gQ[grp] += s * DIP_W[p.wave[c]][f]; if (std::fabs(s) > C.gStepMax[grp]) { C.gStepMax[grp] = std::fabs(s); C.gStepT[grp] = te; C.gStepCh[grp] = v.idx % 4; C.gStepF[grp] = v.f16[c]; C.gStepW[grp] = p.wave[c]; }
                          if (s > 0) C.gUp[grp]++; else C.gDown[grp]++;
                        }
                      }
                    }
                    double fr = b - std::floor(b);
                    if (!std::isfinite(fr)) fr = 0;
                    C.naiveF[f + 4 * p.wave[c]] += lv * gf * (v.gTone * (fr < hi1 ? 1.0 : 0.0) + ped * v.gPed);
                    if (pedDelta > 1e-4) addStep(C, lv * gf * ped * pedDelta, 0.0, f + 4 * p.wave[c]);   // pedestal switch-on edge
                }
                if (noise) C.naive += lv * noiseRms * gauss() * v.gTone;
            }
        }
        double sL = 0, sR = 0;
        const double nsc = vc.type ? (vc.mode == 2 ? 1.0 / std::sqrt((double)uniN()) : 1.0)
                                   : 1.0 / std::sqrt((double)nChains);
        for (int j = 0; j < nChains; j++) { Chain& C = chains[j];
            int groupEdges[2]{};
            if constexpr (MULTI_TAU > 0)
                for (int i = 0; i < C.nEd; ++i) ++groupEdges[C.ed[i].grp];
            for (int i = 0; i < C.nEd; ++i) {
                const auto& edge = C.ed[i];
                if (groupEdges[edge.grp] >= 2) addStepSlow(C, edge.s, edge.te, edge.f);
                else addStep(C, edge.s, edge.te, edge.f);
            }
            C.nEd = 0;
            double x = C.naive;                                    // noise (not on a footage line)
            const double lvScale = lvTab[16] / std::max(p.dbl ? std::max(lvCur[0], lvCur[1]) : lvCur[0], lvTab[4]);
            for (int l = 0; l < 8; l++) {                          // footage lines (per wave): naive part delayed by Z + residuals, own HP
                C.accF[l][(apos + Blep::Z) & (ACC - 1)] += C.naiveF[l]; C.naiveF[l] = 0;
                double xf = C.accF[l][apos]; C.accF[l][apos] = 0;
                if (FOOT_HP[l / 4][l % 4] > 0) { double yf = C.footHp[l].tick(xf); x += yf + (LINE_Q[l / 4] * lvScale) * yf * yf; } else x += xf;
            }
            x += CUBIC * x * x * x;
            if (p.noiseLv > 0 && C.e3 > 0) x += nsc * NOISE_A * (p.noiseLv / 15.0) * C.e3 * gauss();
            for (auto& q : C.sec) x = q.tick(x);
            x += dipSum(C);                                        // dips (fitted at cutoff 99) go through the VCF too
            // Apply MG1 tremolo after AC coupling (footHp + C.sec) so unipolar DCO/pedestal DC is not AM-modulated.
            const double chainAmp = mgPerVoice() ? vAmp[j] : ampMod;
            if (chainAmp != 1.0) x *= chainAmp;
            x = C.rlp.tick(vcf(C, j, x));
            sL += C.gl * x; sR += C.gr * x;
        }
        apos = (apos + 1) & (ACC - 1);
        outL = sL; outR = sR;
    }
    static constexpr double DEG_LEAK2 = 1.698e-9;   // (10^(DEG_LEAK_DB / 20))^2
    // DEG_LEAK_DB: narrowband tone level while a key is held at sustain 0 (recordings/slope2 + recordings/final 51,
    // analysis/leak_tone.json): median -87.7 dB re full, -95.8..-83.8, no consistent per-voice pattern. The earlier
    // -65.2 dB was the noise floor of the 1 ms envelope demodulation, not the tone.
    static int degSlot(int k) { return k < 5 ? k : k + 1; }   // voice channel k -> timer slot (DEG3: slot 9)
    void stepDegs() {                                          // CPU key events, envelope ticks, CV smoothing
        const double dt = 1.0 / fs, p0 = degPh; degPh += dt; bool wrap = degPh >= DEG_TICK; if (wrap) degPh -= DEG_TICK;
        auto fires = [&](int slot) { double o = slot * DEG_TICK / 16; return wrap ? (o > p0 || o <= degPh) : (o > p0 && o <= degPh); };
        const int nch = p.dbl ? 2 : 1;
        for (int i = 0; i < nv; i++) {
            Voice& v = voices[i];
            const bool firedOn = v.onT >= 0 && (v.onT -= dt) < 0;
            if (firedOn) { v.onT = -1; v.held = true; for (int c = 0; c < nch; c++) v.eg[c].on(degTab[p.dbl ? c : 0]); }
            if (v.offT >= 0) {
                v.offT -= dt;
                if (v.offT < 0) {
                    if (v.onT < 0 && !firedOn) { v.offT = -1; v.held = false; for (int c = 0; c < nch; c++) v.eg[c].off(degTab[p.dbl ? c : 0]); }
                    else v.offT = 0;
                }
            }
            bool live = v.held;
            for (int c = 0; c < nch; c++) {
                DegCh& g = v.eg[c]; if (fires(degSlot(p.dbl ? i + 4 * c : i))) g.tick(degTab[p.dbl ? c : 0]);
                g.lp = flush_denorm(g.lp + aDeg * ((255 - g.U) - g.lp)); live |= g.U != 255 || g.lp > 0.05;
            }
            v.gate = live || v.onT >= 0;
        }
        const bool f9 = fires(9);
        for (int j = 0; j < nChains; j++) { Chain& C = chains[j];
            const bool firedE3On = C.e3onT >= 0 && (C.e3onT -= dt) < 0;
            if (firedE3On) { C.e3onT = -1; C.e3ch.on(degTab[2]); }
            if (C.e3offT >= 0) {
                C.e3offT -= dt;
                if (C.e3offT < 0) {
                    if (C.e3onT < 0 && !firedE3On) { C.e3offT = -1; C.e3ch.off(degTab[2]); }
                    else C.e3offT = 0;
                }
            }
            if (f9) C.e3ch.tick(degTab[2]);
            C.e3ch.lp = flush_denorm(C.e3ch.lp + aDeg * ((255 - C.e3ch.U) - C.e3ch.lp)); C.e3 = C.e3ch.lp / 254.0;   // noise VCA (smoothed DAC, as DEG1/DEG2)
            C.e3v += aE3v * ((255 - C.e3ch.U) / 254.0 - C.e3v);   // VCF CV: own smoothing DEG3_TAU (see its note), then the
        }                                                         // cutoff path's 4 ms smoothing, aCut
    }
    double cutTarget(int j) const {
        const Chain& C = chains[j];
        int k = C.lastKey; { int hi = -1; for (int i = 0; i < nv; i++) if (chainOf(i) == j && voices[i].on && voices[i].key > hi) hi = voices[i].key; if (hi >= 0) k = hi; }
        // KBD follows the HIGHEST held key (recordings/fill/kbdchord: full; half assumed the same), else the last key
        // half: floor(d / 2) + 0.175 steps, d = key - C6 (pairs of keys share a value; recordings/fill/kbd chromatic; offset
        // 0.175 fitted on POLY800_CALIB vcf_v1 cal, 5 notes x 4 programs: -0.52 dB -> 0.00, holdout -0.55 -> -0.03 dB)
        double off = p.kbd == 2 ? (k - 60) : p.kbd == 1 ? std::floor((k - 84) / 2.0) + 0.175 : 0.0;
        return std::max(VCF_CMIN, p.cutoff + off + eg3_k(p.egInt, p.egPol) * C.e3v + MG_VCF_STEP * mgVcfOf(j));
    }
    double mgVcfOf(int j) const {   // MG -> VCF of chain j (per-voice MGs: chain j = voice j)
        const double g2 = mgPerVoice() ? vmg2[j].g : mg2.g, g1 = mgPerVoice() ? vmg1[j].g : mg1.g;
        return p.mgVcf * g2 * mg2.lpV + vc.mg1vcf * g1 * mg1.lpV;
    }
    double vcf(Chain& C, int j, double x) {
        double& cutCur = C.cutCur; double& kCur = C.kCur; double* vs = C.vs;
        cutCur += aCut * (cutTarget(j) - cutCur); kCur += aCut * (resonanceTarget - kCur);
        if (!std::isfinite(x) || !std::isfinite(cutCur) || !std::isfinite(kCur)) {
            std::fill(vs, vs + 4, 0.0);
            cutCur = p.cutoff;
            kCur = resonanceTarget;
            return 0;
        }
        if (C.filterCut != cutCur || C.filterK != kCur) {
            const double k = std::max(kCur, 0.0);
            // Same-session 96 kHz sweep: a small shift and feedback reduction near cutoff 72
            // at high resonance. The squared window joins the rest of the curve smoothly.
            const double offset = (cutCur - 72.0) / 8.0;
            const double window = std::max(0.0, 1.0 - offset * offset);
            const double amount = window * k / 2.984;
            const double correction = amount * amount;
            C.filterFeedback = k * (1.0 - 0.00566 * correction);
            const double fc = std::min(vcf_fc(cutCur) * (1.0 - 0.00485 * correction), 0.45 * fs);
            const double g = std::tan(PI * fc / fs);
            C.filterG = g / (1 + g);
            C.filterGain = std::pow(10.0, -VCF_G[0] / (1 + std::exp((cutCur - VCF_G[1]) / VCF_G[2])) / 20);
            C.filterCut = cutCur;
            C.filterK = kCur;
        }
        const double G = C.filterG, feedback = C.filterFeedback;
        double coefficients[4] = {G, G, G, G};
        double output = 0;
        // Predict the differential voltage across each OTA before updating any capacitor.
        // Fit a bounded OTA current law I ∝ d / sqrt(1 + (drive * d)^2).
        // Solve the zero-delay feedback again with those conductances, then commit the states.
        for (int pass = 0; pass < 2; ++pass) {
            double stateSum = 0, cascadeGain = 1;
            for (int i = 3; i >= 0; --i) {
                stateSum += cascadeGain * (1 - coefficients[i]) * vs[i];
                cascadeGain *= coefficients[i];
            }
            const double last = (cascadeGain * x + stateSum) / (1 + feedback * cascadeGain);
            output = x - feedback * last;
            for (int i = 0; i < 4; ++i) {
                const double change = (output - vs[i]) * coefficients[i];
                const double voltage = vs[i] + change;
                if (pass == 0) {
                    const double differential = (output - voltage) * VCF_OTA_DRIVE;
                    const double compression = std::sqrt(1 + differential * differential);
                    coefficients[i] = G / (G + (1 - G) * compression);
                } else {
                    vs[i] = flush_denorm(voltage + change);
                }
                output = voltage;
            }
        }
        if (!std::isfinite(output)) {
            std::fill(vs, vs + 4, 0.0);
            return 0;
        }
        return output * C.filterGain;
    }
    double dipSum(Chain& C) {
        double x = 0; double* gQ = C.gQ; double* gStep = C.gStep; double* gStepT = C.gStepT; double* gStepF = C.gStepF; int* gUp = C.gUp; int* gDown = C.gDown; int* gStepCh = C.gStepCh; int* gStepW = C.gStepW; Dip* dips = C.dips;
        // large-step dips: trigger on this sample's group steps (they reach the output Z samples later, like the edge)
        for (int g = 0; g < 2; g++) {
            double a = gQ[g];
            double lo = DIP_TH[g][gStepCh[g]] - DIP_TH_W;
            if (gStep[g] > 0 && a > lo && gDown[g] == 0 && gUp[g] >= (gStepW[g] ? 1 : 3) &&
                std::isfinite(gStepT[g]) && std::isfinite(gStepF[g])) {   // all switching outputs rising; square: >= 3 of them (2-footage sums never dip; mixed rise/fall edges never dip)
                double u = std::min(1.0, (a - lo) / (2 * DIP_TH_W)), w = u * u * (3 - 2 * u);
                double amp = DIP_AMP * std::pow(std::max(gStepF[g], 1.0) / DIP_AMP_F0, DIP_AMP_EXP);
                if (C.dipCount == DIP_CAP) {
                    C.dipHead = (C.dipHead + 1) & DIP_MASK;
                    --C.dipCount;
                }
                Dip& d = dips[C.dipTail];
                C.dipTail = (C.dipTail + 1) & DIP_MASK;
                ++C.dipCount;
                d.amp = (gStep[g] > 0 ? 1.0 : -1.0) * amp * w; d.grp = g; d.ts = std::pow(std::min(std::max(gStepF[g], 1.0), 518.0) / DIP_TAIL_F0, DIP_TAIL_EXP);   // law measured up to 518 Hz
                d.t = std::min(0.0, -(Blep::Z + gStepT[g]) / fs + 32e-6);   // + group delay of the VCF at cutoff 99 (dips were fitted without it)
            }
        }
        const unsigned cnt = C.dipCount;
        unsigned pos = C.dipHead;
        for (unsigned n = 0; n < cnt; ++n, pos = (pos + 1) & DIP_MASK) {
            Dip& d = dips[pos];
            if (d.amp == 0) continue;
            d.t += 1 / fs;
            if (!std::isfinite(d.t)) { d.amp = 0; continue; }
            if (d.t < 0) continue;
            double u = d.t / DIP_DT;
            if (!(u >= 0 && u < DIP_N - 1)) { d.amp = 0; continue; }
            int i = (int)u;
            double ts = (i >= DIP_TZ) ? d.ts : (i == DIP_TZ - 1 ? 1.0 + (u - i) * (d.ts - 1.0) : 1.0);
            x += d.amp * ts * (DIP_K[i] + (u - i) * (DIP_K[i + 1] - DIP_K[i]));
        }
        while (C.dipCount > 0 && dips[C.dipHead].amp == 0) {
            C.dipHead = (C.dipHead + 1) & DIP_MASK;
            --C.dipCount;
        }
        return x;
    }
    double lastL = 0, lastR = 0, chPh = 0, chMix = 0, chC = 0, chE = 0, chClk = 0;
    bool chActive = false;
    double chMixAlpha = 0, chAc = 0, chAe = 0, chNoise = 0, chIdle = 0, chIdleRel = 0, chIdleG = 0;
    uint64_t chRng = 0x9E3779B97F4A7C15ull;   // own generator: the hiss does not move the voices' random sequence
    double chGNext = 0, chLeakAmp = 0; bool chGHave = false;
    std::vector<double> chBuf;
    int chPos = 0;
    Biquad chHp, chLp1, chLp2, chDetHp, chLpN;
    double chGauss() {   // Box-Muller, both values of each pair used
        if (chGHave) { chGHave = false; return chGNext; }
        auto u = [this] { chRng ^= chRng << 13; chRng ^= chRng >> 7; chRng ^= chRng << 17; return (chRng >> 11) * (1.0 / 9007199254740992.0); };
        const double r = std::sqrt(-2 * std::log(std::max(u(), 1e-300))), a = 2 * PI * u();
        chGNext = r * std::sin(a); chGHave = true; return r * std::cos(a);
    }
    void chorusTick(double& y, double yR) {
        const double hs = fs / 2;
        const int n = (int)chBuf.size();
        if (n < 6) return;
        const double ym = stereo ? 0.5 * (y + yR) : y;
        chC = flush_denorm(chC + chAc * (std::fabs(ym) - chC));              // compressor 2:1
        chBuf[chPos] = ym / std::sqrt(std::max(chC, 1e-9));
        if (!std::isfinite(chPh)) chPh = 0;
        chPh += CH_RATE / hs; chPh -= std::floor(chPh);
        if (!std::isfinite(chPh) || chPh < 0 || chPh >= 1) chPh = 0;
        double tri = chPh < 0.25 ? 4 * chPh : chPh < 0.75 ? 2 - 4 * chPh : 4 * chPh - 4;
        const double dsec = CH_DLY + CH_DEPTH * tri;
        double d = dsec * hs;
        if (!std::isfinite(d)) d = 0;
        d = std::clamp(d, 2.0, (double)std::max(2, n - 3));
        double rp = chPos - d;
        if (rp < 0) rp += n;
        if (rp < 0 || rp >= n) rp = 0;
        int i0 = (int)rp; double fr = rp - i0;
        double ym1 = chBuf[(i0 - 1 + n) % n], y0 = chBuf[i0 % n], y1 = chBuf[(i0 + 1) % n], y2 = chBuf[(i0 + 2) % n];   // cubic interpolation
        double bbd = y0 + 0.5 * fr * (y1 - ym1 + fr * (2 * ym1 - 5 * y0 + 4 * y1 - y2 + fr * (3 * (y0 - y1) + y2 - ym1)));
        chPos = (chPos + 1) % n;
        double w = chLp2.tick(chLp1.tick(chHp.tick(bbd)));
        chE = flush_denorm(chE + chAe * (std::fabs(chDetHp.tick(w)) - chE));   // expander 1:2, detector after the filters
        const double g = std::max(chE - CH_THETA, 0.0);
        const double fclk = CH_STAGES / (2 * dsec);                          // BBD clock (two-phase, N stages)
        chClk += fclk / hs; chClk -= std::floor(chClk);
        if ((chPos & 15) == 0) {   // leak amplitude follows the (slow) delay sweep: refreshed every 16 samples
            const double fade = std::clamp((0.47 * hs - fclk) / (0.04 * hs), 0.0, 1.0);
            chLeakAmp = fade > 0 ? fade * CH_LEAK * std::exp(-CH_LEAK_SLOPE * std::log(fclk / CH_LEAK_F0)) : 0.0;
        }
        // the unit's ungated BBD floor plays only while the instrument sounds: it opens with any input (compressor
        // detector above -140 dBFS) and fades over 0.2 s after the last one, so tails, panic and reset end in silence
        chIdleG += ((chC > 1e-7) ? 1.0 - chIdleG : chIdleRel * (0.0 - chIdleG));
        if (chIdleG < 1e-6) chIdleG = 0;
        double wv = w;
        // BBD hiss through the last (1st-order CH_LP1) wet filter, as on the unit (POLY800_CALIB chorus_v1, near-sine
        // program between harmonics: flat to ~8 kHz, -6 dB at 16 kHz; level -3.8 dB from the first fit, which had it white)
        const double hz = chLpN.tick(g > 0 ? chNoise * chGauss() : 0.0);
        if (g > 0) { if (chLeakAmp > 0) wv += chLeakAmp * std::sin(2 * PI * chClk); wv += hz; }
        double wet = CH_WET * (wv * g + (chIdleG > 0 ? chIdle * chIdleG * chGauss() : 0.0)) * chMix;
        lastR = yR + CH_R * wet; y = y + wet;
    }
    void push(double x, double xr) { hist[hpos] = x; histR[hpos] = xr; hpos = (hpos + 1) % (int)hist.size(); }
    double decimate(const std::vector<double>& h) const {
        double y = 0; const int T = (int)h.size();
        for (int k : decTaps) { int i = hpos + k; if (i >= T) i -= T; y += dec[k] * h[i]; }   // 50 of 99 taps
        return y;
    }
};

}  // namespace p800

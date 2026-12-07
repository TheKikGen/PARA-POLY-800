// p800_tplimit.h -- transparent look-ahead true-peak limiter for the output stage.
//
// The per-sample soft limiter in para_core bounds sample peaks at 0.94, but a memoryless curve cannot bound the
// reconstructed waveform between samples: a fully saturated, near-square signal overshoots by ~14 % (1.07 linear,
// +0.59 dBTP) at every edge. This stage runs after it and only ever lowers the gain.
//
//   * Detection: the peak of every inter-sample interval is estimated with an 8x polyphase Kaiser-windowed sinc
//     interpolator (32 taps per phase), linked over both channels, against a 0.97 (-0.26 dBTP) ceiling that leaves
//     margin for the estimator and the smooth gain ramp.
//   * Gain: a sliding minimum over W samples followed by a W-sample moving average. Every average that covers a
//     sample includes that sample's own required gain, so the applied gain is never above what that sample needs,
//     and the ramp into it is spread over W samples instead of a step. Release is a one-pole rise (~50 ms).
//   * Transparency: when nothing needs limiting the gain is exactly 1.0 and the output is the input, bit for bit,
//     delayed by latency() samples. The delay is part of the plugin's reported latency.
//
// Real-time safe: fixed-size state, no allocation, no locks.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace p800 {

class TruePeakLimiter {
public:
    static constexpr int Phases = 8;              // oversampling factor of the detector
    static constexpr int Taps = 32;               // interpolator taps per phase
    static constexpr int Half = Taps / 2;         // look-ahead the interpolator needs
    static constexpr int W = 32;                  // gain ramp / minimum window
    static constexpr double Ceiling = 0.97;       // linear true-peak target
    static constexpr int Latency = Half + W - 1;  // samples between input and output

    static constexpr int latency() { return Latency; }

    TruePeakLimiter() { design(); reset(); }

    void set_sample_rate(double rate) {
        const double sr = std::isfinite(rate) && rate >= 8000.0 && rate <= 768000.0 ? rate : 48000.0;
        release = 1.0 - std::exp(-1.0 / (0.050 * sr));
    }

    void reset() {
        xl.fill(0); xr.fill(0); req.fill(1.0); mins.fill(1.0); dl.fill(0); dr.fill(0);
        pos = 0; gain = 1.0;
    }

    // In-place on one stereo block; output is the input delayed by latency() samples, scaled when needed.
    void process(float* L, float* R, int n) {
        for (int i = 0; i < n; ++i) {
            const float inL = L[i], inR = R[i];
            push(inL, inR);
            float outL = dl[(pos + 1) % DelayLen], outR = dr[(pos + 1) % DelayLen];
            const double g = next_gain();
            if (g < 1.0) { outL = (float)(outL * g); outR = (float)(outR * g); }
            L[i] = outL; R[i] = outR;
        }
    }

    double current_gain() const { return gain; }

private:
    // History is a doubled ring: each sample is written twice, Hist apart, so the newest Taps samples are always
    // contiguous and the interpolator loops vectorise.
    static constexpr int Hist = Taps;
    static constexpr int DelayLen = Latency + 1;
    // pos wraps at a common multiple of every ring length (32, 48, 33, 32), so each ring index is unchanged and pos
    // never overflows (an unbounded int counter overflowed after 2^31 samples: 12.4 h at 48 kHz, 47 min at 768 kHz).
    static constexpr int Period = 1056;
    static_assert(Period % Hist == 0 && Period % DelayLen == 0 && Period % (W + 1) == 0 && Period % W == 0, "ring period");
    alignas(16) std::array<std::array<float, Taps>, Phases> h{};   // h[p][k]: phase p (1..7 used), tap k
    float l1 = 1.0f;                                                // largest sum |h| over the phases (fast bound)
    alignas(16) std::array<float, 2 * Hist> xl{}, xr{};
    std::array<double, W + 1> req{};   // requirement per interval, the last W + 1 intervals
    std::array<double, W> mins{};      // minimum over W + 1 intervals, the last W values
    std::array<float, DelayLen> dl{}, dr{};
    int pos = 0;                                         // input sample count modulo Period; rings are indexed modulo
    double gain = 1.0, release = 1.0 - std::exp(-1.0 / (0.050 * 48000.0));

    void design() {
        // Kaiser-windowed sinc, cutoff at the original Nyquist, normalised to unity DC gain per phase.
        const double beta = 8.0, PI = 3.14159265358979323846;
        auto bessel0 = [](double x) {
            double sum = 1, term = 1;
            for (int k = 1; k < 50; ++k) { term *= (x / (2 * k)) * (x / (2 * k)); sum += term; }
            return sum;
        };
        const double norm = bessel0(beta);
        double bound = 1.0;
        for (int p = 1; p < Phases; ++p) {
            const double frac = (double)p / Phases;
            double tap[Taps], sum = 0;
            for (int k = 0; k < Taps; ++k) {
                const double t = (k - (Half - 1)) - frac;          // tap k sits at offset k - (Half - 1) from c
                const double r = t / (Half + 0.5);
                const double w = std::fabs(r) < 1 ? bessel0(beta * std::sqrt(1 - r * r)) / norm : 0.0;
                const double s = t == 0 ? 1.0 : std::sin(PI * t) / (PI * t);
                tap[k] = s * w; sum += tap[k];
            }
            double a = 0;
            for (int k = 0; k < Taps; ++k) { h[p][k] = (float)(tap[k] / sum); a += std::fabs(tap[k] / sum); }
            bound = std::max(bound, a);
        }
        l1 = (float)(bound * 1.0001);                              // rounding margin for the float bound
    }

    void push(float l, float r) {
        if (!std::isfinite(l)) l = 0.0f;                   // Core::render() sanitises first; keep the class safe alone
        if (!std::isfinite(r)) r = 0.0f;
        pos = pos + 1 == Period ? 0 : pos + 1;
        const int w = pos % Hist;
        xl[w] = xl[w + Hist] = l; xr[w] = xr[w + Hist] = r;
        dl[pos % DelayLen] = l; dr[pos % DelayLen] = r;
        // The newest sample completes the interpolator window of interval c..c+1, c = pos - Half.
        req[pos % (W + 1)] = interval_requirement(w + 1);
    }

    // Gain needed so that the interval starting at c = pos - Half stays under the ceiling. The window of that
    // interval is the newest Taps samples, xl[start .. start + Taps); c itself is tap Half - 1.
    double interval_requirement(int start) const {
        const float* a = &xl[start];
        const float* b = &xr[start];
        float peak = std::max({std::fabs(a[Half - 1]), std::fabs(b[Half - 1]), std::fabs(a[Half]), std::fabs(b[Half])});
        float window = 0;
        for (int k = 0; k < Taps; ++k) window = std::max(window, std::max(std::fabs(a[k]), std::fabs(b[k])));
        if (window * l1 >= (float)Ceiling) {               // cheap bound failed: interpolate the interval
            for (int p = 1; p < Phases; ++p) {
                const float* c = h[p].data();
                float yl = 0, yr = 0;
                for (int k = 0; k < Taps; ++k) { yl += c[k] * a[k]; yr += c[k] * b[k]; }
                peak = std::max(peak, std::max(std::fabs(yl), std::fabs(yr)));
            }
        }
        return peak > (float)Ceiling ? Ceiling / (double)peak : 1.0;
    }

    // Gain for the sample leaving the delay line, d = pos - Latency.
    double next_gain() {
        // Sample d is bounded by intervals d-1..d and d..d+1. Each minimum spans the W + 1 intervals ending at
        // t - Half; the W minima averaged here (t = pos-W+1..pos) all include intervals d-1 and d.
        double m = 1.0;
        for (int j = 0; j <= W; ++j) m = std::min(m, req[j]);
        mins[pos % W] = m;
        double avg = 0;
        for (int j = 0; j < W; ++j) avg += mins[j];
        avg /= W;
        if (avg < gain) gain = avg;
        else if (gain < 1.0) gain = std::min(avg, gain + release * (avg - gain) + 1e-12);
        if (gain > 1.0 - 1e-6 && avg == 1.0) gain = 1.0;
        return gain;
    }
};

}  // namespace p800

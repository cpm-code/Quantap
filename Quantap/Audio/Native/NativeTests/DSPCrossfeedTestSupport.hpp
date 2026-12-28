#pragma once

#include "AudioDeadlineShared.h"
#include "DSPCrossfeed.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

namespace xfeedtest {

using Cx = std::complex<double>;

constexpr double kRates[] = {kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000, kPCMRate352800, kPCMRate384000, kPCMRate768000};
constexpr int32_t kPresets[] = {quantapCrossfeedSubtle, quantapCrossfeedNatural, quantapCrossfeedWide};
constexpr int kImpulseFrames = 1 << 15;

struct Stereo {
    std::vector<double> l, r;
};

inline std::unique_ptr<QuantapCrossfeed> make(double fs, int32_t code) {
    auto xf = std::make_unique<QuantapCrossfeed>();
    quantap_crossfeed_prepare(xf.get(), fs);
    quantap_crossfeed_request(xf.get(), code);
    return xf;
}

inline QuantapCrossfeedDesign design(int32_t code, double fs) {
    QuantapCrossfeedDesign d{};
    quantap_crossfeed_design(code, fs, &d);
    return d;
}

inline Stereo noise(int frames, uint32_t seed, double scale = 0.5) {
    std::mt19937 gen(seed);
    std::uniform_real_distribution<double> u(-scale, scale);
    Stereo s{std::vector<double>((size_t)frames), std::vector<double>((size_t)frames)};
    for (int i = 0; i < frames; ++i) {
        s.l[(size_t)i] = u(gen);
        s.r[(size_t)i] = u(gen);
    }
    return s;
}

inline Stereo mono(int frames, uint32_t seed) {
    Stereo s = noise(frames, seed);
    s.r = s.l;
    return s;
}

inline Stereo impulseLeft(int frames) {
    Stereo s{std::vector<double>((size_t)frames), std::vector<double>((size_t)frames)};
    s.l[0] = 1;
    return s;
}

inline Stereo sine(int frames, double hz, double fs, double gainL, double gainR) {
    Stereo s{std::vector<double>((size_t)frames), std::vector<double>((size_t)frames)};
    for (int i = 0; i < frames; ++i) {
        const double x = std::sin(2 * M_PI * hz * (double)i / fs);
        s.l[(size_t)i] = gainL * x;
        s.r[(size_t)i] = gainR * x;
    }
    return s;
}

/// Processes `s` in place, `block` frames at a time.
inline void run(QuantapCrossfeed* xf, Stereo& s, int block, int from = 0, int to = -1) {
    const int end = to < 0 ? (int)s.l.size() : to;
    for (int at = from; at < end; at += block) {
        const int n = std::min(block, end - at);
        quantap_crossfeed_process(xf, s.l.data() + at, s.r.data() + at, n);
    }
}

inline bool sameBits(const std::vector<double>& a, const std::vector<double>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
}

inline bool sameBits(const Stereo& a, const Stereo& b) { return sameBits(a.l, b.l) && sameBits(a.r, b.r); }

inline Cx dft(const std::vector<double>& h, double hz, double fs) {
    const double w = 2 * M_PI * hz / fs;
    Cx acc(0, 0);
    for (size_t n = 0; n < h.size(); ++n) acc += h[n] * std::polar(1.0, -w * (double)n);
    return acc;
}

/// Group delay at DC in samples: Σ n·h / Σ h.
inline double groupDelayDC(const std::vector<double>& h) {
    long double num = 0, den = 0;
    for (size_t n = 0; n < h.size(); ++n) {
        num += (long double)n * h[n];
        den += h[n];
    }
    return (double)(num / den);
}

/// The cross path with an ideal (exact) fractional delay: g·(b(1+z⁻¹)/(1+a1·z⁻¹))²·e^{−jωd}.
inline Cx idealCross(const QuantapCrossfeedDesign& d, double hz) {
    const double w = 2 * M_PI * hz / d.sampleRate;
    const Cx z1 = std::polar(1.0, -w);
    const Cx lp1 = d.b * (1.0 + z1) / (1.0 + d.a1 * z1);
    return d.crossGain * lp1 * lp1 * std::polar(1.0, -w * d.delaySamples);
}

/// Vintage bass-centre side gain: 1 − β·LP100.
inline Cx idealBassSide(const QuantapCrossfeedDesign& d, double hz) {
    const double w = 2 * M_PI * hz / d.sampleRate;
    const Cx z1 = std::polar(1.0, -w);
    return 1.0 - d.bassDepth * d.bassB * (1.0 + z1) / (1.0 + d.bassA1 * z1);
}

inline double dB(double x) { return 20 * std::log10(x); }

inline uint64_t fnv(const Stereo& s) {
    uint64_t h = 1469598103934665603ULL;
    auto eat = [&h](const std::vector<double>& v) {
        for (double x : v) {
            uint64_t bits = 0;
            std::memcpy(&bits, &x, sizeof(bits));
            for (int k = 0; k < 8; ++k) {
                h ^= (bits >> (8 * k)) & 0xffU;
                h *= 1099511628211ULL;
            }
        }
    };
    eat(s.l);
    eat(s.r);
    return h;
}

} // namespace xfeedtest

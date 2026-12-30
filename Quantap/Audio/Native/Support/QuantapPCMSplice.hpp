#pragma once

/// Consumer-side splice smoothing: decays (last - first) linearly over ~1.5 ms; non-spliced audio is bit-exact.
#include <algorithm>
#include <cmath>
#include <atomic>
#include <cstdint>
#include <cstring>

#include "QuantapAtomic.h"
#include "QuantapPCMWord.hpp"
#include "AudioDeadlineShared.h"

namespace quantap::pcm {

inline constexpr int kSpliceMaxChannels = 8;
inline constexpr double kSpliceSeconds = 0.0015;
inline constexpr int kOutputFadeMinMs = 0;
inline constexpr int kOutputFadeMaxMs = 200;
inline constexpr int kOutputFadeDefaultInMs = 12;
inline constexpr int kOutputFadeDefaultOutMs = 12;

inline std::atomic<int> gSpliceFadeRemoved{0};
inline std::atomic<int> gOutputFadeInMs{kOutputFadeDefaultInMs};
inline std::atomic<int> gOutputFadeOutMs{kOutputFadeDefaultOutMs};

inline bool spliceFadeRemoved() QUANTAP_RT {
    return gSpliceFadeRemoved.load(std::memory_order_relaxed) != 0;
}

inline void setSpliceFadeRemoved(int remove) {
    gSpliceFadeRemoved.store(remove != 0 ? 1 : 0, std::memory_order_relaxed);
}

inline int clampOutputFadeMs(int ms) QUANTAP_RT {
    return std::max(kOutputFadeMinMs, std::min(ms, kOutputFadeMaxMs));
}

inline int outputFadeInMs() QUANTAP_RT {
    return gOutputFadeInMs.load(std::memory_order_relaxed);
}

inline int outputFadeOutMs() QUANTAP_RT {
    return gOutputFadeOutMs.load(std::memory_order_relaxed);
}

inline void setOutputFadeInMs(int ms) {
    gOutputFadeInMs.store(clampOutputFadeMs(ms), std::memory_order_relaxed);
}

inline void setOutputFadeOutMs(int ms) {
    gOutputFadeOutMs.store(clampOutputFadeMs(ms), std::memory_order_relaxed);
}

inline int outputFadeFramesForMs(int ms, double sampleRate) QUANTAP_RT {
    const int clamped = clampOutputFadeMs(ms);
    if (clamped <= 0) return 0;
    const double rate = std::isfinite(sampleRate) && sampleRate > 0.0 ? sampleRate : kPCMRate48000;
    const long long frames = std::llround(rate * (static_cast<double>(clamped) * 0.001));
    return static_cast<int>(std::max<long long>(1, std::min<long long>(frames, 384000)));
}

struct SpliceFormat {
    int channels = 2;
    int bytes = 4;
    int isFloat = 0;
};

inline int spliceRampFrames(double rate) QUANTAP_RT {
    const double r = std::isfinite(rate) && rate > 0 ? rate : kPCMRate48000;
    const int n = (int)std::llround(r * kSpliceSeconds);
    return std::max(16, std::min(n, 1024));
}

inline double spliceUnit(const uint8_t* buf, const SpliceFormat& f, int frame, int ch) QUANTAP_RT {
    const uint8_t* p = buf + ((size_t)frame * (size_t)f.channels + (size_t)ch) * (size_t)f.bytes;
    if (f.isFloat && f.bytes >= 4) return (double)loadUnit(p, f.bytes, 1);
    return (double)loadLJ(p, f.bytes) * kLJUnit;
}

inline void spliceStore(uint8_t* buf, const SpliceFormat& f, int frame, int ch, double v) QUANTAP_RT {
    uint8_t* p = buf + ((size_t)frame * (size_t)f.channels + (size_t)ch) * (size_t)f.bytes;
    if (f.isFloat && f.bytes >= 4) {
        const float x = (float)v;
        std::memcpy(p, &x, sizeof(float));
        return;
    }
    const double lj = std::round(v * quantap::pcm::kInt32FullScale);
    const int32_t w = lj >= quantap::pcm::kInt32MaxD ? quantap::pcm::kInt32Max : (lj <= quantap::pcm::kInt32MinD ? quantap::pcm::kInt32Min : (int32_t)lj);
    storeFromLJ(p, w, WordGrid{f.bytes, 8 * f.bytes, 0}, nullptr, 0);
}

inline int spliceChannels(const SpliceFormat& f) QUANTAP_RT {
    return std::max(1, std::min(f.channels, kSpliceMaxChannels));
}

inline void spliceCaptureLast(const uint8_t* buf, int frames, const SpliceFormat& f, double* last) QUANTAP_RT {
    const int ch = spliceChannels(f);
    for (int c = 0; c < ch; ++c) last[c] = frames > 0 ? spliceUnit(buf, f, frames - 1, c) : 0.0;
}

inline void spliceDeclickHead(uint8_t* buf, int frames, const SpliceFormat& f, const double* from, int ramp) QUANTAP_RT {
    if (frames <= 0 || ramp <= 0) return;
    const int ch = spliceChannels(f);
    const int n = std::min(frames, ramp);
    for (int c = 0; c < ch; ++c) {
        const double offset = from[c] - spliceUnit(buf, f, 0, c);
        if (offset == 0.0) continue;
        for (int i = 0; i < n; ++i) {
            const double k = (double)(n - i) / (double)(n + 1);
            spliceStore(buf, f, i, c, spliceUnit(buf, f, i, c) + offset * k);
        }
    }
}

inline void spliceDecay(uint8_t* buf, int frames, const SpliceFormat& f, const double* from, int ramp) QUANTAP_RT {
    if (frames <= 0) return;
    std::memset(buf, 0, (size_t)frames * (size_t)f.channels * (size_t)f.bytes);
    const int ch = spliceChannels(f);
    const int n = std::min(frames, std::max(ramp, 0));
    for (int i = 0; i < n; ++i) {
        const double k = (double)(n - i - 1) / (double)n;
        for (int c = 0; c < ch; ++c) spliceStore(buf, f, i, c, from[c] * k);
    }
}

} // namespace quantap::pcm

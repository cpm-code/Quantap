#pragma once

#include "SpectrumFFT.h"

#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

struct QuantapSpectrumHopState {
    std::vector<float> fifo;
    std::vector<float> fifoLinear;
    int fifoWrite = 0;
    int fifoFilled = 0;
    std::vector<double> mag;
    std::vector<double> magOther;
    std::vector<double> avgMag;
    std::vector<double> avgMagOther;
    int hasAvg = 0;
    int hasAvgOther = 0;
    int avgCount = 0;
    int avgCountOther = 0;
    std::vector<float> magDb;
    std::vector<float> magDbSpare;
    std::vector<float> magDbOther;
    std::vector<float> magDbOtherSpare;
    std::vector<float> magDbSecondary;
    std::vector<float> magDbSecondarySpare;
    std::vector<double> secondaryHoldUntil;
    std::vector<double> powerWork;
    /// `request->now` of last blend/hold step per plane (0 = none yet), so ballistics track real time.
    double averageNow = 0;
    double averageNowOther = 0;
    double holdNow = 0;
};

namespace quantapSpectrumHop {

inline void clearFIFO(QuantapSpectrumHopState* hop) {
    hop->fifoWrite = 0;
    hop->fifoFilled = 0;
}

/// Append `frames` stereo frames into `fifo`, keeping newest `capacity`.
inline void appendFIFO(QuantapSpectrumHopState* hop, const float* src, int frames, int capacity) {
    if (hop == nullptr || src == nullptr || capacity <= 0 || frames <= 0) {
        return;
    }
    const size_t samples = static_cast<size_t>(capacity) * 2;
    if (hop->fifo.size() != samples) {
        hop->fifo.assign(samples, 0.f);
        clearFIFO(hop);
    }
    const float* p = src;
    int remaining = frames;
    if (remaining > capacity) {
        p += static_cast<size_t>(remaining - capacity) * 2;
        remaining = capacity;
    }
    int write = hop->fifoWrite;
    int filled = hop->fifoFilled;
    while (remaining > 0) {
        const int chunk = std::min(remaining, capacity - write);
        std::memcpy(
            hop->fifo.data() + static_cast<size_t>(write) * 2,
            p,
            static_cast<size_t>(chunk) * 2 * sizeof(float));
        write = (write + chunk) % capacity;
        filled = std::min(capacity, filled + chunk);
        remaining -= chunk;
        p += static_cast<size_t>(chunk) * 2;
    }
    hop->fifoWrite = write;
    hop->fifoFilled = filled;
}

inline void linearizeFIFO(QuantapSpectrumHopState* hop, int capacity) {
    if (hop == nullptr || capacity <= 0) {
        return;
    }
    const size_t samples = static_cast<size_t>(capacity) * 2;
    if (hop->fifoLinear.size() != samples) {
        hop->fifoLinear.assign(samples, 0.f);
    }
    const int n = std::min(hop->fifoFilled, capacity);
    if (n <= 0) {
        return;
    }
    const int start = (hop->fifoWrite - n + capacity) % capacity;
    const int first = std::min(n, capacity - start);
    std::memcpy(
        hop->fifoLinear.data(),
        hop->fifo.data() + static_cast<size_t>(start) * 2,
        static_cast<size_t>(first) * 2 * sizeof(float));
    if (first < n) {
        std::memcpy(
            hop->fifoLinear.data() + static_cast<size_t>(first) * 2,
            hop->fifo.data(),
            static_cast<size_t>(n - first) * 2 * sizeof(float));
    }
}

inline std::vector<float>* hopPaintVec(QuantapSpectrumHopState* hop, int slot, bool spare) {
    switch (slot) {
    case 1:
        return spare ? &hop->magDbOtherSpare : &hop->magDbOther;
    case 2:
        return spare ? &hop->magDbSecondarySpare : &hop->magDbSecondary;
    default:
        return spare ? &hop->magDbSpare : &hop->magDb;
    }
}

inline const std::vector<float>* hopPaintVec(const QuantapSpectrumHopState* hop, int slot, bool spare) {
    switch (slot) {
    case 1:
        return spare ? &hop->magDbOtherSpare : &hop->magDbOther;
    case 2:
        return spare ? &hop->magDbSecondarySpare : &hop->magDbSecondary;
    default:
        return spare ? &hop->magDbSpare : &hop->magDb;
    }
}

/// Swap live/spare (replaces wrong-sized live); `spare` keeps the previous hop for peak-hold.
inline void rotatePaintTarget(std::vector<float>& live, std::vector<float>& spare, int count, float fill) {
    live.swap(spare);
    if (static_cast<int>(live.size()) != count) {
        if (count <= 0) {
            live.clear();
        } else {
            live.assign(static_cast<size_t>(count), fill);
        }
    }
}

inline void fillFloat(std::vector<float>& values, float fill) {
    std::fill(values.begin(), values.end(), fill);
}

/// Peak-hold step over `dtSeconds` (`previous` and `held` may alias). `allTime` != 0 keeps max;
/// else past `until` falls toward `live` using `ballisticBlend` (`now <= 0` does not fall).
void peakHoldStep(
    const float* live,
    const float* previous,
    float* held,
    double* until,
    int count,
    double now,
    double dtSeconds,
    double holdSeconds,
    int allTime);

} // namespace quantapSpectrumHop
using namespace quantapSpectrumHop;

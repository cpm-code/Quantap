#pragma once

/// Numerical Recipes LCG + HP-TPDF (difference of successive per-channel draws); bit-perfect paths never call this.
#include <cstdint>

#include "QuantapAtomic.h"

namespace quantap {

inline constexpr uint32_t kDitherLCGMul = 1664525u;
inline constexpr uint32_t kDitherLCGInc = 1013904223u;
inline constexpr double kDitherUnit = 0x1p-32;

inline double ditherUniform(uint32_t& state) QUANTAP_RT {
    state = state * kDitherLCGMul + kDitherLCGInc;
    return static_cast<double>(state) * kDitherUnit;
}

inline double ditherHighPass(uint32_t& state, double& prev) QUANTAP_RT {
    const double r = ditherUniform(state);
    const double t = r - prev;
    prev = r;
    return t;
}

struct HPTPDF {
    uint32_t state;
    double prevL = 0;
    double prevR = 0;

    explicit constexpr HPTPDF(uint32_t seed) noexcept : state(seed) {}

    double nextUniform() QUANTAP_RT { return ditherUniform(state); }

    double next(int channel) QUANTAP_RT {
        return ditherHighPass(state, channel == 0 ? prevL : prevR);
    }
};

} // namespace quantap

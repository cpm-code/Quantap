#pragma once

#include "TruePeakLimiter.hpp"
#include "QuantapDbLin.hpp"
#include "UpsamplerDSPDesignInternal.hpp"

#include <arm_neon.h>
#include <cmath>

inline void scrubNonFinitePlanarNeon(double* left, double* right, int n) {
    const uint64x2_t expMask = vdupq_n_u64(0x7FF0000000000000ULL);
    const float64x2_t zero = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 2 <= n; i += 2) {
        const float64x2_t vl = vld1q_f64(left + i);
        const float64x2_t vr = vld1q_f64(right + i);
        const uint64x2_t badL = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vl), expMask), expMask);
        const uint64x2_t badR = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vr), expMask), expMask);
        vst1q_f64(left + i, vbslq_f64(badL, zero, vl));
        vst1q_f64(right + i, vbslq_f64(badR, zero, vr));
    }
    for (; i < n; ++i) {
        if (!std::isfinite(left[i])) {
            left[i] = 0.0;
        }
        if (!std::isfinite(right[i])) {
            right[i] = 0.0;
        }
    }
}

inline constexpr double kPi = kDSPPi;
inline constexpr double kMinPeak = 1.0e-12;
inline constexpr double kGainEps = 1.0e-15;
/// Widest input band the cascade is asked to pass flat: 0.475 × input rate
/// (the sharp first stage's passband edge).
inline constexpr double kPassbandEdge = 0.475;
inline constexpr int kPassbandGrid = 1024;

using quantap::dbToLin;

inline int stagesFor(int os) {
    int s = 0;
    while (s < 30 && (1 << s) < os) {
        ++s;
    }
    return s;
}

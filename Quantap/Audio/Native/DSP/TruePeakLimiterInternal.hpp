#pragma once

#include "TruePeakLimiter.hpp"
#include "QuantapDbLin.hpp"
#include "UpsamplerDSPDesignInternal.hpp"

#include <arm_neon.h>
#include <cmath>

inline void scrubNonFinitePlanarNeon(double* left, double* right, int n) {
    const uint64x2_t expMask = vdupq_n_u64(0x7FF0000000000000ULL);
    uint64x2_t anyBad = vdupq_n_u64(0);
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        const uint64x2_t l0 = vreinterpretq_u64_f64(vld1q_f64(left + i));
        const uint64x2_t l1 = vreinterpretq_u64_f64(vld1q_f64(left + i + 2));
        const uint64x2_t r0 = vreinterpretq_u64_f64(vld1q_f64(right + i));
        const uint64x2_t r1 = vreinterpretq_u64_f64(vld1q_f64(right + i + 2));
        const uint64x2_t b0 = vorrq_u64(
            vceqq_u64(vandq_u64(l0, expMask), expMask),
            vceqq_u64(vandq_u64(l1, expMask), expMask));
        const uint64x2_t b1 = vorrq_u64(
            vceqq_u64(vandq_u64(r0, expMask), expMask),
            vceqq_u64(vandq_u64(r1, expMask), expMask));
        anyBad = vorrq_u64(anyBad, vorrq_u64(b0, b1));
    }
    if (__builtin_expect((vgetq_lane_u64(anyBad, 0) | vgetq_lane_u64(anyBad, 1)) == 0, 1)) {
        for (; i < n; ++i) {
            if (!std::isfinite(left[i])) left[i] = 0.0;
            if (!std::isfinite(right[i])) right[i] = 0.0;
        }
        return;
    }
    const float64x2_t zero = vdupq_n_f64(0.0);
    int j = 0;
    for (; j + 2 <= n; j += 2) {
        const float64x2_t vl = vld1q_f64(left + j);
        const float64x2_t vr = vld1q_f64(right + j);
        const uint64x2_t badL = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vl), expMask), expMask);
        const uint64x2_t badR = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(vr), expMask), expMask);
        vst1q_f64(left + j, vbslq_f64(badL, zero, vl));
        vst1q_f64(right + j, vbslq_f64(badR, zero, vr));
    }
    for (; j < n; ++j) {
        if (!std::isfinite(left[j])) left[j] = 0.0;
        if (!std::isfinite(right[j])) right[j] = 0.0;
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

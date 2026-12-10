#pragma once

#include "SpectrumFFT.h"

#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>
#include "QuantapPCMWord.hpp"

namespace quantapSpectrumGrid {

/// Same full-scale as `TapBlockGrid` / pack (`2^(bits-1)`).
inline double spectrumGridScale(int bits) {
    return bits <= 16 ? quantap::pcm::kInt16FullScale : quantap::pcm::kInt24FullScale;
}

inline double spectrumGridWordToFloat64(float x, double scale) {
    if (!std::isfinite(static_cast<double>(x))) {
        return 0.0;
    }
    const double lo = -scale;
    const double hi = scale - 1.0;
    double word = std::round(static_cast<double>(x) * scale);
    if (word < lo) word = lo;
    if (word > hi) word = hi;
    return word / scale;
}

/// Two float32 → grid float64. `vrnda` matches `std::round` (ties away from 0).
inline float64x2_t spectrumGridWordPairF64(float32x2_t x, double scale) {
    float64x2_t d = vcvt_f64_f32(x);
    const uint64x2_t isNan = veorq_u64(vceqq_f64(d, d), vdupq_n_u64(~0ULL));
    const uint64x2_t isInf = vceqq_f64(vabsq_f64(d), vdupq_n_f64(INFINITY));
    d = vbslq_f64(vorrq_u64(isNan, isInf), vdupq_n_f64(0.0), d);
    float64x2_t word = vrndaq_f64(vmulq_n_f64(d, scale));
    word = vmaxq_f64(word, vdupq_n_f64(-scale));
    word = vminq_f64(word, vdupq_n_f64(scale - 1.0));
    return vmulq_n_f64(word, 1.0 / scale);
}

/// Interleaved float32 → planar float64 grid. Bit-identical to per-sample
/// `spectrumGridWordToFloat64` (NEON float64 body).
inline void spectrumGridLoadPlanar(
    const float* interleaved,
    int frames,
    double scale,
    double* left,
    double* right) {
    int i = 0;
    for (; i + 2 <= frames; i += 2) {
        // L0 R0 L1 R1 → L0 L1 / R0 R1 via vuzp.
        float32x4_t lr = vld1q_f32(interleaved + i * 2);
        float32x2x2_t unzip = vuzp_f32(vget_low_f32(lr), vget_high_f32(lr));
        vst1q_f64(left + i, spectrumGridWordPairF64(unzip.val[0], scale));
        vst1q_f64(right + i, spectrumGridWordPairF64(unzip.val[1], scale));
    }
    for (; i < frames; ++i) {
        left[i] = spectrumGridWordToFloat64(interleaved[i * 2], scale);
        right[i] = spectrumGridWordToFloat64(interleaved[i * 2 + 1], scale);
    }
}

/// In-place interleaved grid quantize. Same AQ as the scalar word helper.
inline void spectrumGridQuantizeBody(float* interleaved, int count, double scale) {
    int i = 0;
    for (; i + 4 <= count; i += 4) {
        float32x4_t x = vld1q_f32(interleaved + i);
        float64x2_t lo = spectrumGridWordPairF64(vget_low_f32(x), scale);
        float64x2_t hi = spectrumGridWordPairF64(vget_high_f32(x), scale);
        float32x4_t out = vcombine_f32(vcvt_f32_f64(lo), vcvt_f32_f64(hi));
        vst1q_f32(interleaved + i, out);
    }
    for (; i < count; ++i) {
        interleaved[i] = static_cast<float>(
            spectrumGridWordToFloat64(interleaved[i], scale));
    }
}

/// Finite scrub after float→double widen (NaN/Inf → 0). Element-wise.
inline void spectrumScrubNonFinite(double* x, int n) {
    int i = 0;
    for (; i + 2 <= n; i += 2) {
        float64x2_t v = vld1q_f64(x + i);
        const uint64x2_t isNan = veorq_u64(vceqq_f64(v, v), vdupq_n_u64(~0ULL));
        const uint64x2_t isInf = vceqq_f64(vabsq_f64(v), vdupq_n_f64(INFINITY));
        v = vbslq_f64(vorrq_u64(isNan, isInf), vdupq_n_f64(0.0), v);
        vst1q_f64(x + i, v);
    }
    for (; i < n; ++i) {
        if (!std::isfinite(x[i])) {
            x[i] = 0.0;
        }
    }
}

} // namespace quantapSpectrumGrid
using namespace quantapSpectrumGrid;

#pragma once

#include "QuantapAtomic.h"

#include <algorithm>
#include <arm_neon.h>
#include <cmath>
#include <cstdint>

// Keep 1-pass NEON vld2q/vst2q instead of strided L+R vDSP pairs to cut L1/L2 traffic and RT jitter.
namespace quantap {
namespace stereo {

inline void deinterleaveFloatToPlanarDoubleNeon(
    const float* src, double* dstL, double* dstR, int frames) QUANTAP_RT {
    if (src == nullptr || dstL == nullptr || dstR == nullptr || frames <= 0) return;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float32x4x2_t s = vld2q_f32(src + static_cast<size_t>(i) * 2);
        vst1q_f64(dstL + i, vcvt_f64_f32(vget_low_f32(s.val[0])));
        vst1q_f64(dstL + i + 2, vcvt_high_f64_f32(s.val[0]));
        vst1q_f64(dstR + i, vcvt_f64_f32(vget_low_f32(s.val[1])));
        vst1q_f64(dstR + i + 2, vcvt_high_f64_f32(s.val[1]));
    }
    for (; i < frames; ++i) {
        dstL[i] = static_cast<double>(src[i * 2]);
        dstR[i] = static_cast<double>(src[i * 2 + 1]);
    }
}

inline void deinterleaveFloatToPlanarDoubleScrubNeon(
    const float* src, double* dstL, double* dstR, int frames) QUANTAP_RT {
    if (src == nullptr || dstL == nullptr || dstR == nullptr || frames <= 0) return;
    const uint32x4_t vExpMask = vdupq_n_u32(0x7F800000u);
    const float32x4_t vZero = vdupq_n_f32(0.0f);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float32x4x2_t s = vld2q_f32(src + static_cast<size_t>(i) * 2);
        const uint32x4_t nonFinL = vceqq_u32(vandq_u32(vreinterpretq_u32_f32(s.val[0]), vExpMask), vExpMask);
        const uint32x4_t nonFinR = vceqq_u32(vandq_u32(vreinterpretq_u32_f32(s.val[1]), vExpMask), vExpMask);
        const float32x4_t cleanL = vbslq_f32(nonFinL, vZero, s.val[0]);
        const float32x4_t cleanR = vbslq_f32(nonFinR, vZero, s.val[1]);
        vst1q_f64(dstL + i, vcvt_f64_f32(vget_low_f32(cleanL)));
        vst1q_f64(dstL + i + 2, vcvt_high_f64_f32(cleanL));
        vst1q_f64(dstR + i, vcvt_f64_f32(vget_low_f32(cleanR)));
        vst1q_f64(dstR + i + 2, vcvt_high_f64_f32(cleanR));
    }
    for (; i < frames; ++i) {
        const float l = src[i * 2];
        const float r = src[i * 2 + 1];
        dstL[i] = std::isfinite(l) ? static_cast<double>(l) : 0.0;
        dstR[i] = std::isfinite(r) ? static_cast<double>(r) : 0.0;
    }
}

inline void interleavePlanarDoubleToFloatNeon(
    const double* srcL, const double* srcR, float* dst, int frames) QUANTAP_RT {
    if (srcL == nullptr || srcR == nullptr || dst == nullptr || frames <= 0) return;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float32x4_t l = vcvt_high_f32_f64(vcvt_f32_f64(vld1q_f64(srcL + i)), vld1q_f64(srcL + i + 2));
        const float32x4_t r = vcvt_high_f32_f64(vcvt_f32_f64(vld1q_f64(srcR + i)), vld1q_f64(srcR + i + 2));
        const float32x4x2_t pair = {l, r};
        vst2q_f32(dst + static_cast<size_t>(i) * 2, pair);
    }
    for (; i < frames; ++i) {
        dst[i * 2] = static_cast<float>(srcL[i]);
        dst[i * 2 + 1] = static_cast<float>(srcR[i]);
    }
}

inline void scanStereoPeakFloatFiniteNeon(
    const float* interleaved, int frames, float& outL, float& outR) QUANTAP_RT {
    outL = 0.0f;
    outR = 0.0f;
    if (interleaved == nullptr || frames <= 0) return;
    float32x4_t maxL = vdupq_n_f32(0.0f);
    float32x4_t maxR = vdupq_n_f32(0.0f);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float32x4x2_t s = vld2q_f32(interleaved + static_cast<size_t>(i) * 2);
        maxL = vmaxnmq_f32(maxL, vabsq_f32(s.val[0]));
        maxR = vmaxnmq_f32(maxR, vabsq_f32(s.val[1]));
    }
    float peakL = vmaxnmvq_f32(maxL);
    float peakR = vmaxnmvq_f32(maxR);
    for (; i < frames; ++i) {
        const float al = std::fabs(interleaved[i * 2]);
        const float ar = std::fabs(interleaved[i * 2 + 1]);
        if (al > peakL) peakL = al;
        if (ar > peakR) peakR = ar;
    }
    if (!std::isfinite(peakL)) {
        peakL = 0.0f;
        for (int j = 0; j < frames; ++j) {
            const float x = interleaved[j * 2];
            if (std::isfinite(x)) {
                const float ax = std::fabs(x);
                if (ax > peakL) peakL = ax;
            }
        }
    }
    if (!std::isfinite(peakR)) {
        peakR = 0.0f;
        for (int j = 0; j < frames; ++j) {
            const float x = interleaved[j * 2 + 1];
            if (std::isfinite(x)) {
                const float ax = std::fabs(x);
                if (ax > peakR) peakR = ax;
            }
        }
    }
    outL = peakL > 0.0f ? peakL : 0.0f;
    outR = peakR > 0.0f ? peakR : 0.0f;
}

} // namespace stereo
} // namespace quantap

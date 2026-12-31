#pragma once

#include "PCMRateConverter.h"
#include "QuantapDither.hpp"
#include "QuantapPCMWord.hpp"

#include <arm_neon.h>
#include <cmath>
#include <cstdint>

#pragma clang fp contract(off)

// Widen the HP-TPDF dithered stereo pack without moving bits: draws stay
// left-then-right per frame, and each word is still round(x * scale + d)
// then clamp (vmul+vadd+vrnda, never FMA).

namespace quantap::dither_pack {

inline double finiteOrZero(double x) {
    return std::isfinite(x) ? x : 0.0;
}

template <bool RestoreExact, int OutBytes>
inline int32x2_t packPair(
    float64x2_t rawX,
    float64x2_t x,
    float64x2_t d,
    float64x2_t scale,
    float64x2_t minv,
    float64x2_t maxv,
    bool shiftLeft8) {
    const float64x2_t s = vmulq_f64(x, scale);
    float64x2_t y = vminq_f64(vmaxq_f64(vrndaq_f64(vaddq_f64(s, d)), minv), maxv);
    if constexpr (RestoreExact) {
        const float64x2_t vOne = vdupq_n_f64(1.0);
        const uint64x2_t inRange = vcleq_f64(vabsq_f64(rawX), vOne);
        const uint64x2_t exactMask = vandq_u64(inRange, vceqq_f64(s, vrndq_f64(s)));
        float64x2_t exactY = vminq_f64(vmaxq_f64(s, minv), maxv);
        if constexpr (OutBytes >= 3) {
            // +1.0f hits the 16-bit exact check (32767 << 8) before 24-bit clamping (8388607).
            if (OutBytes == 3 || shiftLeft8) {
                exactY = vbslq_f64(vceqq_f64(rawX, vOne), vdupq_n_f64(quantap::pcm::kInt16In24MaxD), exactY);
            }
        }
        y = vbslq_f64(exactMask, exactY, y);
    }
    int32x2_t w = vmovn_s64(vcvtq_s64_f64(y));
    if (shiftLeft8) {
        w = vshl_n_s32(w, 8);
    }
    return w;
}

inline void drawStereo(
    uint32_t& state, double& prevL, double& prevR, double& dL, double& dR) {
    dL = quantap::ditherHighPass(state, prevL);
    dR = quantap::ditherHighPass(state, prevR);
}

inline void writePair(int32_t left, int32_t right, int bytes, uint8_t*& p) {
    quantap::pcm::storeBytes(p, left, bytes);
    quantap::pcm::storeBytes(p + bytes, right, bytes);
    p += 2 * bytes;
}

template <typename Sample, int OutBytes, bool RestoreExact = false>
inline void packStridedFixed(
    uint32_t* state,
    double* prevL,
    double* prevR,
    const Sample* left,
    int leftStride,
    const Sample* right,
    int rightStride,
    int frames,
    const QuantapSRCGrid& grid,
    bool shiftLeft8,
    uint8_t* out) {
    const float64x2_t vScale = vdupq_n_f64(grid.scale);
    const float64x2_t vMin = vdupq_n_f64(grid.minValue);
    const float64x2_t vMax = vdupq_n_f64(grid.maxValue);
    uint8_t* p = out;
    const Sample* lp = left;
    const Sample* rp = right;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        double dL0 = 0, dR0 = 0, dL1 = 0, dR1 = 0, dL2 = 0, dR2 = 0, dL3 = 0, dR3 = 0;
        drawStereo(*state, *prevL, *prevR, dL0, dR0);
        drawStereo(*state, *prevL, *prevR, dL1, dR1);
        drawStereo(*state, *prevL, *prevR, dL2, dR2);
        drawStereo(*state, *prevL, *prevR, dL3, dR3);
        const double l0 = static_cast<double>(lp[0]);
        const double l1 = static_cast<double>(lp[leftStride]);
        const double l2 = static_cast<double>(lp[2 * leftStride]);
        const double l3 = static_cast<double>(lp[3 * leftStride]);
        const double r0 = static_cast<double>(rp[0]);
        const double r1 = static_cast<double>(rp[rightStride]);
        const double r2 = static_cast<double>(rp[2 * rightStride]);
        const double r3 = static_cast<double>(rp[3 * rightStride]);
        const int32x2_t wL01 = packPair<RestoreExact, OutBytes>(
            float64x2_t{l0, l1}, float64x2_t{finiteOrZero(l0), finiteOrZero(l1)},
            float64x2_t{dL0, dL1}, vScale, vMin, vMax, shiftLeft8);
        const int32x2_t wL23 = packPair<RestoreExact, OutBytes>(
            float64x2_t{l2, l3}, float64x2_t{finiteOrZero(l2), finiteOrZero(l3)},
            float64x2_t{dL2, dL3}, vScale, vMin, vMax, shiftLeft8);
        const int32x2_t wR01 = packPair<RestoreExact, OutBytes>(
            float64x2_t{r0, r1}, float64x2_t{finiteOrZero(r0), finiteOrZero(r1)},
            float64x2_t{dR0, dR1}, vScale, vMin, vMax, shiftLeft8);
        const int32x2_t wR23 = packPair<RestoreExact, OutBytes>(
            float64x2_t{r2, r3}, float64x2_t{finiteOrZero(r2), finiteOrZero(r3)},
            float64x2_t{dR2, dR3}, vScale, vMin, vMax, shiftLeft8);
        const int32x4_t wL = vcombine_s32(wL01, wL23);
        const int32x4_t wR = vcombine_s32(wR01, wR23);
        if constexpr (OutBytes == 2) {
            const int16x4x2_t z = vzip_s16(vmovn_s32(wL), vmovn_s32(wR));
            vst1q_u8(p, vreinterpretq_u8_s16(vcombine_s16(z.val[0], z.val[1])));
        } else if constexpr (OutBytes == 3) {
            alignas(16) constexpr uint8_t idxLo[16] = {
                0, 1, 2, 16, 17, 18, 4, 5, 6, 20, 21, 22, 8, 9, 10, 24};
            alignas(8) constexpr uint8_t idxHi[8] = {25, 26, 12, 13, 14, 28, 29, 30};
            const uint8x16x2_t tbl = {{vreinterpretq_u8_s32(wL), vreinterpretq_u8_s32(wR)}};
            vst1q_u8(p, vqtbl2q_u8(tbl, vld1q_u8(idxLo)));
            vst1_u8(p + 16, vqtbl2_u8(tbl, vld1_u8(idxHi)));
        } else {
            vst1q_u8(p, vreinterpretq_u8_s32(vzip1q_s32(wL, wR)));
            vst1q_u8(p + 16, vreinterpretq_u8_s32(vzip2q_s32(wL, wR)));
        }
        p += 8 * OutBytes;
        lp += 4 * leftStride;
        rp += 4 * rightStride;
    }
    for (; i + 2 <= frames; i += 2) {
        double dL0 = 0, dR0 = 0, dL1 = 0, dR1 = 0;
        drawStereo(*state, *prevL, *prevR, dL0, dR0);
        drawStereo(*state, *prevL, *prevR, dL1, dR1);
        const double l0 = static_cast<double>(lp[0]);
        const double l1 = static_cast<double>(lp[leftStride]);
        const double r0 = static_cast<double>(rp[0]);
        const double r1 = static_cast<double>(rp[rightStride]);
        const int32x2_t wL = packPair<RestoreExact, OutBytes>(
            float64x2_t{l0, l1},
            float64x2_t{finiteOrZero(l0), finiteOrZero(l1)},
            float64x2_t{dL0, dL1},
            vScale,
            vMin,
            vMax,
            shiftLeft8);
        const int32x2_t wR = packPair<RestoreExact, OutBytes>(
            float64x2_t{r0, r1},
            float64x2_t{finiteOrZero(r0), finiteOrZero(r1)},
            float64x2_t{dR0, dR1},
            vScale,
            vMin,
            vMax,
            shiftLeft8);
        writePair(vget_lane_s32(wL, 0), vget_lane_s32(wR, 0), OutBytes, p);
        writePair(vget_lane_s32(wL, 1), vget_lane_s32(wR, 1), OutBytes, p);
        lp += 2 * leftStride;
        rp += 2 * rightStride;
    }
    if (i < frames) {
        double dL = 0, dR = 0;
        drawStereo(*state, *prevL, *prevR, dL, dR);
        const double l0 = static_cast<double>(lp[0]);
        const double r0 = static_cast<double>(rp[0]);
        const int32x2_t w = packPair<RestoreExact, OutBytes>(
            float64x2_t{l0, r0},
            float64x2_t{finiteOrZero(l0), finiteOrZero(r0)},
            float64x2_t{dL, dR},
            vScale,
            vMin,
            vMax,
            shiftLeft8);
        writePair(vget_lane_s32(w, 0), vget_lane_s32(w, 1), OutBytes, p);
    }
}

template <typename Sample, bool RestoreExact = false>
inline void packStrided(
    uint32_t* state,
    double* prevL,
    double* prevR,
    const Sample* left,
    int leftStride,
    const Sample* right,
    int rightStride,
    int frames,
    const QuantapSRCGrid& grid,
    int outBytes,
    bool shiftLeft8,
    uint8_t* out) {
    if (state == nullptr || prevL == nullptr || prevR == nullptr || left == nullptr ||
        right == nullptr || out == nullptr || frames <= 0 || leftStride <= 0 ||
        rightStride <= 0 || outBytes < 2) {
        return;
    }
    switch (outBytes) {
    case 2:
        packStridedFixed<Sample, 2, RestoreExact>(state, prevL, prevR, left, leftStride, right, rightStride, frames, grid, shiftLeft8, out);
        break;
    case 3:
        packStridedFixed<Sample, 3, RestoreExact>(state, prevL, prevR, left, leftStride, right, rightStride, frames, grid, shiftLeft8, out);
        break;
    default:
        packStridedFixed<Sample, 4, RestoreExact>(state, prevL, prevR, left, leftStride, right, rightStride, frames, grid, shiftLeft8, out);
        break;
    }
}

inline void packStridedFloat(
    uint32_t* state,
    double* prevL,
    double* prevR,
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    const QuantapSRCGrid& grid,
    int outBytes,
    bool shiftLeft8,
    uint8_t* out,
    bool restoreExact = false) {
    if (restoreExact) {
        packStrided<float, true>(state, prevL, prevR, left, leftStride, right, rightStride, frames, grid, outBytes, shiftLeft8, out);
    } else {
        packStrided<float, false>(state, prevL, prevR, left, leftStride, right, rightStride, frames, grid, outBytes, shiftLeft8, out);
    }
}

inline void packInterleavedDouble(
    uint32_t* state,
    double* prevL,
    double* prevR,
    const double* interleaved,
    int frames,
    const QuantapSRCGrid& grid,
    uint8_t* out) {
    if (interleaved == nullptr) return;
    packStrided<double>(state, prevL, prevR, interleaved, 2, interleaved + 1, 2, frames, grid, grid.bytes, false, out);
}

} // namespace quantap::dither_pack

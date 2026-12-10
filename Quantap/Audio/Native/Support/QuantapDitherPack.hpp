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

inline int32x2_t packPair(
    float64x2_t x,
    float64x2_t d,
    float64x2_t scale,
    float64x2_t minv,
    float64x2_t maxv,
    bool shiftLeft8) {
    const float64x2_t y = vminq_f64(
        vmaxq_f64(vrndaq_f64(vaddq_f64(vmulq_f64(x, scale), d)), minv), maxv);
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

template <int OutBytes>
inline void packStridedFloatFixed(
    uint32_t* state,
    double* prevL,
    double* prevR,
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames,
    QuantapSRCGrid grid,
    bool shiftLeft8,
    uint8_t* out) {
    const float64x2_t vScale = vdupq_n_f64(grid.scale);
    const float64x2_t vMin = vdupq_n_f64(grid.minValue);
    const float64x2_t vMax = vdupq_n_f64(grid.maxValue);
    uint8_t* p = out;
    const float* lp = left;
    const float* rp = right;
    int i = 0;
    for (; i + 2 <= frames; i += 2) {
        double dL0 = 0, dR0 = 0, dL1 = 0, dR1 = 0;
        drawStereo(*state, *prevL, *prevR, dL0, dR0);
        drawStereo(*state, *prevL, *prevR, dL1, dR1);
        const int32x2_t wL = packPair(
            vsetq_lane_f64(finiteOrZero(static_cast<double>(lp[leftStride])),
                           vdupq_n_f64(finiteOrZero(static_cast<double>(lp[0]))), 1),
            vsetq_lane_f64(dL1, vdupq_n_f64(dL0), 1),
            vScale,
            vMin,
            vMax,
            shiftLeft8);
        const int32x2_t wR = packPair(
            vsetq_lane_f64(finiteOrZero(static_cast<double>(rp[rightStride])),
                           vdupq_n_f64(finiteOrZero(static_cast<double>(rp[0]))), 1),
            vsetq_lane_f64(dR1, vdupq_n_f64(dR0), 1),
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
        const int32x2_t w = packPair(
            vsetq_lane_f64(finiteOrZero(static_cast<double>(rp[0])),
                           vdupq_n_f64(finiteOrZero(static_cast<double>(lp[0]))), 1),
            vsetq_lane_f64(dR, vdupq_n_f64(dL), 1),
            vScale,
            vMin,
            vMax,
            shiftLeft8);
        writePair(vget_lane_s32(w, 0), vget_lane_s32(w, 1), OutBytes, p);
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
    uint8_t* out) {
    if (state == nullptr || prevL == nullptr || prevR == nullptr || left == nullptr ||
        right == nullptr || out == nullptr || frames <= 0 || leftStride <= 0 ||
        rightStride <= 0 || outBytes < 2) {
        return;
    }
    switch (outBytes) {
    case 2:
        packStridedFloatFixed<2>(state, prevL, prevR, left, leftStride, right, rightStride, frames, grid, shiftLeft8, out);
        break;
    case 3:
        packStridedFloatFixed<3>(state, prevL, prevR, left, leftStride, right, rightStride, frames, grid, shiftLeft8, out);
        break;
    default:
        packStridedFloatFixed<4>(state, prevL, prevR, left, leftStride, right, rightStride, frames, grid, shiftLeft8, out);
        break;
    }
}

inline void packInterleavedDouble(
    uint32_t* state,
    double* prevL,
    double* prevR,
    const double* interleaved,
    int frames,
    QuantapSRCGrid grid,
    uint8_t* out) {
    if (state == nullptr || prevL == nullptr || prevR == nullptr || interleaved == nullptr ||
        out == nullptr || frames <= 0 || grid.bytes < 2) {
        return;
    }
    const float64x2_t vScale = vdupq_n_f64(grid.scale);
    const float64x2_t vMin = vdupq_n_f64(grid.minValue);
    const float64x2_t vMax = vdupq_n_f64(grid.maxValue);
    uint8_t* p = out;
    const double* s = interleaved;
    int i = 0;
    for (; i + 2 <= frames; i += 2) {
        double dL0 = 0, dR0 = 0, dL1 = 0, dR1 = 0;
        drawStereo(*state, *prevL, *prevR, dL0, dR0);
        drawStereo(*state, *prevL, *prevR, dL1, dR1);
        const int32x2_t wL = packPair(
            vsetq_lane_f64(finiteOrZero(s[2]), vdupq_n_f64(finiteOrZero(s[0])), 1),
            vsetq_lane_f64(dL1, vdupq_n_f64(dL0), 1),
            vScale,
            vMin,
            vMax,
            false);
        const int32x2_t wR = packPair(
            vsetq_lane_f64(finiteOrZero(s[3]), vdupq_n_f64(finiteOrZero(s[1])), 1),
            vsetq_lane_f64(dR1, vdupq_n_f64(dR0), 1),
            vScale,
            vMin,
            vMax,
            false);
        writePair(vget_lane_s32(wL, 0), vget_lane_s32(wR, 0), grid.bytes, p);
        writePair(vget_lane_s32(wL, 1), vget_lane_s32(wR, 1), grid.bytes, p);
        s += 4;
    }
    if (i < frames) {
        double dL = 0, dR = 0;
        drawStereo(*state, *prevL, *prevR, dL, dR);
        const int32x2_t w = packPair(
            vsetq_lane_f64(finiteOrZero(s[1]), vdupq_n_f64(finiteOrZero(s[0])), 1),
            vsetq_lane_f64(dR, vdupq_n_f64(dL), 1),
            vScale,
            vMin,
            vMax,
            false);
        writePair(vget_lane_s32(w, 0), vget_lane_s32(w, 1), grid.bytes, p);
    }
}

} // namespace quantap::dither_pack

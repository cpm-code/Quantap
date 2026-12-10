#pragma once

// Int24 source peaks for ablPeaks. Four frames, then the existing one-sample
// tail. The float is fabs((float)leftJustified / 2^31), the same value as
// considerWord on loadPCMWord of a 3-byte word.

#include "QuantapStereoInt24.hpp"

#include <arm_neon.h>
#include "QuantapPCMWord.hpp"

namespace tap_abl_int24 {

inline void noteLJ(float& peak, int32x4_t lj) {
    const float32x4_t mag = vabsq_f32(vmulq_n_f32(vcvtq_f32_s32(lj), quantap::pcm::kInt32UnitF));
    const float m = vmaxvq_f32(mag);
    if (m > peak) peak = m;
}

/// Planar, or interleaved mono (both pointers are the same buffer). Returns
/// how many frames the wide walk consumed.
inline int planarBody(const uint8_t* left, const uint8_t* right, int frames, float& peakL, float& peakR) {
    if (left == nullptr || right == nullptr) return 0;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        noteLJ(peakL, vshlq_n_s32(loadPlanarInt24x4(left + i * 3), 8));
        noteLJ(peakR, vshlq_n_s32(loadPlanarInt24x4(right + i * 3), 8));
    }
    return i;
}

/// Interleaved stereo, 6 bytes a frame. Returns how many frames the wide walk consumed.
inline int interleavedStereoBody(const uint8_t* packed, int frames, float& peakL, float& peakR) {
    if (packed == nullptr) return 0;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + i * 6);
        noteLJ(peakL, vshlq_n_s32(z.left, 8));
        noteLJ(peakR, vshlq_n_s32(z.right, 8));
    }
    return i;
}

} // namespace tap_abl_int24

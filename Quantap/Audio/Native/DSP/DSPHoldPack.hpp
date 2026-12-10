#pragma once

#include "DSPQuantizerInternal.hpp"
#include "QuantapStereoInt24.hpp"

#include <arm_neon.h>
#include "QuantapPCMWord.hpp"

inline int32_t recoverInt24(float f) {
    if (std::isnan(f)) {
        return 0;
    }
    const float scaled = f * quantap::pcm::kInt24FullScaleF;
    if (scaled <= -quantap::pcm::kInt24FullScaleF) {
        return quantap::pcm::kInt24Min;
    }
    if (scaled >= static_cast<float>(quantap::pcm::kInt24Max)) {
        return quantap::pcm::kInt24Max;
    }
    return static_cast<int32_t>(std::nearbyintf(scaled));
}

inline float foldPeak(float peak, float sample) {
    const float a = std::fabs(sample);
    return (a < peak) ? peak : a;
}

/// Same words as `recoverInt24` on each lane. NaN is 0. The clamp is applied
/// before the round, matching the scalar compares.
inline int32x4_t recoverInt24x4(float32x4_t f) {
    const uint32x4_t nan = vmvnq_u32(vceqq_f32(f, f));
    const float32x4_t scaled = vmulq_n_f32(f, quantap::pcm::kInt24FullScaleF);
    const uint32x4_t under = vcleq_f32(scaled, vdupq_n_f32(-quantap::pcm::kInt24FullScaleF));
    const uint32x4_t over = vcgeq_f32(scaled, vdupq_n_f32(static_cast<float>(quantap::pcm::kInt24Max)));
    const int32x4_t rounded = vcvtq_s32_f32(vrndnq_f32(scaled));
    int32x4_t result = vbslq_s32(under, vdupq_n_s32(quantap::pcm::kInt24Min), rounded);
    result = vbslq_s32(over, vdupq_n_s32(quantap::pcm::kInt24Max), result);
    result = vbslq_s32(nan, vdupq_n_s32(0), result);
    return result;
}

inline void packHoldWideCopies(int32_t wordL, int32_t wordR, int copies, uint8_t*& p) {
    int k = 0;
    if (copies >= 4) {
        int32x4x2_t z;
        z.val[0] = vdupq_n_s32(wordL);
        z.val[1] = vdupq_n_s32(wordR);
        for (; k + 4 <= copies; k += 4) {
            vst2q_s32(reinterpret_cast<int32_t*>(p), z);
            p += 32;
        }
    }
    if (k + 2 <= copies) {
        int32x2x2_t z;
        z.val[0] = vdup_n_s32(wordL);
        z.val[1] = vdup_n_s32(wordR);
        vst2_s32(reinterpret_cast<int32_t*>(p), z);
        p += 16;
        k += 2;
    }
    for (; k < copies; ++k) {
        packInt32LE(wordL, p);
        p += 4;
        packInt32LE(wordR, p);
        p += 4;
    }
}

inline void packHoldInt24Copies(int32_t wordL, int32_t wordR, int copies, uint8_t*& p) {
    int k = 0;
    if (copies >= 4) {
        const uint32x4_t mask = vdupq_n_u32(0x00FFFFFFu);
        const uint32x4_t l = vandq_u32(vreinterpretq_u32_s32(vdupq_n_s32(wordL)), mask);
        const uint32x4_t r = vandq_u32(vreinterpretq_u32_s32(vdupq_n_s32(wordR)), mask);
        for (; k + 4 <= copies; k += 4) {
            storeStereoInt24x4(p, l, r);
            p += 24;
        }
    }
    for (; k < copies; ++k) {
        packInt24LE(wordL, p);
        p += 3;
        packInt24LE(wordR, p);
        p += 3;
    }
}

inline void packHoldFourOnce(const float* interleaved, bool wide, uint8_t*& p, float* peakL, float* peakR) {
    const float32x4x2_t z = vld2q_f32(interleaved);
    alignas(16) float left[4];
    alignas(16) float right[4];
    vst1q_f32(left, z.val[0]);
    vst1q_f32(right, z.val[1]);
    for (int j = 0; j < 4; ++j) {
        *peakL = foldPeak(*peakL, left[j]);
        *peakR = foldPeak(*peakR, right[j]);
    }
    const int32x4_t l24 = recoverInt24x4(z.val[0]);
    const int32x4_t r24 = recoverInt24x4(z.val[1]);
    if (wide) {
        uint32x4x2_t o;
        o.val[0] = vshlq_n_u32(vreinterpretq_u32_s32(l24), 8);
        o.val[1] = vshlq_n_u32(vreinterpretq_u32_s32(r24), 8);
        vst2q_u32(reinterpret_cast<uint32_t*>(p), o);
        p += 32;
        return;
    }
    const uint32x4_t mask = vdupq_n_u32(0x00FFFFFFu);
    storeStereoInt24x4(
        p,
        vandq_u32(vreinterpretq_u32_s32(l24), mask),
        vandq_u32(vreinterpretq_u32_s32(r24), mask));
    p += 24;
}

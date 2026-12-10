#pragma once

#include "AudioDeadlineShared.h"

#include <arm_neon.h>
#include <cstring>
#include "QuantapPCMWord.hpp"

/// Reads exactly 24 bytes (no over-read past buffer end).
struct QuantapStereoInt24x4 {
    int32x4_t left;
    int32x4_t right;
};

inline QuantapStereoInt24x4 loadStereoInt24x4(const uint8_t* s) {
    alignas(16) constexpr uint8_t leftIdx[16] = {
        0, 1, 2, 0xFF, 6, 7, 8, 0xFF, 12, 13, 14, 0xFF, 18, 19, 20, 0xFF};
    alignas(16) constexpr uint8_t rightIdx[16] = {
        3, 4, 5, 0xFF, 9, 10, 11, 0xFF, 15, 16, 17, 0xFF, 21, 22, 23, 0xFF};
    const uint8x16_t lo = vld1q_u8(s);
    const uint8x16_t hi = vcombine_u8(vld1_u8(s + 16), vdup_n_u8(0));
    uint8x16x2_t table;
    table.val[0] = lo;
    table.val[1] = hi;
    const int32x4_t left = vreinterpretq_s32_u8(vqtbl2q_u8(table, vld1q_u8(leftIdx)));
    const int32x4_t right = vreinterpretq_s32_u8(vqtbl2q_u8(table, vld1q_u8(rightIdx)));
    QuantapStereoInt24x4 out;
    out.left = vshrq_n_s32(vshlq_n_s32(left, 8), 8);
    out.right = vshrq_n_s32(vshlq_n_s32(right, 8), 8);
    return out;
}

/// Reads exactly 12 bytes (no over-read past buffer end).
inline int32x4_t loadPlanarInt24x4(const uint8_t* s) {
    alignas(16) uint8_t tmp[16] = {};
    std::memcpy(tmp, s, 12);
    alignas(16) constexpr uint8_t idx[16] = {
        0, 1, 2, 0xFF, 3, 4, 5, 0xFF, 6, 7, 8, 0xFF, 9, 10, 11, 0xFF};
    const int32x4_t words = vreinterpretq_s32_u8(vqtbl1q_u8(vld1q_u8(tmp), vld1q_u8(idx)));
    return vshrq_n_s32(vshlq_n_s32(words, 8), 8);
}

inline void storeStereoInt24x4(uint8_t* p, uint32x4_t left, uint32x4_t right) {
    alignas(16) constexpr uint8_t idxLo[16] = {
        0,
        1,
        2,
        16,
        17,
        18,
        4,
        5,
        6,
        20,
        21,
        22,
        8,
        9,
        10,
        24,
    };
    alignas(8) constexpr uint8_t idxHi[8] = {
        25,
        26,
        12,
        13,
        14,
        28,
        29,
        30,
    };
    const uint8x16x2_t tbl = {{vreinterpretq_u8_u32(left), vreinterpretq_u8_u32(right)}};
    vst1q_u8(p, vqtbl2q_u8(tbl, vld1q_u8(idxLo)));
    vst1_u8(p + 16, vqtbl2_u8(tbl, vld1_u8(idxHi)));
}

inline void storePlanarInt24x4(uint8_t* dest, int32x4_t words) {
    alignas(16) constexpr uint8_t packIdx[16] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 0, 0, 0, 0};
    const uint32x4_t masked = vandq_u32(vreinterpretq_u32_s32(words), vdupq_n_u32(0x00FFFFFFu));
    const uint8x16_t packed = vqtbl1q_u8(vreinterpretq_u8_u32(masked), vld1q_u8(packIdx));
    alignas(16) uint8_t tmp[16];
    vst1q_u8(tmp, packed);
    std::memcpy(dest, tmp, 12);
}

inline int32_t absPeakS32x4(int32x4_t words) {
    return vmaxvq_s32(vqabsq_s32(words));
}

inline float peakOfInt24x4(int32x4_t words) {
    const float32x4_t scaled = vmulq_n_f32(vcvtq_f32_s32(vqabsq_s32(words)), quantap::pcm::kInt24UnitF);
    return vmaxvq_f32(scaled);
}

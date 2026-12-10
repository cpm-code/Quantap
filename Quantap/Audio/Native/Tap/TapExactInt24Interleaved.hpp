#pragma once

#include "QuantapStereoInt24.hpp"
#include "TapExactInt24Word.hpp"

#include <algorithm>
#include <arm_neon.h>

inline int32x4_t exactInt24FromContainer4(int32x4_t words, bool high) {
    if (high) return vshrq_n_s32(words, 8);
    return vshrq_n_s32(vshlq_n_s32(words, 8), 8);
}

inline void storeExactInt32Shift4(uint8_t* dest, int32x4_t left, int32x4_t right) {
    uint32x4x2_t o;
    o.val[0] = vshlq_n_u32(vreinterpretq_u32_s32(left), 8);
    o.val[1] = vshlq_n_u32(vreinterpretq_u32_s32(right), 8);
    vst2q_u32(reinterpret_cast<uint32_t*>(dest), o);
}

/// Interleaved exact int24 re-place (3→4, or a 4-byte container into a 3- or
/// 4-byte pipe). Same bytes and peaks as one frame at a time. More than two
/// channels stays on that walk. A 3-byte source copied into a 3-byte pipe is
/// not this function.
inline void packExactInterleavedInt24Replace(
    const uint8_t* base,
    int srcCh,
    int cont,
    bool high,
    int frames,
    int outBPS,
    uint8_t* out,
    float* peakL,
    float* peakR) {
    const int inStride = cont * srcCh;
    const int outStride = outBPS * 2;
    int i = 0;
    if (srcCh == 2 && cont == 3 && outBPS == 4) {
        for (; i + 4 <= frames; i += 4) {
            const QuantapStereoInt24x4 z = loadStereoInt24x4(base + i * 6);
            *peakL = std::max(*peakL, peakOfInt24x4(z.left));
            *peakR = std::max(*peakR, peakOfInt24x4(z.right));
            storeExactInt32Shift4(out + i * 8, z.left, z.right);
        }
    } else if (srcCh == 2 && cont == 4 && outBPS == 4) {
        for (; i + 4 <= frames; i += 4) {
            const int32x4x2_t z = vld2q_s32(reinterpret_cast<const int32_t*>(base + i * 8));
            const int32x4_t l = exactInt24FromContainer4(z.val[0], high);
            const int32x4_t r = exactInt24FromContainer4(z.val[1], high);
            *peakL = std::max(*peakL, peakOfInt24x4(l));
            *peakR = std::max(*peakR, peakOfInt24x4(r));
            storeExactInt32Shift4(out + i * 8, l, r);
        }
    } else if (srcCh == 2 && outBPS == 3) {
        const uint32x4_t mask = vdupq_n_u32(0x00FFFFFFu);
        for (; i + 4 <= frames; i += 4) {
            int32x4_t l;
            int32x4_t r;
            if (cont == 3) {
                const QuantapStereoInt24x4 z = loadStereoInt24x4(base + i * 6);
                l = z.left;
                r = z.right;
            } else {
                const int32x4x2_t z = vld2q_s32(reinterpret_cast<const int32_t*>(base + i * 8));
                l = exactInt24FromContainer4(z.val[0], high);
                r = exactInt24FromContainer4(z.val[1], high);
            }
            *peakL = std::max(*peakL, peakOfInt24x4(l));
            *peakR = std::max(*peakR, peakOfInt24x4(r));
            storeStereoInt24x4(
                out + i * 6,
                vandq_u32(vreinterpretq_u32_s32(l), mask),
                vandq_u32(vreinterpretq_u32_s32(r), mask));
        }
    }
    for (; i < frames; i++) {
        const uint8_t* s = base + i * inStride;
        const int32_t lv = loadInt24Word(s, cont, high);
        const int32_t rv = loadInt24Word(s + cont, cont, high);
        *peakL = std::max(*peakL, peakOfInt24(lv));
        *peakR = std::max(*peakR, peakOfInt24(rv));
        uint8_t* d = out + i * outStride;
        storeInt24Pipe(lv, outBPS, d);
        storeInt24Pipe(rv, outBPS, d + outBPS);
    }
}

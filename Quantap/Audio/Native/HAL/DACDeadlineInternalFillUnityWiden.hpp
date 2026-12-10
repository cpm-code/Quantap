#pragma once

#include "DACDeadlineInternal.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoInt24.hpp"
#include <arm_neon.h>

namespace fill_unity_widen {

template <typename WritePair>
inline bool widenPipe16(
    const uint8_t* packed,
    int got,
    int shift,
    int32_t& peakL,
    int32_t& peakR,
    WritePair&& writePair) {
    const auto* src = reinterpret_cast<const int16_t*>(packed);
    alignas(16) uint32_t wl[8];
    alignas(16) uint32_t wr[8];
    int i = 0;
    for (; i + 8 <= got; i += 8) {
        int16x8x2_t z = vld2q_s16(src + i * 2);
        uint16x8_t Lu = vreinterpretq_u16_s16(z.val[0]);
        uint16x8_t Ru = vreinterpretq_u16_s16(z.val[1]);
        if (shift == 8) {
            vst1q_u32(wl, vshlq_n_u32(vmovl_u16(vget_low_u16(Lu)), 8));
            vst1q_u32(wl + 4, vshlq_n_u32(vmovl_u16(vget_high_u16(Lu)), 8));
            vst1q_u32(wr, vshlq_n_u32(vmovl_u16(vget_low_u16(Ru)), 8));
            vst1q_u32(wr + 4, vshlq_n_u32(vmovl_u16(vget_high_u16(Ru)), 8));
        } else {
            vst1q_u32(wl, vshlq_n_u32(vmovl_u16(vget_low_u16(Lu)), 16));
            vst1q_u32(wl + 4, vshlq_n_u32(vmovl_u16(vget_high_u16(Lu)), 16));
            vst1q_u32(wr, vshlq_n_u32(vmovl_u16(vget_low_u16(Ru)), 16));
            vst1q_u32(wr + 4, vshlq_n_u32(vmovl_u16(vget_high_u16(Ru)), 16));
        }
        int32x4_t a0 = vabsq_s32(vmovl_s16(vget_low_s16(z.val[0])));
        int32x4_t a1 = vabsq_s32(vmovl_s16(vget_high_s16(z.val[0])));
        int32x4_t b0 = vabsq_s32(vmovl_s16(vget_low_s16(z.val[1])));
        int32x4_t b1 = vabsq_s32(vmovl_s16(vget_high_s16(z.val[1])));
        peakL = std::max(peakL, vmaxvq_s32(vmaxq_s32(a0, a1)));
        peakR = std::max(peakR, vmaxvq_s32(vmaxq_s32(b0, b1)));
        for (int k = 0; k < 8; k++) {
            writePair(i + k, (int32_t)wl[k], (int32_t)wr[k]);
        }
    }
    for (; i < got; i++) {
        const int16_t lv = src[i * 2];
        const int16_t rv = src[i * 2 + 1];
        peakL = std::max(peakL, magnitude((int32_t)lv));
        peakR = std::max(peakR, magnitude((int32_t)rv));
        writePair(i, (int32_t)((uint32_t)(uint16_t)lv << shift), (int32_t)((uint32_t)(uint16_t)rv << shift));
    }
    return true;
}

inline bool tryUnityWidenPipe16Planar(
    const uint8_t* packed,
    uint8_t* left,
    uint8_t* right,
    int got,
    int containerBytes,
    int shift,
    int32_t& peakL,
    int32_t& peakR) {
    return widenPipe16(packed, got, shift, peakL, peakR, [&](int i, int32_t lw, int32_t rw) {
        writeWordBytes(lw, left + i * containerBytes, containerBytes);
        writeWordBytes(rw, right + i * containerBytes, containerBytes);
    });
}

inline bool tryUnityWidenPipe16Interleaved(
    const uint8_t* packed,
    uint8_t* interleaved,
    int got,
    int containerBytes,
    int shift,
    int32_t& peakL,
    int32_t& peakR) {
    const int stride = containerBytes * 2;
    return widenPipe16(packed, got, shift, peakL, peakR, [&](int i, int32_t lw, int32_t rw) {
        uint8_t* frame = interleaved + i * stride;
        writeWordBytes(lw, frame, containerBytes);
        writeWordBytes(rw, frame + containerBytes, containerBytes);
    });
}

template <typename WriteBlock>
inline bool widenPipe24(
    const uint8_t* packed,
    int got,
    bool shift8,
    int32_t& peakL,
    int32_t& peakR,
    WriteBlock&& writeBlock) {
    int i = 0;
    for (; i + 4 <= got; i += 4) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + i * 6);
        alignas(16) int32_t lw[4];
        alignas(16) int32_t rw[4];
        int32x4_t l = z.left;
        int32x4_t r = z.right;
        peakL = std::max(peakL, absPeakS32x4(l));
        peakR = std::max(peakR, absPeakS32x4(r));
        if (shift8) {
            l = vshlq_n_s32(l, 8);
            r = vshlq_n_s32(r, 8);
        }
        vst1q_s32(lw, l);
        vst1q_s32(rw, r);
        writeBlock(i, lw, rw);
    }
    for (; i < got; i++) {
        int32_t lv = sampleWord(packed, i, 0, 3);
        int32_t rv = sampleWord(packed, i, 1, 3);
        peakL = std::max(peakL, magnitude(lv));
        peakR = std::max(peakR, magnitude(rv));
        if (shift8) {
            lv = (int32_t)((uint32_t)lv << 8);
            rv = (int32_t)((uint32_t)rv << 8);
        }
        alignas(16) int32_t lw[4] = {lv, 0, 0, 0};
        alignas(16) int32_t rw[4] = {rv, 0, 0, 0};
        writeBlock(i, lw, rw);
    }
    return true;
}

inline bool tryUnityWidenPipe24Planar(
    const uint8_t* packed,
    uint8_t* left,
    uint8_t* right,
    int got,
    bool shift8,
    int32_t& peakL,
    int32_t& peakR) {
    auto* L = reinterpret_cast<int32_t*>(left);
    auto* R = reinterpret_cast<int32_t*>(right);
    return widenPipe24(packed, got, shift8, peakL, peakR, [&](int i, int32_t* lw, int32_t* rw) {
        if (i + 4 <= got) {
            vst1q_s32(L + i, vld1q_s32(lw));
            vst1q_s32(R + i, vld1q_s32(rw));
        } else {
            L[i] = lw[0];
            R[i] = rw[0];
        }
    });
}

inline bool tryUnityWidenPipe24Interleaved(
    const uint8_t* packed,
    uint8_t* interleaved,
    int got,
    bool shift8,
    int32_t& peakL,
    int32_t& peakR) {
    auto* dst = reinterpret_cast<int32_t*>(interleaved);
    return widenPipe24(packed, got, shift8, peakL, peakR, [&](int i, int32_t* lw, int32_t* rw) {
        if (i + 4 <= got) {
            int32x4x2_t z;
            z.val[0] = vld1q_s32(lw);
            z.val[1] = vld1q_s32(rw);
            vst2q_s32(dst + i * 2, z);
        } else {
            dst[i * 2] = lw[0];
            dst[i * 2 + 1] = rw[0];
        }
    });
}

} // namespace fill_unity_widen

using fill_unity_widen::tryUnityWidenPipe16Interleaved;
using fill_unity_widen::tryUnityWidenPipe16Planar;
using fill_unity_widen::tryUnityWidenPipe24Interleaved;
using fill_unity_widen::tryUnityWidenPipe24Planar;

namespace fill_float_const {

/// Constant-gain int→float: same `(float)((double)w * scale)` as the scalar tail.
inline float32x2_t scaleWordsF64(int32_t a, int32_t b, double scale) {
    alignas(8) int32_t pair[2] = {a, b};
    float64x2_t d = vcvtq_f64_s64(vmovl_s32(vld1_s32(pair)));
    d = vmulq_n_f64(d, scale);
    return vcvt_f32_f64(d);
}

inline int32_t loadPipe24(const uint8_t* packed, int frame, int channel) {
    return quantap::pcm::loadNative(packed + (frame * 2 + channel) * 3, 3);
}

inline void note16(int16x8_t v, int32_t& peak) {
    int32x4_t lo = vabsq_s32(vmovl_s16(vget_low_s16(v)));
    int32x4_t hi = vabsq_s32(vmovl_s16(vget_high_s16(v)));
    peak = std::max(peak, vmaxvq_s32(vmaxq_s32(lo, hi)));
}

inline void note32(int32x4_t v, int32_t& peak) {
    peak = std::max(peak, vmaxvq_s32(vqabsq_s32(v)));
}

/// One pass: planar float stores and pipe peaks. Peaks use `magnitude` (INT32_MIN → INT32_MAX).
inline void convertPlanar(
    float* left, float* right, const uint8_t* packed, int got, int pipeBPS, double scale, int32_t& peakL, int32_t& peakR) {
    int i = 0;
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        for (; i + 8 <= got; i += 8) {
            int16x8x2_t z = vld2q_s16(src + i * 2);
            note16(z.val[0], peakL);
            note16(z.val[1], peakR);
            alignas(16) int16_t lw[8];
            alignas(16) int16_t rw[8];
            vst1q_s16(lw, z.val[0]);
            vst1q_s16(rw, z.val[1]);
            for (int k = 0; k < 8; k += 2) {
                vst1_f32(left + i + k, scaleWordsF64(lw[k], lw[k + 1], scale));
                vst1_f32(right + i + k, scaleWordsF64(rw[k], rw[k + 1], scale));
            }
        }
        for (; i < got; i++) {
            int16_t lv = src[i * 2];
            int16_t rv = src[i * 2 + 1];
            left[i] = (float)((double)lv * scale);
            right[i] = (float)((double)rv * scale);
            peakL = std::max(peakL, magnitude((int32_t)lv));
            peakR = std::max(peakR, magnitude((int32_t)rv));
        }
    } else if (pipeBPS == 3) {
        for (; i + 2 <= got; i += 2) {
            int32_t l0 = loadPipe24(packed, i, 0);
            int32_t l1 = loadPipe24(packed, i + 1, 0);
            int32_t r0 = loadPipe24(packed, i, 1);
            int32_t r1 = loadPipe24(packed, i + 1, 1);
            peakL = std::max(peakL, std::max(magnitude(l0), magnitude(l1)));
            peakR = std::max(peakR, std::max(magnitude(r0), magnitude(r1)));
            vst1_f32(left + i, scaleWordsF64(l0, l1, scale));
            vst1_f32(right + i, scaleWordsF64(r0, r1, scale));
        }
        for (; i < got; i++) {
            int32_t lv = loadPipe24(packed, i, 0);
            int32_t rv = loadPipe24(packed, i, 1);
            left[i] = (float)((double)lv * scale);
            right[i] = (float)((double)rv * scale);
            peakL = std::max(peakL, magnitude(lv));
            peakR = std::max(peakR, magnitude(rv));
        }
    } else {
        const auto* src = reinterpret_cast<const int32_t*>(packed);
        for (; i + 4 <= got; i += 4) {
            int32x4x2_t z = vld2q_s32(src + i * 2);
            note32(z.val[0], peakL);
            note32(z.val[1], peakR);
            alignas(16) int32_t lw[4];
            alignas(16) int32_t rw[4];
            vst1q_s32(lw, z.val[0]);
            vst1q_s32(rw, z.val[1]);
            for (int k = 0; k < 4; k += 2) {
                vst1_f32(left + i + k, scaleWordsF64(lw[k], lw[k + 1], scale));
                vst1_f32(right + i + k, scaleWordsF64(rw[k], rw[k + 1], scale));
            }
        }
        for (; i < got; i++) {
            int32_t lv = src[i * 2];
            int32_t rv = src[i * 2 + 1];
            left[i] = (float)((double)lv * scale);
            right[i] = (float)((double)rv * scale);
            peakL = std::max(peakL, magnitude(lv));
            peakR = std::max(peakR, magnitude(rv));
        }
    }
}

/// One pass: interleaved float stores and pipe peaks.
inline void convertInterleaved(
    float* interleaved, const uint8_t* packed, int got, int pipeBPS, double scale, int32_t& peakL, int32_t& peakR) {
    int i = 0;
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        for (; i + 2 <= got; i += 2) {
            int32_t l0 = src[i * 2];
            int32_t r0 = src[i * 2 + 1];
            int32_t l1 = src[i * 2 + 2];
            int32_t r1 = src[i * 2 + 3];
            peakL = std::max(peakL, std::max(magnitude(l0), magnitude(l1)));
            peakR = std::max(peakR, std::max(magnitude(r0), magnitude(r1)));
            vst1_f32(interleaved + i * 2, scaleWordsF64(l0, r0, scale));
            vst1_f32(interleaved + i * 2 + 2, scaleWordsF64(l1, r1, scale));
        }
        for (; i < got; i++) {
            int32_t lv = src[i * 2];
            int32_t rv = src[i * 2 + 1];
            interleaved[i * 2] = (float)((double)lv * scale);
            interleaved[i * 2 + 1] = (float)((double)rv * scale);
            peakL = std::max(peakL, magnitude(lv));
            peakR = std::max(peakR, magnitude(rv));
        }
    } else if (pipeBPS == 3) {
        for (; i + 2 <= got; i += 2) {
            int32_t l0 = loadPipe24(packed, i, 0);
            int32_t r0 = loadPipe24(packed, i, 1);
            int32_t l1 = loadPipe24(packed, i + 1, 0);
            int32_t r1 = loadPipe24(packed, i + 1, 1);
            peakL = std::max(peakL, std::max(magnitude(l0), magnitude(l1)));
            peakR = std::max(peakR, std::max(magnitude(r0), magnitude(r1)));
            vst1_f32(interleaved + i * 2, scaleWordsF64(l0, r0, scale));
            vst1_f32(interleaved + i * 2 + 2, scaleWordsF64(l1, r1, scale));
        }
        for (; i < got; i++) {
            int32_t lv = loadPipe24(packed, i, 0);
            int32_t rv = loadPipe24(packed, i, 1);
            interleaved[i * 2] = (float)((double)lv * scale);
            interleaved[i * 2 + 1] = (float)((double)rv * scale);
            peakL = std::max(peakL, magnitude(lv));
            peakR = std::max(peakR, magnitude(rv));
        }
    } else {
        const auto* src = reinterpret_cast<const int32_t*>(packed);
        for (; i + 2 <= got; i += 2) {
            int32_t l0 = src[i * 2];
            int32_t r0 = src[i * 2 + 1];
            int32_t l1 = src[i * 2 + 2];
            int32_t r1 = src[i * 2 + 3];
            peakL = std::max(peakL, std::max(magnitude(l0), magnitude(l1)));
            peakR = std::max(peakR, std::max(magnitude(r0), magnitude(r1)));
            vst1_f32(interleaved + i * 2, scaleWordsF64(l0, r0, scale));
            vst1_f32(interleaved + i * 2 + 2, scaleWordsF64(l1, r1, scale));
        }
        for (; i < got; i++) {
            int32_t lv = src[i * 2];
            int32_t rv = src[i * 2 + 1];
            interleaved[i * 2] = (float)((double)lv * scale);
            interleaved[i * 2 + 1] = (float)((double)rv * scale);
            peakL = std::max(peakL, magnitude(lv));
            peakR = std::max(peakR, magnitude(rv));
        }
    }
}

} // namespace fill_float_const

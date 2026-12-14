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

template <typename WriteVec, typename WriteScalar>
inline bool widenPipe24(
    const uint8_t* packed,
    int got,
    bool shift8,
    int32_t& peakL,
    int32_t& peakR,
    WriteVec&& writeVec,
    WriteScalar&& writeScalar) {
    int i = 0;
    int32x4_t maxL = vdupq_n_s32(0);
    int32x4_t maxR = vdupq_n_s32(0);
    for (; i + 4 <= got; i += 4) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + i * 6);
        int32x4_t l = z.left;
        int32x4_t r = z.right;
        maxL = vmaxq_s32(maxL, vqabsq_s32(l));
        maxR = vmaxq_s32(maxR, vqabsq_s32(r));
        if (shift8) {
            l = vshlq_n_s32(l, 8);
            r = vshlq_n_s32(r, 8);
        }
        writeVec(i, l, r);
    }
    if (i > 0) {
        peakL = std::max(peakL, vmaxvq_s32(maxL));
        peakR = std::max(peakR, vmaxvq_s32(maxR));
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
        writeScalar(i, lv, rv);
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
    return widenPipe24(
        packed, got, shift8, peakL, peakR,
        [&](int i, int32x4_t l, int32x4_t r) {
            vst1q_s32(L + i, l);
            vst1q_s32(R + i, r);
        },
        [&](int i, int32_t lv, int32_t rv) {
            L[i] = lv;
            R[i] = rv;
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
    return widenPipe24(
        packed, got, shift8, peakL, peakR,
        [&](int i, int32x4_t l, int32x4_t r) {
            int32x4x2_t z;
            z.val[0] = l;
            z.val[1] = r;
            vst2q_s32(dst + i * 2, z);
        },
        [&](int i, int32_t lv, int32_t rv) {
            dst[i * 2] = lv;
            dst[i * 2 + 1] = rv;
        });
}

} // namespace fill_unity_widen

using fill_unity_widen::tryUnityWidenPipe16Interleaved;
using fill_unity_widen::tryUnityWidenPipe16Planar;
using fill_unity_widen::tryUnityWidenPipe24Interleaved;
using fill_unity_widen::tryUnityWidenPipe24Planar;

namespace fill_float_const {

/// Constant-gain int→float: bit-identical `(float)((double)w * scale)` in registers.
inline float32x4_t scaleS32x4F64(int32x4_t w, double scale) {
    float64x2_t lo = vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(w))), scale);
    float64x2_t hi = vmulq_n_f64(vcvtq_f64_s64(vmovl_high_s32(w)), scale);
    return vcombine_f32(vcvt_f32_f64(lo), vcvt_f32_f64(hi));
}

inline int32_t loadPipe24(const uint8_t* packed, int frame, int channel) {
    return quantap::pcm::loadNative(packed + (frame * 2 + channel) * 3, 3);
}

/// One pass: planar float stores and pipe peaks. Peaks use `magnitude` (INT32_MIN → INT32_MAX).
inline void convertPlanar(
    float* left, float* right, const uint8_t* packed, int got, int pipeBPS, double scale, int32_t& peakL, int32_t& peakR) {
    int i = 0;
    int32x4_t maxL = vdupq_n_s32(0);
    int32x4_t maxR = vdupq_n_s32(0);
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        for (; i + 8 <= got; i += 8) {
            int16x8x2_t z = vld2q_s16(src + i * 2);
            int32x4_t l0 = vmovl_s16(vget_low_s16(z.val[0]));
            int32x4_t l1 = vmovl_s16(vget_high_s16(z.val[0]));
            int32x4_t r0 = vmovl_s16(vget_low_s16(z.val[1]));
            int32x4_t r1 = vmovl_s16(vget_high_s16(z.val[1]));
            maxL = vmaxq_s32(maxL, vmaxq_s32(vabsq_s32(l0), vabsq_s32(l1)));
            maxR = vmaxq_s32(maxR, vmaxq_s32(vabsq_s32(r0), vabsq_s32(r1)));
            vst1q_f32(left + i, scaleS32x4F64(l0, scale));
            vst1q_f32(left + i + 4, scaleS32x4F64(l1, scale));
            vst1q_f32(right + i, scaleS32x4F64(r0, scale));
            vst1q_f32(right + i + 4, scaleS32x4F64(r1, scale));
        }
        if (i > 0) {
            peakL = std::max(peakL, vmaxvq_s32(maxL));
            peakR = std::max(peakR, vmaxvq_s32(maxR));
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
        for (; i + 4 <= got; i += 4) {
            const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + i * 6);
            maxL = vmaxq_s32(maxL, vqabsq_s32(z.left));
            maxR = vmaxq_s32(maxR, vqabsq_s32(z.right));
            vst1q_f32(left + i, scaleS32x4F64(z.left, scale));
            vst1q_f32(right + i, scaleS32x4F64(z.right, scale));
        }
        if (i > 0) {
            peakL = std::max(peakL, vmaxvq_s32(maxL));
            peakR = std::max(peakR, vmaxvq_s32(maxR));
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
            maxL = vmaxq_s32(maxL, vqabsq_s32(z.val[0]));
            maxR = vmaxq_s32(maxR, vqabsq_s32(z.val[1]));
            vst1q_f32(left + i, scaleS32x4F64(z.val[0], scale));
            vst1q_f32(right + i, scaleS32x4F64(z.val[1], scale));
        }
        if (i > 0) {
            peakL = std::max(peakL, vmaxvq_s32(maxL));
            peakR = std::max(peakR, vmaxvq_s32(maxR));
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
    int32x4_t maxL = vdupq_n_s32(0);
    int32x4_t maxR = vdupq_n_s32(0);
    if (pipeBPS == 2) {
        const auto* src = reinterpret_cast<const int16_t*>(packed);
        for (; i + 4 <= got; i += 4) {
            int16x4x2_t z = vld2_s16(src + i * 2);
            int32x4_t l = vmovl_s16(z.val[0]);
            int32x4_t r = vmovl_s16(z.val[1]);
            maxL = vmaxq_s32(maxL, vabsq_s32(l));
            maxR = vmaxq_s32(maxR, vabsq_s32(r));
            float32x4x2_t out;
            out.val[0] = scaleS32x4F64(l, scale);
            out.val[1] = scaleS32x4F64(r, scale);
            vst2q_f32(interleaved + i * 2, out);
        }
        if (i > 0) {
            peakL = std::max(peakL, vmaxvq_s32(maxL));
            peakR = std::max(peakR, vmaxvq_s32(maxR));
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
        for (; i + 4 <= got; i += 4) {
            const QuantapStereoInt24x4 z = loadStereoInt24x4(packed + i * 6);
            maxL = vmaxq_s32(maxL, vqabsq_s32(z.left));
            maxR = vmaxq_s32(maxR, vqabsq_s32(z.right));
            float32x4x2_t out;
            out.val[0] = scaleS32x4F64(z.left, scale);
            out.val[1] = scaleS32x4F64(z.right, scale);
            vst2q_f32(interleaved + i * 2, out);
        }
        if (i > 0) {
            peakL = std::max(peakL, vmaxvq_s32(maxL));
            peakR = std::max(peakR, vmaxvq_s32(maxR));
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
        for (; i + 4 <= got; i += 4) {
            int32x4x2_t z = vld2q_s32(src + i * 2);
            maxL = vmaxq_s32(maxL, vqabsq_s32(z.val[0]));
            maxR = vmaxq_s32(maxR, vqabsq_s32(z.val[1]));
            float32x4x2_t out;
            out.val[0] = scaleS32x4F64(z.val[0], scale);
            out.val[1] = scaleS32x4F64(z.val[1], scale);
            vst2q_f32(interleaved + i * 2, out);
        }
        if (i > 0) {
            peakL = std::max(peakL, vmaxvq_s32(maxL));
            peakR = std::max(peakR, vmaxvq_s32(maxR));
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

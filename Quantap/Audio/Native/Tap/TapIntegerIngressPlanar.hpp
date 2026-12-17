#pragma once

#include "QuantapStereoInt24.hpp"

#include <arm_neon.h>
#include <cstdint>
#include "QuantapPCMWord.hpp"

int32_t loadPCMWord(const uint8_t* p, int container, int bits, int alignedHigh);
void considerWord(int32_t w, float* peak);

/// |(float)word / 2^31|, the same value `considerWord` folds in.
inline float pcmIngressPeak4(int32x4_t words) {
    const float32x4_t scaled = vmulq_n_f32(vcvtq_f32_s32(words), quantap::pcm::kInt32UnitF);
    return vmaxvq_f32(vabsq_f32(scaled));
}

inline void foldIngressPeak4(int32x4_t words, float* peak) {
    const float m = pcmIngressPeak4(words);
    if (m > *peak) *peak = m;
}

inline void storeIngressStereo4(int32_t* dst, int32x4_t left, int32x4_t right) {
    int32x4x2_t z;
    z.val[0] = left;
    z.val[1] = right;
    vst2q_s32(dst, z);
}

inline void alignLow32StereoToLJ4(int32x4_t& l, int32x4_t& r, int shift) QUANTAP_RT {
    if (shift == 16) {
        l = vshlq_n_s32(l, 16);
        r = vshlq_n_s32(r, 16);
    } else if (shift == 8) {
        l = vshlq_n_s32(l, 8);
        r = vshlq_n_s32(r, 8);
    }
}

struct PlanarIngressLoader {
    const uint8_t* left;
    const uint8_t* right;

    void load16x8(int i, int32x4_t& l0, int32x4_t& l1, int32x4_t& r0, int32x4_t& r1) const {
        const int16x8_t l = vld1q_s16(reinterpret_cast<const int16_t*>(left + i * 2));
        const int16x8_t r = vld1q_s16(reinterpret_cast<const int16_t*>(right + i * 2));
        l0 = vshll_n_s16(vget_low_s16(l), 16);
        l1 = vshll_n_s16(vget_high_s16(l), 16);
        r0 = vshll_n_s16(vget_low_s16(r), 16);
        r1 = vshll_n_s16(vget_high_s16(r), 16);
    }
    void load24x4(int i, int32x4_t& l, int32x4_t& r) const {
        l = vshlq_n_s32(loadPlanarInt24x4(left + i * 3), 8);
        r = vshlq_n_s32(loadPlanarInt24x4(right + i * 3), 8);
    }
    void load32x4(int i, int32x4_t& l, int32x4_t& r) const {
        l = vld1q_s32(reinterpret_cast<const int32_t*>(left + i * 4));
        r = vld1q_s32(reinterpret_cast<const int32_t*>(right + i * 4));
    }
    void loadScalar(int i, int container, int bits, int alignedHigh, int32_t& wl, int32_t& wr) const {
        wl = loadPCMWord(left + i * container, container, bits, alignedHigh);
        wr = loadPCMWord(right + i * container, container, bits, alignedHigh);
    }
};

template <typename Loader>
inline void packStereoIntegerIngress(
    const Loader& loader,
    int container,
    int bits,
    int alignedHigh,
    int frames,
    int32_t* dst,
    float* peakL,
    float* peakR) {
    int i = 0;
    if (container == 2) {
        for (; i + 8 <= frames; i += 8) {
            int32x4_t l0, l1, r0, r1;
            loader.load16x8(i, l0, l1, r0, r1);
            storeIngressStereo4(dst + i * 2, l0, r0);
            storeIngressStereo4(dst + (i + 4) * 2, l1, r1);
            foldIngressPeak4(l0, peakL);
            foldIngressPeak4(l1, peakL);
            foldIngressPeak4(r0, peakR);
            foldIngressPeak4(r1, peakR);
        }
    } else if (container == 3) {
        for (; i + 4 <= frames; i += 4) {
            int32x4_t l, r;
            loader.load24x4(i, l, r);
            storeIngressStereo4(dst + i * 2, l, r);
            foldIngressPeak4(l, peakL);
            foldIngressPeak4(r, peakR);
        }
    } else if (container == 4) {
        const int shift = quantap::pcm::lowAlignShift32(bits, alignedHigh);
        for (; i + 4 <= frames; i += 4) {
            int32x4_t l, r;
            loader.load32x4(i, l, r);
            alignLow32StereoToLJ4(l, r, shift);
            storeIngressStereo4(dst + i * 2, l, r);
            foldIngressPeak4(l, peakL);
            foldIngressPeak4(r, peakR);
        }
    }
    for (; i < frames; i++) {
        int32_t wl = 0, wr = 0;
        loader.loadScalar(i, container, bits, alignedHigh, wl, wr);
        dst[i * 2] = wl;
        dst[i * 2 + 1] = wr;
        considerWord(wl, peakL);
        considerWord(wr, peakR);
    }
}

inline void packPlanarIntegerIngress(
    const uint8_t* left,
    const uint8_t* right,
    int container,
    int bits,
    int alignedHigh,
    int frames,
    int32_t* dst,
    float* peakL,
    float* peakR) {
    packStereoIntegerIngress(
        PlanarIngressLoader{left, right}, container, bits, alignedHigh, frames, dst, peakL, peakR);
}

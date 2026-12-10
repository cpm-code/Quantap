#pragma once

#include "TapIntegerIngressPlanar.hpp"

struct InterleavedIngressLoader {
    const uint8_t* src;

    void load16x8(int i, int32x4_t& l0, int32x4_t& l1, int32x4_t& r0, int32x4_t& r1) const {
        const int16x8x2_t z = vld2q_s16(reinterpret_cast<const int16_t*>(src + i * 4));
        l0 = vshll_n_s16(vget_low_s16(z.val[0]), 16);
        l1 = vshll_n_s16(vget_high_s16(z.val[0]), 16);
        r0 = vshll_n_s16(vget_low_s16(z.val[1]), 16);
        r1 = vshll_n_s16(vget_high_s16(z.val[1]), 16);
    }
    void load24x4(int i, int32x4_t& l, int32x4_t& r) const {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(src + i * 6);
        l = vshlq_n_s32(z.left, 8);
        r = vshlq_n_s32(z.right, 8);
    }
    void load32x4(int i, int32x4_t& l, int32x4_t& r) const {
        const int32x4x2_t z = vld2q_s32(reinterpret_cast<const int32_t*>(src + i * 8));
        l = z.val[0];
        r = z.val[1];
    }
    void loadScalar(int i, int container, int bits, int alignedHigh, int32_t& wl, int32_t& wr) const {
        const uint8_t* frame = src + i * container * 2;
        wl = loadPCMWord(frame, container, bits, alignedHigh);
        wr = loadPCMWord(frame + container, container, bits, alignedHigh);
    }
};

/// Interleaved integer → interleaved int32.
inline void packInterleavedIntegerIngress(
    const uint8_t* src,
    int container,
    int channels,
    int bits,
    int alignedHigh,
    int frames,
    int32_t* dst,
    float* peakL,
    float* peakR) {
    if (channels <= 1) {
        packPlanarIntegerIngress(src, src, container, bits, alignedHigh, frames, dst, peakL, peakR);
        return;
    }
    if (channels != 2) {
        const int stride = container * channels;
        for (int i = 0; i < frames; i++) {
            const uint8_t* frame = src + i * stride;
            const int32_t wl = loadPCMWord(frame, container, bits, alignedHigh);
            const int32_t wr = loadPCMWord(frame + container, container, bits, alignedHigh);
            dst[i * 2] = wl;
            dst[i * 2 + 1] = wr;
            considerWord(wl, peakL);
            considerWord(wr, peakR);
        }
        return;
    }
    packStereoIntegerIngress(
        InterleavedIngressLoader{src}, container, bits, alignedHigh, frames, dst, peakL, peakR);
}

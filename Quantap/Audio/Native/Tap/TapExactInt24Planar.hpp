#pragma once

#include "QuantapStereoInt24.hpp"
#include "TapExactInt24Word.hpp"

#include <algorithm>
#include <arm_neon.h>

/// Planar / dual-mono exact int24. Same pipe bytes and peaks as loading one
/// word at a time, then the existing place.
inline void packExactPlanarInt24(
    const uint8_t* baseL,
    const uint8_t* baseR,
    int srcCh,
    int cont,
    bool high,
    int frames,
    int outBPS,
    uint8_t* out,
    float* peakL,
    float* peakR) {
    constexpr int kChunk = 64;
    int32_t Lw[kChunk];
    int32_t Rw[kChunk];
    const int outStride = outBPS * 2;
    const bool mono = srcCh == 1;
    for (int base = 0; base < frames; base += kChunk) {
        const int n = std::min(kChunk, frames - base);
        int i = 0;
        for (; i + 4 <= n; i += 4) {
            const uint8_t* lp = baseL + (base + i) * cont;
            const uint8_t* rp = mono ? lp : (baseR + (base + i) * cont);
            int32x4_t l;
            int32x4_t r;
            if (cont == 3) {
                l = loadPlanarInt24x4(lp);
                r = mono ? l : loadPlanarInt24x4(rp);
            } else {
                l = vld1q_s32(reinterpret_cast<const int32_t*>(lp));
                r = mono ? l : vld1q_s32(reinterpret_cast<const int32_t*>(rp));
                if (high) {
                    l = vshrq_n_s32(l, 8);
                    r = vshrq_n_s32(r, 8);
                } else {
                    l = vshrq_n_s32(vshlq_n_s32(l, 8), 8);
                    r = vshrq_n_s32(vshlq_n_s32(r, 8), 8);
                }
            }
            vst1q_s32(Lw + i, l);
            vst1q_s32(Rw + i, r);
            *peakL = std::max(*peakL, peakOfInt24x4(l));
            *peakR = std::max(*peakR, peakOfInt24x4(r));
        }
        for (; i < n; i++) {
            const uint8_t* lp = baseL + (base + i) * cont;
            const uint8_t* rp = mono ? lp : (baseR + (base + i) * cont);
            Lw[i] = loadInt24Word(lp, cont, high);
            Rw[i] = loadInt24Word(rp, cont, high);
            *peakL = std::max(*peakL, peakOfInt24(Lw[i]));
            *peakR = std::max(*peakR, peakOfInt24(Rw[i]));
        }
        uint8_t* p = out + base * outStride;
        if (outBPS == 3) {
            packInt24(Lw, Rw, n, mono, p);
        } else {
            quantap_tap_pack_int32_shift(Lw, Rw, n, mono ? 1 : 0, p);
        }
    }
}

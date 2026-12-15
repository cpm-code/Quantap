#pragma once

// Tight mono and stereo HTTP sink repack. Four frames at a time, no dither.
// Same left-justified load, half-away round, store, and peak as the
// one-sample walk in quantap_pcm_ring_read_sink. Any other layout returns
// false and that walk stays in charge.

#include "QuantapPCMWord.hpp"
#include "QuantapStereoInt24.hpp"

#include <algorithm>
#include <arm_neon.h>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace pcm_ring_sink {

template <int Shift>
inline int64x2_t truncDivPow2(int64x2_t v) {
    const uint64x2_t neg = vcltq_s64(v, vdupq_n_s64(0));
    const int64x2_t mag = vabsq_s64(v);
    const int64x2_t q = vshrq_n_s64(mag, Shift);
    return vbslq_s64(neg, vnegq_s64(q), q);
}

/// One pair of left-justified words onto a 16- or 24-bit grid. Toward-zero
/// division after the signed half step, then saturate. Same integers as roundLJ.
template <int Bits>
inline int64x2_t roundPair(int64x2_t v) {
    constexpr int shift = 32 - Bits;
    constexpr int64_t half = int64_t{1} << (shift - 1);
    constexpr int64_t hi = (int64_t{1} << (31 - shift)) - 1;
    constexpr int64_t lo = -(int64_t{1} << (31 - shift));
    const uint64x2_t neg = vcltq_s64(v, vdupq_n_s64(0));
    const int64x2_t halfv = vdupq_n_s64(half);
    const int64x2_t adj = vbslq_s64(neg, vsubq_s64(v, halfv), vaddq_s64(v, halfv));
    const int64x2_t rounded = truncDivPow2<shift>(adj);
    const int64x2_t top = vdupq_n_s64(hi);
    const int64x2_t bot = vdupq_n_s64(lo);
    const int64x2_t capped = vbslq_s64(vcgtq_s64(rounded, top), top, rounded);
    return vbslq_s64(vcltq_s64(capped, bot), bot, capped);
}

template <int Bits>
inline int32x4_t roundLJx4(int32x4_t lj) {
    const int64x2_t lo = roundPair<Bits>(vmovl_s32(vget_low_s32(lj)));
    const int64x2_t hi = roundPair<Bits>(vmovl_s32(vget_high_s32(lj)));
    return vcombine_s32(vqmovn_s64(lo), vqmovn_s64(hi));
}

inline int32x4_t roundToBits(int32x4_t lj, int bits) {
    if (bits >= 32) return lj;
    if (bits <= 16) return roundLJx4<16>(lj);
    return roundLJx4<24>(lj);
}

inline int32x4_t placeNative(int32x4_t native, int shift) {
    if (shift == 8) return vshlq_n_s32(native, 8);
    if (shift == 16) return vshlq_n_s32(native, 16);
    return native;
}

inline void noteMag(int32x4_t& acc, int32x4_t lj) {
    acc = vmaxq_s32(acc, vqabsq_s32(lj));
}

inline int32x4_t loadMonoLJ(const uint8_t* p, int bps) {
    if (bps >= 4) return vld1q_s32(reinterpret_cast<const int32_t*>(p));
    if (bps == 3) return vshlq_n_s32(loadPlanarInt24x4(p), 8);
    const int16x4_t s = vld1_s16(reinterpret_cast<const int16_t*>(p));
    return vshlq_n_s32(vmovl_s16(s), 16);
}

inline void loadStereoLJ(const uint8_t* p, int bps, int32x4_t& left, int32x4_t& right) {
    if (bps >= 4) {
        const int32x4x2_t z = vld2q_s32(reinterpret_cast<const int32_t*>(p));
        left = z.val[0];
        right = z.val[1];
        return;
    }
    if (bps == 3) {
        const QuantapStereoInt24x4 z = loadStereoInt24x4(p);
        left = vshlq_n_s32(z.left, 8);
        right = vshlq_n_s32(z.right, 8);
        return;
    }
    const int16x4x2_t z = vld2_s16(reinterpret_cast<const int16_t*>(p));
    left = vshlq_n_s32(vmovl_s16(z.val[0]), 16);
    right = vshlq_n_s32(vmovl_s16(z.val[1]), 16);
}

inline void storeMono4(uint8_t* p, int32x4_t words, int bps) {
    if (bps >= 4) {
        vst1q_s32(reinterpret_cast<int32_t*>(p), words);
        return;
    }
    if (bps == 3) {
        storePlanarInt24x4(p, words);
        return;
    }
    vst1_s16(reinterpret_cast<int16_t*>(p), vqmovn_s32(words));
}

inline void storeStereo4(uint8_t* p, int32x4_t left, int32x4_t right, int bps) {
    if (bps >= 4) {
        int32x4x2_t z;
        z.val[0] = left;
        z.val[1] = right;
        vst2q_s32(reinterpret_cast<int32_t*>(p), z);
        return;
    }
    if (bps == 3) {
        storeStereoInt24x4(p, vreinterpretq_u32_s32(left), vreinterpretq_u32_s32(right));
        return;
    }
    int16x4x2_t z;
    z.val[0] = vqmovn_s32(left);
    z.val[1] = vqmovn_s32(right);
    vst2_s16(reinterpret_cast<int16_t*>(p), z);
}

inline void repackFrame(
    const uint8_t* in,
    uint8_t* out,
    int channels,
    int inBps,
    int outBps,
    const quantap::pcm::WordGrid& grid,
    bool wantPeaks,
    int32_t& peakL,
    int32_t& peakR) {
    for (int c = 0; c < channels; ++c) {
        const int32_t lj = quantap::pcm::loadLJ(in + c * inBps, inBps);
        quantap::pcm::storeFromLJ(out + c * outBps, lj, grid, nullptr, 0);
        if (!wantPeaks) continue;
        const int32_t mag = lj == INT32_MIN ? INT32_MAX : std::abs(lj);
        if (c == 0)
            peakL = std::max(peakL, mag);
        else if (c == 1)
            peakR = std::max(peakR, mag);
    }
}

inline bool layoutFits(
    int channels, int inBps, int outBps, int inStride, int outStride, int isFloat, const quantap::pcm::WordGrid& grid) {
    if (isFloat) return false;
    if (channels != 1 && channels != 2) return false;
    if (inBps < 2 || inBps > 4 || outBps < 2 || outBps > 4) return false;
    if (inStride != channels * inBps || outStride != channels * outBps) return false;
    if (grid.bytes != outBps) return false;
    if (grid.shift != 0 && grid.shift != 8 && grid.shift != 16) return false;
    if (grid.bits != 16 && grid.bits != 24 && grid.bits != 32) return false;
    return true;
}

/// Mono: one channel, contiguous words. Returns false when the layout stays scalar.
inline bool repackMono(
    const uint8_t* src,
    uint8_t* dst,
    int frames,
    int inStride,
    int outStride,
    int inBps,
    int outBps,
    const quantap::pcm::WordGrid& grid,
    int isFloat,
    bool wantPeaks,
    int32_t& peakL) {
    if (!layoutFits(1, inBps, outBps, inStride, outStride, isFloat, grid)) return false;
    int32x4_t accL = vdupq_n_s32(0);
    int f = 0;
    for (; f + 4 <= frames; f += 4) {
        const uint8_t* in = src + (size_t)f * (size_t)inStride;
        uint8_t* out = dst + (size_t)f * (size_t)outStride;
        const int32x4_t lj = loadMonoLJ(in, inBps);
        if (wantPeaks) noteMag(accL, lj);
        storeMono4(out, placeNative(roundToBits(lj, grid.bits), grid.shift), outBps);
    }
    if (wantPeaks) peakL = std::max(peakL, vmaxvq_s32(accL));
    for (; f < frames; ++f) {
        int32_t ignored = 0;
        repackFrame(
            src + (size_t)f * (size_t)inStride, dst + (size_t)f * (size_t)outStride, 1, inBps, outBps, grid, wantPeaks, peakL, ignored);
    }
    return true;
}

/// Stereo: interleaved left, right. Returns false when the layout stays scalar.
inline bool repackStereo(
    const uint8_t* src,
    uint8_t* dst,
    int frames,
    int inStride,
    int outStride,
    int inBps,
    int outBps,
    const quantap::pcm::WordGrid& grid,
    int isFloat,
    bool wantPeaks,
    int32_t& peakL,
    int32_t& peakR) {
    if (!layoutFits(2, inBps, outBps, inStride, outStride, isFloat, grid)) return false;
    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    int f = 0;
    for (; f + 4 <= frames; f += 4) {
        const uint8_t* in = src + (size_t)f * (size_t)inStride;
        uint8_t* out = dst + (size_t)f * (size_t)outStride;
        int32x4_t left;
        int32x4_t right;
        loadStereoLJ(in, inBps, left, right);
        if (wantPeaks) {
            noteMag(accL, left);
            noteMag(accR, right);
        }
        const int shift = grid.shift;
        storeStereo4(out, placeNative(roundToBits(left, grid.bits), shift), placeNative(roundToBits(right, grid.bits), shift), outBps);
    }
    if (wantPeaks) {
        peakL = std::max(peakL, vmaxvq_s32(accL));
        peakR = std::max(peakR, vmaxvq_s32(accR));
    }
    for (; f < frames; ++f) {
        repackFrame(
            src + (size_t)f * (size_t)inStride, dst + (size_t)f * (size_t)outStride, 2, inBps, outBps, grid, wantPeaks, peakL, peakR);
    }
    return true;
}

inline bool repackTight(
    const uint8_t* src,
    uint8_t* dst,
    int frames,
    int inStride,
    int outStride,
    int channels,
    int inBps,
    int outBps,
    const quantap::pcm::WordGrid& grid,
    int isFloat,
    bool wantPeaks,
    int32_t& peakL,
    int32_t& peakR) {
    if (channels == 1) {
        return repackMono(src, dst, frames, inStride, outStride, inBps, outBps, grid, isFloat, wantPeaks, peakL);
    }
    if (channels == 2) {
        return repackStereo(src, dst, frames, inStride, outStride, inBps, outBps, grid, isFloat, wantPeaks, peakL, peakR);
    }
    return false;
}

} // namespace pcm_ring_sink

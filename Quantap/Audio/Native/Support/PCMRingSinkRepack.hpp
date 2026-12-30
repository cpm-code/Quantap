#pragma once

// Tight mono and stereo HTTP sink repack (4 frames at a time, NEON).
// When `dither == nullptr` (or not narrowing), matches exact half-away rounding;
// when narrowing with live dither, applies Wannamaker 16-bit shaping (<=96 kHz) or HP-TPDF.

#include "QuantapDither.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoInt24.hpp"

#include <algorithm>
#include <arm_neon.h>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace pcm_ring_sink {

inline int32x4_t roundToBits(int32x4_t lj, int bits) {
    if (bits >= 32) return lj;
    if (bits <= 16) return quantap::pcm::roundLJx4<16>(lj);
    return quantap::pcm::roundLJx4<24>(lj);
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

inline int32x4_t quantizeLJWithDither4(
    int32x4_t lj,
    double scale,
    float64x2_t dLo,
    float64x2_t dHi,
    float64x2_t vMin,
    float64x2_t vMax) {
    const float64x2_t vScale = vdupq_n_f64(scale);
    const float64x2_t sLo = vcvtq_f64_s64(vmovl_s32(vget_low_s32(lj)));
    const float64x2_t sHi = vcvtq_f64_s64(vmovl_high_s32(lj));
    const float64x2_t yLo = vrndaq_f64(vfmaq_f64(dLo, sLo, vScale));
    const float64x2_t yHi = vrndaq_f64(vfmaq_f64(dHi, sHi, vScale));
    const int64x2_t qLo = vcvtq_s64_f64(vminq_f64(vMax, vmaxq_f64(vMin, yLo)));
    const int64x2_t qHi = vcvtq_s64_f64(vminq_f64(vMax, vmaxq_f64(vMin, yHi)));
    return vcombine_s32(vmovn_s64(qLo), vmovn_s64(qHi));
}

inline void storeSampleFromLJ(
    uint8_t* dst,
    int32_t lj,
    const quantap::pcm::WordGrid& grid,
    quantap::HPTPDF* dither,
    quantap::Psycho16Shaper* psycho,
    double sampleRate,
    int channel) {
    if (dither != nullptr && psycho != nullptr && channel >= 0 && channel < 2 &&
        quantap::Psycho16Shaper::supportedFor(grid.bits, sampleRate)) {
        const double scaled = std::ldexp(static_cast<double>(lj), grid.bits - 32);
        const int32_t word = psycho->step(
            scaled,
            channel & 1,
            sampleRate,
            dither->state,
            quantap::pcm::kInt16MinD,
            quantap::pcm::kInt16MaxD,
            grid.shift);
        quantap::pcm::storeBytes(dst, word, grid.bytes);
        return;
    }
    quantap::pcm::storeFromLJ(dst, lj, grid, dither, channel & 1);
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
    int32_t& peakR,
    quantap::HPTPDF* dither = nullptr,
    quantap::Psycho16Shaper* psycho = nullptr,
    double sampleRate = 0.0) {
    for (int c = 0; c < channels; ++c) {
        const int32_t lj = quantap::pcm::loadLJ(in + c * inBps, inBps);
        storeSampleFromLJ(out + c * outBps, lj, grid, dither, psycho, sampleRate, c);
        if (!wantPeaks) continue;
        const int32_t mag = lj == quantap::pcm::kInt32Min ? quantap::pcm::kInt32Max : std::abs(lj);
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
    int32_t& peakL,
    quantap::HPTPDF* dither = nullptr,
    quantap::Psycho16Shaper* psycho = nullptr,
    double sampleRate = 0.0) {
    if (!layoutFits(1, inBps, outBps, inStride, outStride, isFloat, grid)) return false;
    const bool useDither = dither != nullptr && grid.bits < 32 && (8 * inBps) > grid.bits;
    const bool usePsycho16 = useDither && psycho != nullptr &&
                             quantap::Psycho16Shaper::supportedFor(grid.bits, sampleRate);
    int32x4_t accL = vdupq_n_s32(0);
    int f = 0;
    if (!useDither) {
        for (; f + 4 <= frames; f += 4) {
            const uint8_t* in = src + (size_t)f * (size_t)inStride;
            uint8_t* out = dst + (size_t)f * (size_t)outStride;
            const int32x4_t lj = loadMonoLJ(in, inBps);
            if (wantPeaks) noteMag(accL, lj);
            storeMono4(out, placeNative(roundToBits(lj, grid.bits), grid.shift), outBps);
        }
    } else if (!usePsycho16) {
        const double scale = std::ldexp(1.0, grid.bits - 32);
        const float64x2_t vMax = vdupq_n_f64(static_cast<double>((int64_t{1} << (grid.bits - 1)) - 1));
        const float64x2_t vMin = vdupq_n_f64(-static_cast<double>(int64_t{1} << (grid.bits - 1)));
        for (; f + 4 <= frames; f += 4) {
            const uint8_t* in = src + (size_t)f * (size_t)inStride;
            uint8_t* out = dst + (size_t)f * (size_t)outStride;
            const int32x4_t lj = loadMonoLJ(in, inBps);
            if (wantPeaks) noteMag(accL, lj);
            const float64x2_t d0{dither->next(0), dither->next(0)};
            const float64x2_t d1{dither->next(0), dither->next(0)};
            const int32x4_t native = quantizeLJWithDither4(lj, scale, d0, d1, vMin, vMax);
            storeMono4(out, placeNative(native, grid.shift), outBps);
        }
    }
    if (wantPeaks && f > 0) peakL = std::max(peakL, vmaxvq_s32(accL));
    for (; f < frames; ++f) {
        int32_t ignored = 0;
        repackFrame(
            src + (size_t)f * (size_t)inStride,
            dst + (size_t)f * (size_t)outStride,
            1, inBps, outBps, grid, wantPeaks, peakL, ignored,
            useDither ? dither : nullptr, usePsycho16 ? psycho : nullptr, sampleRate);
    }
    return true;
}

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
    int32_t& peakR,
    quantap::HPTPDF* dither = nullptr,
    quantap::Psycho16Shaper* psycho = nullptr,
    double sampleRate = 0.0) {
    if (!layoutFits(2, inBps, outBps, inStride, outStride, isFloat, grid)) return false;
    const bool useDither = dither != nullptr && grid.bits < 32 && (8 * inBps) > grid.bits;
    const bool usePsycho16 = useDither && psycho != nullptr &&
                             quantap::Psycho16Shaper::supportedFor(grid.bits, sampleRate);
    int32x4_t accL = vdupq_n_s32(0);
    int32x4_t accR = vdupq_n_s32(0);
    int f = 0;
    if (!useDither) {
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
    } else if (usePsycho16) {
        const int reg = psycho->ensureRegime(sampleRate);
        float64x2_t err[9];
        psycho->loadStereoState(err);
        const float64x2_t vScale = vdupq_n_f64(std::ldexp(1.0, grid.bits - 32));
        const float64x2_t vMin = vdupq_n_f64(quantap::pcm::kInt16MinD);
        const float64x2_t vMax = vdupq_n_f64(quantap::pcm::kInt16MaxD);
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
            const float64x2_t fL0 = vcvtq_f64_s64(vmovl_s32(vget_low_s32(left)));
            const float64x2_t fL1 = vcvtq_f64_s64(vmovl_high_s32(left));
            const float64x2_t fR0 = vcvtq_f64_s64(vmovl_s32(vget_low_s32(right)));
            const float64x2_t fR1 = vcvtq_f64_s64(vmovl_high_s32(right));
            const float64x2_t q0 = quantap::Psycho16Shaper::stepStereoPairNeon(vmulq_f64(vzip1q_f64(fL0, fR0), vScale), reg, err, dither->state, vMin, vMax);
            const float64x2_t q1 = quantap::Psycho16Shaper::stepStereoPairNeon(vmulq_f64(vzip2q_f64(fL0, fR0), vScale), reg, err, dither->state, vMin, vMax);
            const float64x2_t q2 = quantap::Psycho16Shaper::stepStereoPairNeon(vmulq_f64(vzip1q_f64(fL1, fR1), vScale), reg, err, dither->state, vMin, vMax);
            const float64x2_t q3 = quantap::Psycho16Shaper::stepStereoPairNeon(vmulq_f64(vzip2q_f64(fL1, fR1), vScale), reg, err, dither->state, vMin, vMax);
            const int32x4_t natL = vcombine_s32(vmovn_s64(vcvtq_s64_f64(vuzp1q_f64(q0, q1))), vmovn_s64(vcvtq_s64_f64(vuzp1q_f64(q2, q3))));
            const int32x4_t natR = vcombine_s32(vmovn_s64(vcvtq_s64_f64(vuzp2q_f64(q0, q1))), vmovn_s64(vcvtq_s64_f64(vuzp2q_f64(q2, q3))));
            storeStereo4(out, placeNative(natL, grid.shift), placeNative(natR, grid.shift), outBps);
        }
        psycho->storeStereoState(err);
    } else {
        const double scale = std::ldexp(1.0, grid.bits - 32);
        const float64x2_t vMax = vdupq_n_f64(static_cast<double>((int64_t{1} << (grid.bits - 1)) - 1));
        const float64x2_t vMin = vdupq_n_f64(-static_cast<double>(int64_t{1} << (grid.bits - 1)));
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
            const double dl0 = dither->next(0);
            const double dr0 = dither->next(1);
            const double dl1 = dither->next(0);
            const double dr1 = dither->next(1);
            const double dl2 = dither->next(0);
            const double dr2 = dither->next(1);
            const double dl3 = dither->next(0);
            const double dr3 = dither->next(1);
            const int32x4_t natL = quantizeLJWithDither4(left, scale, float64x2_t{dl0, dl1}, float64x2_t{dl2, dl3}, vMin, vMax);
            const int32x4_t natR = quantizeLJWithDither4(right, scale, float64x2_t{dr0, dr1}, float64x2_t{dr2, dr3}, vMin, vMax);
            storeStereo4(out, placeNative(natL, grid.shift), placeNative(natR, grid.shift), outBps);
        }
    }
    if (wantPeaks && f > 0) {
        peakL = std::max(peakL, vmaxvq_s32(accL));
        peakR = std::max(peakR, vmaxvq_s32(accR));
    }
    for (; f < frames; ++f) {
        repackFrame(
            src + (size_t)f * (size_t)inStride,
            dst + (size_t)f * (size_t)outStride,
            2, inBps, outBps, grid, wantPeaks, peakL, peakR,
            useDither ? dither : nullptr, usePsycho16 ? psycho : nullptr, sampleRate);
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
    int32_t& peakR,
    quantap::HPTPDF* dither = nullptr,
    quantap::Psycho16Shaper* psycho = nullptr,
    double sampleRate = 0.0) {
    if (channels == 1) {
        return repackMono(src, dst, frames, inStride, outStride, inBps, outBps, grid, isFloat, wantPeaks, peakL, dither, psycho, sampleRate);
    }
    if (channels == 2) {
        return repackStereo(src, dst, frames, inStride, outStride, inBps, outBps, grid, isFloat, wantPeaks, peakL, peakR, dither, psycho, sampleRate);
    }
    return false;
}

} // namespace pcm_ring_sink

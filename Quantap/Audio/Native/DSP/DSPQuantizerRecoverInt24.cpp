#include "DSPQuantizer.h"
#include "DSPHoldPack.hpp"
#include "DSPQuantizerInternal.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapDither.hpp"
#include "QuantapStereoInt24.hpp"
#include <arm_neon.h>
#include <cmath>
#include <cstdint>

static float normalizedDelta(int64_t maxd, bool wide) {
    if (wide) {
        return static_cast<float>(static_cast<double>(maxd) / kScale32);
    }
    return static_cast<float>(maxd) / quantap::pcm::kInt24FullScaleF;
}

static int positiveMod(int value, int mod) {
    if (mod <= 0) {
        return 0;
    }
    int r = value % mod;
    if (r < 0) {
        r += mod;
    }
    return r;
}

void quantap_dsp_pack_hold(
    const float* interleavedTap,
    int tapFrames,
    int multiplier,
    int outputBits,
    uint8_t* dest,
    float* peakL,
    float* peakR) {
    if (peakL) {
        *peakL = 0;
    }
    if (peakR) {
        *peakR = 0;
    }
    if (interleavedTap == nullptr || dest == nullptr || tapFrames <= 0) {
        return;
    }
    const int copies = multiplier > 0 ? multiplier : 1;
    const bool wide = outputBits >= 32;
    float pL = 0;
    float pR = 0;
    uint8_t* p = dest;
    int i = 0;
    if (copies == 1) {
        for (; i + 4 <= tapFrames; i += 4) {
            packHoldFourOnce(interleavedTap + i * 2, wide, p, &pL, &pR);
        }
    }
    for (; i < tapFrames; ++i) {
        const float left = interleavedTap[i * 2];
        const float right = interleavedTap[i * 2 + 1];
        pL = foldPeak(pL, left);
        pR = foldPeak(pR, right);
        if (wide) {
            const int32_t wordL = static_cast<int32_t>(static_cast<uint32_t>(recoverInt24(left)) << 8);
            const int32_t wordR = static_cast<int32_t>(static_cast<uint32_t>(recoverInt24(right)) << 8);
            packHoldWideCopies(wordL, wordR, copies, p);
        } else {
            packHoldInt24Copies(recoverInt24(left), recoverInt24(right), copies, p);
        }
    }
    if (peakL) {
        *peakL = pL;
    }
    if (peakR) {
        *peakR = pR;
    }
}

void quantap_dsp_pack_hold_words(
    const int32_t* interleavedWords,
    int tapFrames,
    int multiplier,
    int outputBits,
    uint8_t* dest,
    float* peakL,
    float* peakR) {
    if (peakL) *peakL = 0;
    if (peakR) *peakR = 0;
    if (interleavedWords == nullptr || dest == nullptr || tapFrames <= 0) {
        return;
    }
    const int copies = multiplier > 0 ? multiplier : 1;
    const bool wide = outputBits >= 32;
    uint32_t maxL = 0;
    uint32_t maxR = 0;
    uint8_t* p = dest;
    int i = 0;
    if (copies == 1) {
        uint32x4_t accL = vdupq_n_u32(0);
        uint32x4_t accR = vdupq_n_u32(0);
        for (; i + 4 <= tapFrames; i += 4) {
            const int32x4x2_t z = vld2q_s32(interleavedWords + i * 2);
            accL = vmaxq_u32(accL, vreinterpretq_u32_s32(vabsq_s32(z.val[0])));
            accR = vmaxq_u32(accR, vreinterpretq_u32_s32(vabsq_s32(z.val[1])));
            if (wide) {
                vst1q_u8(p, vreinterpretq_u8_s32(vzip1q_s32(z.val[0], z.val[1])));
                vst1q_u8(p + 16, vreinterpretq_u8_s32(vzip2q_s32(z.val[0], z.val[1])));
                p += 32;
            } else {
                const int32x4_t l24 = vshrq_n_s32(z.val[0], 8);
                const int32x4_t r24 = vshrq_n_s32(z.val[1], 8);
                storeStereoInt24x4(p, vreinterpretq_u32_s32(l24), vreinterpretq_u32_s32(r24));
                p += 24;
            }
        }
        if (i > 0) {
            maxL = vmaxvq_u32(accL);
            maxR = vmaxvq_u32(accR);
        }
    }
    for (; i < tapFrames; ++i) {
        const int32_t wordL = interleavedWords[i * 2];
        const int32_t wordR = interleavedWords[i * 2 + 1];
        const uint32_t magL = wordL < 0 ? (0u - static_cast<uint32_t>(wordL)) : static_cast<uint32_t>(wordL);
        const uint32_t magR = wordR < 0 ? (0u - static_cast<uint32_t>(wordR)) : static_cast<uint32_t>(wordR);
        if (magL > maxL) maxL = magL;
        if (magR > maxR) maxR = magR;
        if (wide) {
            packHoldWideCopies(wordL, wordR, copies, p);
        } else {
            packHoldInt24Copies(wordL >> 8, wordR >> 8, copies, p);
        }
    }
    if (peakL) *peakL = static_cast<float>(static_cast<double>(maxL) * quantap::pcm::kLJUnit);
    if (peakR) *peakR = static_cast<float>(static_cast<double>(maxR) * quantap::pcm::kLJUnit);
}

float quantap_dsp_packed_max_abs_delta(
    const uint8_t* a,
    const uint8_t* b,
    int frames,
    int outputBits) {
    if (a == nullptr || b == nullptr || frames <= 0) {
        return 0;
    }
    const bool wide = outputBits >= 32;
    const int bps = wide ? 4 : 3;
    const int stride = bps * 2;
    int64_t maxd = 0;
    for (int i = 0; i < frames; ++i) {
        const uint8_t* fa = a + static_cast<int64_t>(i) * stride;
        const uint8_t* fb = b + static_cast<int64_t>(i) * stride;
        maxd = std::max(maxd, std::llabs(static_cast<int64_t>(readPackedWord(fa, bps)) - readPackedWord(fb, bps)));
        maxd = std::max(maxd, std::llabs(static_cast<int64_t>(readPackedWord(fa + bps, bps)) - readPackedWord(fb + bps, bps)));
    }
    return normalizedDelta(maxd, wide);
}

float quantap_dsp_packed_hold_tap_delta(
    const uint8_t* packed,
    const float* interleavedTap,
    int tapFrames,
    int multiplier,
    int outputBits) {
    if (packed == nullptr || interleavedTap == nullptr || tapFrames <= 0) {
        return 0;
    }
    const int copies = multiplier > 0 ? multiplier : 1;
    const bool wide = outputBits >= 32;
    const int bps = wide ? 4 : 3;
    const int stride = bps * 2;
    int64_t maxd = 0;
    for (int i = 0; i < tapFrames; ++i) {
        const int32_t latL = recoverInt24(interleavedTap[i * 2]);
        const int32_t latR = recoverInt24(interleavedTap[i * 2 + 1]);
        const int64_t wantL = wide ? (static_cast<int64_t>(latL) << 8) : latL;
        const int64_t wantR = wide ? (static_cast<int64_t>(latR) << 8) : latR;
        for (int k = 0; k < copies; ++k) {
            const int frame = i * copies + k;
            const uint8_t* sample = packed + static_cast<int64_t>(frame) * stride;
            maxd = std::max(maxd, std::llabs(static_cast<int64_t>(readPackedWord(sample, bps)) - wantL));
            maxd = std::max(maxd, std::llabs(static_cast<int64_t>(readPackedWord(sample + bps, bps)) - wantR));
        }
    }
    return normalizedDelta(maxd, wide);
}

float quantap_dsp_packed_fir_tap_delta(
    const uint8_t* packed,
    const float* interleavedTap,
    int tapFrames,
    int multiplier,
    int tapPhase,
    int outputBits) {
    if (packed == nullptr || interleavedTap == nullptr || tapFrames <= 0) {
        return 0;
    }
    const int copies = multiplier > 0 ? multiplier : 1;
    const int phase = positiveMod(tapPhase, copies);
    const bool wide = outputBits >= 32;
    const int bps = wide ? 4 : 3;
    const int stride = bps * 2;
    int64_t maxd = 0;
    for (int i = 0; i < tapFrames; ++i) {
        const int frame = i * copies + phase;
        const int32_t latL = recoverInt24(interleavedTap[i * 2]);
        const int32_t latR = recoverInt24(interleavedTap[i * 2 + 1]);
        const int64_t wantL = wide ? (static_cast<int64_t>(latL) << 8) : latL;
        const int64_t wantR = wide ? (static_cast<int64_t>(latR) << 8) : latR;
        const uint8_t* sample = packed + static_cast<int64_t>(frame) * stride;
        maxd = std::max(maxd, std::llabs(static_cast<int64_t>(readPackedWord(sample, bps)) - wantL));
        maxd = std::max(maxd, std::llabs(static_cast<int64_t>(readPackedWord(sample + bps, bps)) - wantR));
    }
    return normalizedDelta(maxd, wide);
}

namespace {
template <bool Pack32, int ShiftLeft>
inline void packStereo1(int32_t intL, int32_t intR, uint8_t*& p) {
    const int32_t wL = static_cast<int32_t>(static_cast<uint32_t>(intL) << ShiftLeft);
    const int32_t wR = static_cast<int32_t>(static_cast<uint32_t>(intR) << ShiftLeft);
    if constexpr (Pack32) {
        packInt32LE(wL, p);
        packInt32LE(wR, p + 4);
        p += 8;
    } else {
        packInt24LE(wL, p);
        packInt24LE(wR, p + 3);
        p += 6;
    }
}

template <bool Pack32, int ShiftLeft>
inline void storeStereo4(int32x4_t vl, int32x4_t vr, uint8_t*& p) {
    if constexpr (ShiftLeft > 0) {
        vl = vshlq_n_s32(vl, ShiftLeft);
        vr = vshlq_n_s32(vr, ShiftLeft);
    }
    if constexpr (Pack32) {
        vst1q_u8(p, vreinterpretq_u8_s32(vzip1q_s32(vl, vr)));
        vst1q_u8(p + 16, vreinterpretq_u8_s32(vzip2q_s32(vl, vr)));
        p += 32;
    } else {
        storeStereoInt24x4(p, vreinterpretq_u32_s32(vl), vreinterpretq_u32_s32(vr));
        p += 24;
    }
}

template <bool Pack32, int ShiftLeft, typename Pack4Fn, typename Pack1Fn, typename RollbackFn, typename CommitFn>
inline bool packStereoNeonDriver(
    const double* left,
    const double* right,
    int frames,
    uint8_t* p,
    float* peakL,
    float* peakR,
    Pack4Fn&& pack4,
    Pack1Fn&& pack1,
    RollbackFn&& rollback,
    CommitFn&& commit) {
    const uint64x2_t vExpMask = vdupq_n_u64(0x7FF0000000000000ULL);
    uint64x2_t vNonFinite = vdupq_n_u64(0);
    float64x2_t vPeakL = vdupq_n_f64(0.0);
    float64x2_t vPeakR = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float64x2_t sl0 = vld1q_f64(left + i);
        const float64x2_t sl1 = vld1q_f64(left + i + 2);
        const float64x2_t sr0 = vld1q_f64(right + i);
        const float64x2_t sr1 = vld1q_f64(right + i + 2);
        vPeakL = vmaxq_f64(vPeakL, vmaxq_f64(vabsq_f64(sl0), vabsq_f64(sl1)));
        vPeakR = vmaxq_f64(vPeakR, vmaxq_f64(vabsq_f64(sr0), vabsq_f64(sr1)));
        const uint64x2_t nf0 = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(sl0), vExpMask), vExpMask);
        const uint64x2_t nf1 = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(sl1), vExpMask), vExpMask);
        const uint64x2_t nf2 = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(sr0), vExpMask), vExpMask);
        const uint64x2_t nf3 = vceqq_u64(vandq_u64(vreinterpretq_u64_f64(sr1), vExpMask), vExpMask);
        vNonFinite = vorrq_u64(vNonFinite, vorrq_u64(vorrq_u64(nf0, nf1), vorrq_u64(nf2, nf3)));
        pack4(sl0, sl1, sr0, sr1, p);
    }
    for (; i < frames; ++i) {
        const double sl = left[i];
        const double sr = right[i];
        if (!std::isfinite(sl) || !std::isfinite(sr)) {
            vNonFinite = vdupq_n_u64(1);
        } else {
            vPeakL = vmaxq_f64(vPeakL, vdupq_n_f64(std::fabs(sl)));
            vPeakR = vmaxq_f64(vPeakR, vdupq_n_f64(std::fabs(sr)));
        }
        const int32x2_t q = pack1(sl, sr);
        packStereo1<Pack32, ShiftLeft>(vget_lane_s32(q, 0), vget_lane_s32(q, 1), p);
    }
    if ((vgetq_lane_u64(vNonFinite, 0) | vgetq_lane_u64(vNonFinite, 1)) != 0) {
        rollback();
        return false;
    }
    if (peakL) *peakL = static_cast<float>(std::max(vgetq_lane_f64(vPeakL, 0), vgetq_lane_f64(vPeakL, 1)));
    if (peakR) *peakR = static_cast<float>(std::max(vgetq_lane_f64(vPeakR, 0), vgetq_lane_f64(vPeakR, 1)));
    commit();
    return true;
}

template <bool Pack32, int ShiftLeft, bool Shaped>
inline bool packHPTPDF(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* p,
    double scale,
    double minv,
    double maxv,
    float* peakL,
    float* peakR) {
    if constexpr (!Shaped) {
        state->errorHistoryL = 0.0;
        state->errorHistoryR = 0.0;
    }
    const uint32_t savedRng = state->ditherState;
    const double savedPrevL = state->prevRandL;
    const double savedPrevR = state->prevRandR;
    const double savedErrL = state->errorHistoryL;
    const double savedErrR = state->errorHistoryR;

    uint32_t rng = savedRng;
    const float64x2_t vScale = vdupq_n_f64(scale);
    const float64x2_t vMin = vdupq_n_f64(minv);
    const float64x2_t vMax = vdupq_n_f64(maxv);
    const float64x2_t vErrMin = vdupq_n_f64(-kErrorClamp);
    const float64x2_t vErrMax = vdupq_n_f64(kErrorClamp);
    float64x2_t vPrev = {savedPrevL, savedPrevR};
    float64x2_t vErr = {savedErrL, savedErrR};

    auto stepSample = [&](double sL, double sR) -> int32x2_t {
        const float64x2_t vRand = quantap::ditherUniformPairNeon(rng);
        const float64x2_t vScaled = vmulq_f64(float64x2_t{sL, sR}, vScale);
        const float64x2_t vIdeal = Shaped ? vsubq_f64(vScaled, vErr) : vScaled;
        const float64x2_t vQ =
            vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vIdeal, vsubq_f64(vRand, vPrev)))));
        vPrev = vRand;
        if constexpr (Shaped) {
            vErr = vminq_f64(vErrMax, vmaxq_f64(vErrMin, vsubq_f64(vQ, vIdeal)));
        }
        return vmovn_s64(vcvtq_s64_f64(vQ));
    };

    return packStereoNeonDriver<Pack32, ShiftLeft>(
        left, right, frames, p, peakL, peakR,
        [&](float64x2_t sl0, float64x2_t sl1, float64x2_t sr0, float64x2_t sr1, uint8_t*& dst) {
            if constexpr (!Shaped) {
                // Preserve exact L-then-R LCG draw sequence per frame using NEON UCVTF #32 pairs.
                const float64x2_t u0 = quantap::ditherUniformPairNeon(rng);
                const float64x2_t u1 = quantap::ditherUniformPairNeon(rng);
                const float64x2_t u2 = quantap::ditherUniformPairNeon(rng);
                const float64x2_t u3 = quantap::ditherUniformPairNeon(rng);
                const float64x2_t rL0 = vuzp1q_f64(u0, u1);
                const float64x2_t rR0 = vuzp2q_f64(u0, u1);
                const float64x2_t rL1 = vuzp1q_f64(u2, u3);
                const float64x2_t rR1 = vuzp2q_f64(u2, u3);
                const float64x2_t prevL0 = vextq_f64(vdupq_laneq_f64(vPrev, 0), rL0, 1);
                const float64x2_t prevR0 = vextq_f64(vdupq_laneq_f64(vPrev, 1), rR0, 1);
                const float64x2_t prevL1 = vextq_f64(rL0, rL1, 1);
                const float64x2_t prevR1 = vextq_f64(rR0, rR1, 1);
                const float64x2_t ql0 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sl0, vScale), vsubq_f64(rL0, prevL0)))));
                const float64x2_t ql1 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sl1, vScale), vsubq_f64(rL1, prevL1)))));
                const float64x2_t qr0 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sr0, vScale), vsubq_f64(rR0, prevR0)))));
                const float64x2_t qr1 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sr1, vScale), vsubq_f64(rR1, prevR1)))));
                vPrev = u3;
                const int32x4_t vl = vcombine_s32(vmovn_s64(vcvtq_s64_f64(ql0)), vmovn_s64(vcvtq_s64_f64(ql1)));
                const int32x4_t vr = vcombine_s32(vmovn_s64(vcvtq_s64_f64(qr0)), vmovn_s64(vcvtq_s64_f64(qr1)));
                storeStereo4<Pack32, ShiftLeft>(vl, vr, dst);
            } else {
                const int32x2_t q0 = stepSample(vgetq_lane_f64(sl0, 0), vgetq_lane_f64(sr0, 0));
                const int32x2_t q1 = stepSample(vgetq_lane_f64(sl0, 1), vgetq_lane_f64(sr0, 1));
                const int32x2_t q2 = stepSample(vgetq_lane_f64(sl1, 0), vgetq_lane_f64(sr1, 0));
                const int32x2_t q3 = stepSample(vgetq_lane_f64(sl1, 1), vgetq_lane_f64(sr1, 1));
                const int32x4_t q01 = vcombine_s32(q0, q1);
                const int32x4_t q23 = vcombine_s32(q2, q3);
                storeStereo4<Pack32, ShiftLeft>(vuzp1q_s32(q01, q23), vuzp2q_s32(q01, q23), dst);
            }
        },
        stepSample,
        [&]() {
            state->ditherState = savedRng;
            state->prevRandL = savedPrevL;
            state->prevRandR = savedPrevR;
            state->errorHistoryL = savedErrL;
            state->errorHistoryR = savedErrR;
        },
        [&]() {
            state->ditherState = rng;
            state->prevRandL = vgetq_lane_f64(vPrev, 0);
            state->prevRandR = vgetq_lane_f64(vPrev, 1);
            if constexpr (Shaped) {
                state->errorHistoryL = vgetq_lane_f64(vErr, 0);
                state->errorHistoryR = vgetq_lane_f64(vErr, 1);
            }
        });
}

template <bool Pack32, int ShiftLeft, bool IsTPDF>
inline bool packUnshapedDither(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* p,
    double scale,
    double minv,
    double maxv,
    float* peakL,
    float* peakR) {
    const uint32_t savedRng = state->ditherState;
    state->errorHistoryL = 0.0;
    state->errorHistoryR = 0.0;
    uint32_t rng = savedRng;
    const float64x2_t vScale = vdupq_n_f64(scale);
    const float64x2_t vMin = vdupq_n_f64(minv);
    const float64x2_t vMax = vdupq_n_f64(maxv);
    const float64x2_t vHalf = vdupq_n_f64(0.5);
    auto drawDitherPair = [&]() -> float64x2_t {
        if constexpr (IsTPDF) {
            return quantap::ditherTPDFPairNeon(rng);
        } else {
            return vsubq_f64(quantap::ditherUniformPairNeon(rng), vHalf);
        }
    };
    return packStereoNeonDriver<Pack32, ShiftLeft>(
        left, right, frames, p, peakL, peakR,
        [&](float64x2_t sl0, float64x2_t sl1, float64x2_t sr0, float64x2_t sr1, uint8_t*& dst) {
            const float64x2_t p0 = drawDitherPair();
            const float64x2_t p1 = drawDitherPair();
            const float64x2_t p2 = drawDitherPair();
            const float64x2_t p3 = drawDitherPair();
            const float64x2_t dL0 = vuzp1q_f64(p0, p1);
            const float64x2_t dR0 = vuzp2q_f64(p0, p1);
            const float64x2_t dL1 = vuzp1q_f64(p2, p3);
            const float64x2_t dR1 = vuzp2q_f64(p2, p3);
            const float64x2_t ql0 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sl0, vScale), dL0))));
            const float64x2_t ql1 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sl1, vScale), dL1))));
            const float64x2_t qr0 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sr0, vScale), dR0))));
            const float64x2_t qr1 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sr1, vScale), dR1))));
            const int32x4_t vl = vcombine_s32(vmovn_s64(vcvtq_s64_f64(ql0)), vmovn_s64(vcvtq_s64_f64(ql1)));
            const int32x4_t vr = vcombine_s32(vmovn_s64(vcvtq_s64_f64(qr0)), vmovn_s64(vcvtq_s64_f64(qr1)));
            storeStereo4<Pack32, ShiftLeft>(vl, vr, dst);
        },
        [&](double sl, double sr) -> int32x2_t {
            const float64x2_t vQ = vminq_f64(
                vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(float64x2_t{sl, sr}, vScale), drawDitherPair()))));
            return vmovn_s64(vcvtq_s64_f64(vQ));
        },
        [&]() { state->ditherState = savedRng; },
        [&]() { state->ditherState = rng; });
}

template <bool Pack32, int ShiftLeft, int Reg>
inline bool packMultiOrderShapedReg(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* p,
    double scale,
    double minv,
    double maxv,
    float* peakL,
    float* peakR) {
    const uint32_t savedRng = state->ditherState;
    float64x2_t savedErr[9];
    state->loadStereoState(savedErr);
    float64x2_t err[9];
    for (int k = 0; k < 9; ++k) {
        err[k] = savedErr[k];
    }
    uint32_t rng = savedRng;
    const float64x2_t vScale = vdupq_n_f64(scale);
    const float64x2_t vMin = vdupq_n_f64(minv);
    const float64x2_t vMax = vdupq_n_f64(maxv);

    auto stepScaledPair = [&](float64x2_t vScaled) -> int32x2_t {
        const float64x2_t vQ =
            quantap::Psycho16Shaper::stepStereoPairNeonReg<Reg>(vScaled, err, rng, vMin, vMax);
        return vmovn_s64(vcvtq_s64_f64(vQ));
    };

    return packStereoNeonDriver<Pack32, ShiftLeft>(
        left, right, frames, p, peakL, peakR,
        [&](float64x2_t sl0, float64x2_t sl1, float64x2_t sr0, float64x2_t sr1, uint8_t*& dst) {
            const float64x2_t sl0s = vmulq_f64(sl0, vScale);
            const float64x2_t sr0s = vmulq_f64(sr0, vScale);
            const float64x2_t sl1s = vmulq_f64(sl1, vScale);
            const float64x2_t sr1s = vmulq_f64(sr1, vScale);
            const int32x2_t q0 = stepScaledPair(vzip1q_f64(sl0s, sr0s));
            const int32x2_t q1 = stepScaledPair(vzip2q_f64(sl0s, sr0s));
            const int32x2_t q2 = stepScaledPair(vzip1q_f64(sl1s, sr1s));
            const int32x2_t q3 = stepScaledPair(vzip2q_f64(sl1s, sr1s));
            const int32x4_t q01 = vcombine_s32(q0, q1);
            const int32x4_t q23 = vcombine_s32(q2, q3);
            storeStereo4<Pack32, ShiftLeft>(vuzp1q_s32(q01, q23), vuzp2q_s32(q01, q23), dst);
        },
        [&](double sl, double sr) -> int32x2_t {
            return stepScaledPair(vmulq_f64(float64x2_t{sl, sr}, vScale));
        },
        [&]() {
            state->ditherState = savedRng;
            state->storeStereoState(savedErr);
        },
        [&]() {
            state->ditherState = rng;
            state->storeStereoState(err);
        });
}

template <bool Pack32, int ShiftLeft>
inline bool packMultiOrderShaped(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* p,
    double scale,
    double minv,
    double maxv,
    float* peakL,
    float* peakR) {
    const int reg = state->ensureRegime(state->sampleRate);
    state->sanitizePsycho16();
    switch (reg) {
    case 1:
        return packMultiOrderShapedReg<Pack32, ShiftLeft, 1>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR);
    case 2:
        return packMultiOrderShapedReg<Pack32, ShiftLeft, 2>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR);
    case 3:
        return packMultiOrderShapedReg<Pack32, ShiftLeft, 3>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR);
    case 4:
        return packMultiOrderShapedReg<Pack32, ShiftLeft, 4>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR);
    case 5:
        return packMultiOrderShapedReg<Pack32, ShiftLeft, 5>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR);
    default:
        return packMultiOrderShapedReg<Pack32, ShiftLeft, 0>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR);
    }
}

template <bool Pack32, int ShiftLeft>
void packTruncateNEON(
    const double* left,
    const double* right,
    int frames,
    uint8_t* p,
    double scale,
    double minv,
    double maxv) {
    const float64x2_t vScale = vdupq_n_f64(scale);
    const float64x2_t vMin = vdupq_n_f64(minv);
    const float64x2_t vMax = vdupq_n_f64(maxv);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float64x2_t ql0 =
            vminq_f64(vmaxq_f64(vrndaq_f64(vmulq_f64(vld1q_f64(left + i), vScale)), vMin), vMax);
        const float64x2_t ql1 =
            vminq_f64(vmaxq_f64(vrndaq_f64(vmulq_f64(vld1q_f64(left + i + 2), vScale)), vMin), vMax);
        const float64x2_t qr0 =
            vminq_f64(vmaxq_f64(vrndaq_f64(vmulq_f64(vld1q_f64(right + i), vScale)), vMin), vMax);
        const float64x2_t qr1 =
            vminq_f64(vmaxq_f64(vrndaq_f64(vmulq_f64(vld1q_f64(right + i + 2), vScale)), vMin), vMax);
        const int32x4_t il = vcombine_s32(vmovn_s64(vcvtq_s64_f64(ql0)), vmovn_s64(vcvtq_s64_f64(ql1)));
        const int32x4_t ir = vcombine_s32(vmovn_s64(vcvtq_s64_f64(qr0)), vmovn_s64(vcvtq_s64_f64(qr1)));
        storeStereo4<Pack32, ShiftLeft>(il, ir, p);
    }
    for (; i + 2 <= frames; i += 2) {
        const float64x2_t ql =
            vminq_f64(vmaxq_f64(vrndaq_f64(vmulq_f64(vld1q_f64(left + i), vScale)), vMin), vMax);
        const float64x2_t qr =
            vminq_f64(vmaxq_f64(vrndaq_f64(vmulq_f64(vld1q_f64(right + i), vScale)), vMin), vMax);
        int32x2_t il = vmovn_s64(vcvtq_s64_f64(ql));
        int32x2_t ir = vmovn_s64(vcvtq_s64_f64(qr));
        if constexpr (ShiftLeft > 0) {
            il = vshl_n_s32(il, ShiftLeft);
            ir = vshl_n_s32(ir, ShiftLeft);
        }
        if constexpr (Pack32) {
            const int32x4_t interleaved = vzip1q_s32(vcombine_s32(il, il), vcombine_s32(ir, ir));
            vst1q_u8(p, vreinterpretq_u8_s32(interleaved));
            p += 16;
        } else {
            packInt24LE(vget_lane_s32(il, 0), p);
            packInt24LE(vget_lane_s32(ir, 0), p + 3);
            packInt24LE(vget_lane_s32(il, 1), p + 6);
            packInt24LE(vget_lane_s32(ir, 1), p + 9);
            p += 12;
        }
    }
    for (; i < frames; ++i) {
        const int32_t intL = static_cast<int32_t>(
            std::max(minv, std::min(maxv, std::round(left[i] * scale))));
        const int32_t intR = static_cast<int32_t>(
            std::max(minv, std::min(maxv, std::round(right[i] * scale))));
        packStereo1<Pack32, ShiftLeft>(intL, intR, p);
    }
}

template <bool Bits32, bool Pack32, int ShiftLeft, bool Bits16 = false>
void packStereoQuantized(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* dest,
    float* peakL,
    float* peakR) {
    if (!state || !left || !right || !dest || frames <= 0) {
        if (peakL) *peakL = 0;
        if (peakR) *peakR = 0;
        return;
    }
    constexpr double scale = Bits16 ? kScale16 : (Bits32 ? kScale32 : kScale24);
    constexpr double minv = Bits16 ? kMin16 : (Bits32 ? kMin32 : kMin24);
    constexpr double maxv = Bits16 ? kMax16 : (Bits32 ? kMax32 : kMax24);
    uint8_t* p = dest;
    if constexpr (!Bits32) {
        if (useMultiOrderShaper(state, Bits16, Bits32)) {
            if (packMultiOrderShaped<Pack32, ShiftLeft>(
                    state, left, right, frames, p, scale, minv, maxv, peakL, peakR)) {
                return;
            }
            (void)scanFinitePeaksDoubles(left, right, frames, peakL, peakR);
            for (int i = 0; i < frames; ++i) {
                const double sL = std::isfinite(left[i]) ? left[i] : 0.0;
                const double sR = std::isfinite(right[i]) ? right[i] : 0.0;
                const int32_t qL = state->step(sL * scale, 0, state->sampleRate, state->ditherState, minv, maxv, 0);
                const int32_t qR = state->step(sR * scale, 1, state->sampleRate, state->ditherState, minv, maxv, 0);
                packStereo1<Pack32, ShiftLeft>(qL, qR, p);
            }
            return;
        }
    }
    if (std::isfinite(state->errorHistoryL) && std::isfinite(state->errorHistoryR)) {
        if (state->mode == quantapDitherModeHPTPDFShaped ||
            state->mode == quantapDitherModePsychoacoustic) {
            if (packHPTPDF<Pack32, ShiftLeft, true>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR)) {
                return;
            }
        } else if (state->mode == quantapDitherModeHPTPDF) {
            if (packHPTPDF<Pack32, ShiftLeft, false>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR)) {
                return;
            }
        } else if (state->mode == quantapDitherModeTPDF) {
            if (packUnshapedDither<Pack32, ShiftLeft, true>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR)) {
                return;
            }
        } else if (state->mode == quantapDitherModeRPDF) {
            if (packUnshapedDither<Pack32, ShiftLeft, false>(state, left, right, frames, p, scale, minv, maxv, peakL, peakR)) {
                return;
            }
        }
    }
    const bool allFinite = scanFinitePeaksDoubles(left, right, frames, peakL, peakR);
    if (allFinite && std::isfinite(state->errorHistoryL) && std::isfinite(state->errorHistoryR)) {
        if (state->mode == quantapDitherModeTruncate) {
            state->errorHistoryL = 0.0;
            state->errorHistoryR = 0.0;
            packTruncateNEON<Pack32, ShiftLeft>(left, right, frames, p, scale, minv, maxv);
            return;
        }
    }
    for (int i = 0; i < frames; ++i) {
        if constexpr (Bits16) {
            const int16_t sL = quantap_dsp_quantizer_state_quantize16(state, left[i], 0);
            const int16_t sR = quantap_dsp_quantizer_state_quantize16(state, right[i], 1);
            packStereo1<Pack32, ShiftLeft>(sL, sR, p);
        } else {
            const double outL = std::isfinite(left[i]) ? left[i] : 0.0;
            const double outR = std::isfinite(right[i]) ? right[i] : 0.0;
            const int32_t intL = quantap_dsp_quantizer_quantize_sample(
                &state->ditherState, &state->prevRandL, &state->errorHistoryL, state->mode, outL, Bits32 ? 1 : 0);
            const int32_t intR = quantap_dsp_quantizer_quantize_sample(
                &state->ditherState, &state->prevRandR, &state->errorHistoryR, state->mode, outR, Bits32 ? 1 : 0);
            packStereo1<Pack32, ShiftLeft>(intL, intR, p);
        }
    }
}
} // namespace

void quantap_dsp_quantizer_state_pack_stereo24(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* dest,
    float* peakL,
    float* peakR) {
    packStereoQuantized<false, false, 0>(state, left, right, frames, dest, peakL, peakR);
}

void packStereo24In32(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* dest,
    float* peakL,
    float* peakR) {
    packStereoQuantized<false, true, 8>(state, left, right, frames, dest, peakL, peakR);
}

void quantap_dsp_quantizer_state_pack_stereo32(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* dest,
    float* peakL,
    float* peakR) {
    packStereoQuantized<true, true, 0>(state, left, right, frames, dest, peakL, peakR);
}

void packStereo16(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    bool pack32,
    uint8_t* dest,
    float* peakL,
    float* peakR) {
    if (pack32) {
        packStereoQuantized<false, true, 16, true>(state, left, right, frames, dest, peakL, peakR);
    } else {
        packStereoQuantized<false, false, 8, true>(state, left, right, frames, dest, peakL, peakR);
    }
}

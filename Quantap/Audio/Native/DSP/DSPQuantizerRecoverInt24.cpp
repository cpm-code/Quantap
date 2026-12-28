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
    float pL = 0;
    float pR = 0;
    uint8_t* p = dest;
    for (int i = 0; i < tapFrames; ++i) {
        const int32_t wordL = interleavedWords[i * 2];
        const int32_t wordR = interleavedWords[i * 2 + 1];
        const float fL = static_cast<float>(static_cast<double>(wordL) * quantap::pcm::kInt32UnitF);
        const float fR = static_cast<float>(static_cast<double>(wordR) * quantap::pcm::kInt32UnitF);
        pL = foldPeak(pL, fL);
        pR = foldPeak(pR, fR);
        if (wide) {
            packHoldWideCopies(wordL, wordR, copies, p);
        } else {
            packHoldInt24Copies(wordL >> 8, wordR >> 8, copies, p);
        }
    }
    if (peakL) *peakL = pL;
    if (peakR) *peakR = pR;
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
        const int32x4x2_t z{{vl, vr}};
        vst2q_s32(reinterpret_cast<int32_t*>(p), z);
        p += 32;
    } else {
        storeStereoInt24x4(p, vreinterpretq_u32_s32(vl), vreinterpretq_u32_s32(vr));
        p += 24;
    }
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
    const uint64x2_t vExpMask = vdupq_n_u64(0x7FF0000000000000ULL);
    uint64x2_t vNonFinite = vdupq_n_u64(0);
    float64x2_t vPeakL = vdupq_n_f64(0.0);
    float64x2_t vPeakR = vdupq_n_f64(0.0);
    float64x2_t vPrev = {savedPrevL, savedPrevR};
    float64x2_t vErr = {savedErrL, savedErrR};

    auto stepSample = [&](double sL, double sR) -> int32x2_t {
        const double rL = quantap::ditherUniform(rng);
        const double rR = quantap::ditherUniform(rng);
        const float64x2_t vRand = {rL, rR};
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

        if constexpr (!Shaped) {
            // Preserve exact L-then-R LCG draw sequence per frame using contiguous loads.
            const double rl0 = quantap::ditherUniform(rng);
            const double rr0 = quantap::ditherUniform(rng);
            const double rl1 = quantap::ditherUniform(rng);
            const double rr1 = quantap::ditherUniform(rng);
            const double rl2 = quantap::ditherUniform(rng);
            const double rr2 = quantap::ditherUniform(rng);
            const double rl3 = quantap::ditherUniform(rng);
            const double rr3 = quantap::ditherUniform(rng);
            const float64x2_t rL0 = {rl0, rl1};
            const float64x2_t rL1 = {rl2, rl3};
            const float64x2_t rR0 = {rr0, rr1};
            const float64x2_t rR1 = {rr2, rr3};
            const float64x2_t prevL0 = {vgetq_lane_f64(vPrev, 0), rl0};
            const float64x2_t prevR0 = {vgetq_lane_f64(vPrev, 1), rr0};
            const float64x2_t prevL1 = {rl1, rl2};
            const float64x2_t prevR1 = {rr1, rr2};
            const float64x2_t ql0 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sl0, vScale), vsubq_f64(rL0, prevL0)))));
            const float64x2_t ql1 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sl1, vScale), vsubq_f64(rL1, prevL1)))));
            const float64x2_t qr0 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sr0, vScale), vsubq_f64(rR0, prevR0)))));
            const float64x2_t qr1 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sr1, vScale), vsubq_f64(rR1, prevR1)))));
            vPrev = {rl3, rr3};
            const int32x4_t vl = vcombine_s32(vmovn_s64(vcvtq_s64_f64(ql0)), vmovn_s64(vcvtq_s64_f64(ql1)));
            const int32x4_t vr = vcombine_s32(vmovn_s64(vcvtq_s64_f64(qr0)), vmovn_s64(vcvtq_s64_f64(qr1)));
            storeStereo4<Pack32, ShiftLeft>(vl, vr, p);
        } else {
            const int32x2_t q0 = stepSample(vgetq_lane_f64(sl0, 0), vgetq_lane_f64(sr0, 0));
            const int32x2_t q1 = stepSample(vgetq_lane_f64(sl0, 1), vgetq_lane_f64(sr0, 1));
            const int32x2_t q2 = stepSample(vgetq_lane_f64(sl1, 0), vgetq_lane_f64(sr1, 0));
            const int32x2_t q3 = stepSample(vgetq_lane_f64(sl1, 1), vgetq_lane_f64(sr1, 1));
            const int32x4_t q01 = vcombine_s32(q0, q1);
            const int32x4_t q23 = vcombine_s32(q2, q3);
            const int32x4_t vl = vuzp1q_s32(q01, q23);
            const int32x4_t vr = vuzp2q_s32(q01, q23);
            storeStereo4<Pack32, ShiftLeft>(vl, vr, p);
        }
    }
    for (; i < frames; ++i) {
        const double sl = left[i];
        const double sr = right[i];
        if (!std::isfinite(sl) || !std::isfinite(sr)) {
            vNonFinite = vdupq_n_u64(1);
        } else {
            const float64x2_t vSL = vdupq_n_f64(std::fabs(sl));
            const float64x2_t vSR = vdupq_n_f64(std::fabs(sr));
            vPeakL = vmaxq_f64(vPeakL, vSL);
            vPeakR = vmaxq_f64(vPeakR, vSR);
        }
        const int32x2_t q = stepSample(sl, sr);
        packStereo1<Pack32, ShiftLeft>(vget_lane_s32(q, 0), vget_lane_s32(q, 1), p);
    }
    if ((vgetq_lane_u64(vNonFinite, 0) | vgetq_lane_u64(vNonFinite, 1)) != 0) {
        state->ditherState = savedRng;
        state->prevRandL = savedPrevL;
        state->prevRandR = savedPrevR;
        state->errorHistoryL = savedErrL;
        state->errorHistoryR = savedErrR;
        return false;
    }
    if (peakL) *peakL = static_cast<float>(std::max(vgetq_lane_f64(vPeakL, 0), vgetq_lane_f64(vPeakL, 1)));
    if (peakR) *peakR = static_cast<float>(std::max(vgetq_lane_f64(vPeakR, 0), vgetq_lane_f64(vPeakR, 1)));
    state->ditherState = rng;
    state->prevRandL = vgetq_lane_f64(vPrev, 0);
    state->prevRandR = vgetq_lane_f64(vPrev, 1);
    if constexpr (Shaped) {
        state->errorHistoryL = vgetq_lane_f64(vErr, 0);
        state->errorHistoryR = vgetq_lane_f64(vErr, 1);
    }
    return true;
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
    const uint64x2_t vExpMask = vdupq_n_u64(0x7FF0000000000000ULL);
    uint64x2_t vNonFinite = vdupq_n_u64(0);
    float64x2_t vPeakL = vdupq_n_f64(0.0);
    float64x2_t vPeakR = vdupq_n_f64(0.0);
    auto drawDither = [&]() -> double {
        if constexpr (IsTPDF) {
            return quantap::ditherUniform(rng) - quantap::ditherUniform(rng);
        } else {
            return quantap::ditherUniform(rng) - 0.5;
        }
    };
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

        const double dl0 = drawDither();
        const double dr0 = drawDither();
        const double dl1 = drawDither();
        const double dr1 = drawDither();
        const double dl2 = drawDither();
        const double dr2 = drawDither();
        const double dl3 = drawDither();
        const double dr3 = drawDither();
        const float64x2_t dL0 = {dl0, dl1};
        const float64x2_t dL1 = {dl2, dl3};
        const float64x2_t dR0 = {dr0, dr1};
        const float64x2_t dR1 = {dr2, dr3};
        const float64x2_t ql0 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sl0, vScale), dL0))));
        const float64x2_t ql1 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sl1, vScale), dL1))));
        const float64x2_t qr0 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sr0, vScale), dR0))));
        const float64x2_t qr1 = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(sr1, vScale), dR1))));
        const int32x4_t vl = vcombine_s32(vmovn_s64(vcvtq_s64_f64(ql0)), vmovn_s64(vcvtq_s64_f64(ql1)));
        const int32x4_t vr = vcombine_s32(vmovn_s64(vcvtq_s64_f64(qr0)), vmovn_s64(vcvtq_s64_f64(qr1)));
        storeStereo4<Pack32, ShiftLeft>(vl, vr, p);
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
        const double dL = drawDither();
        const double dR = drawDither();
        const float64x2_t vQ = vminq_f64(
            vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(float64x2_t{sl, sr}, vScale), float64x2_t{dL, dR}))));
        const int32x2_t q = vmovn_s64(vcvtq_s64_f64(vQ));
        packStereo1<Pack32, ShiftLeft>(vget_lane_s32(q, 0), vget_lane_s32(q, 1), p);
    }
    if ((vgetq_lane_u64(vNonFinite, 0) | vgetq_lane_u64(vNonFinite, 1)) != 0) {
        state->ditherState = savedRng;
        return false;
    }
    if (peakL) *peakL = static_cast<float>(std::max(vgetq_lane_f64(vPeakL, 0), vgetq_lane_f64(vPeakL, 1)));
    if (peakR) *peakR = static_cast<float>(std::max(vgetq_lane_f64(vPeakR, 0), vgetq_lane_f64(vPeakR, 1)));
    state->ditherState = rng;
    return true;
}

template <bool Pack32, int ShiftLeft>
inline void packPsycho16(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* p) {
    constexpr double kScale16 = 32768.0;
    constexpr double kMin16 = -32768.0;
    constexpr double kMax16 = 32767.0;
    const bool useOrder9 = state->sampleRate <= 48000.0;
    const int order = useOrder9 ? 9 : 3;
    static constexpr double kW9At44k[9] = {
        2.412, -3.370, 3.937, -4.174, 3.353, -2.205, 1.281, -0.569, 0.0847};
    static constexpr double kW9At48k[9] = {
        2.2374, -2.9301, 3.3105, -3.4188, 2.6810, -1.7204, 0.9712, -0.4150, 0.0598};
    const double* w9 = state->sampleRate <= 46000.0 ? kW9At44k : kW9At48k;
    static constexpr double kF3[3] = {1.623, -0.982, 0.109};
    uint32_t rng = state->ditherState;
    for (int k = 0; k < order; ++k) {
        if (!std::isfinite(state->psychoErrL[k])) state->psychoErrL[k] = 0.0;
        if (!std::isfinite(state->psychoErrR[k])) state->psychoErrR[k] = 0.0;
    }
    float64x2_t err[9]{};
    for (int k = 0; k < order; ++k) {
        err[k] = float64x2_t{state->psychoErrL[k], state->psychoErrR[k]};
    }
    const float64x2_t vScale = vdupq_n_f64(kScale16);
    const float64x2_t vMin = vdupq_n_f64(kMin16);
    const float64x2_t vMax = vdupq_n_f64(kMax16);
    const float64x2_t vErrMin = vdupq_n_f64(-kErrorClamp);
    const float64x2_t vErrMax = vdupq_n_f64(kErrorClamp);
    auto stepSample = [&](double sL, double sR) -> int32x2_t {
        const double tL = quantap::ditherUniform(rng) - quantap::ditherUniform(rng);
        const double tR = quantap::ditherUniform(rng) - quantap::ditherUniform(rng);
        const float64x2_t vS = {std::isfinite(sL) ? sL : 0.0, std::isfinite(sR) ? sR : 0.0};
        float64x2_t fb = vdupq_n_f64(0.0);
        if (useOrder9) {
            for (int k = 0; k < 9; ++k) {
                fb = vfmaq_n_f64(fb, err[k], w9[k]);
            }
        } else {
            for (int k = 0; k < 3; ++k) {
                fb = vfmaq_n_f64(fb, err[k], kF3[k]);
            }
        }
        const float64x2_t vIdeal = vsubq_f64(vmulq_f64(vS, vScale), fb);
        const float64x2_t vQ = vminq_f64(
            vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vIdeal, float64x2_t{tL, tR}))));
        const float64x2_t rawErr = vminq_f64(vErrMax, vmaxq_f64(vErrMin, vsubq_f64(vQ, vIdeal)));
        for (int k = order - 1; k > 0; --k) {
            err[k] = err[k - 1];
        }
        err[0] = rawErr;
        return vmovn_s64(vcvtq_s64_f64(vQ));
    };
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const int32x2_t q0 = stepSample(left[i], right[i]);
        const int32x2_t q1 = stepSample(left[i + 1], right[i + 1]);
        const int32x2_t q2 = stepSample(left[i + 2], right[i + 2]);
        const int32x2_t q3 = stepSample(left[i + 3], right[i + 3]);
        const int32x4_t q01 = vcombine_s32(q0, q1);
        const int32x4_t q23 = vcombine_s32(q2, q3);
        const int32x4_t vl = vuzp1q_s32(q01, q23);
        const int32x4_t vr = vuzp2q_s32(q01, q23);
        storeStereo4<Pack32, ShiftLeft>(vl, vr, p);
    }
    for (; i < frames; ++i) {
        const int32x2_t q = stepSample(left[i], right[i]);
        packStereo1<Pack32, ShiftLeft>(vget_lane_s32(q, 0), vget_lane_s32(q, 1), p);
    }
    state->ditherState = rng;
    for (int k = 0; k < order; ++k) {
        state->psychoErrL[k] = vgetq_lane_f64(err[k], 0);
        state->psychoErrR[k] = vgetq_lane_f64(err[k], 1);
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
    if constexpr (!Pack32) {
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
            const int32x2x2_t z{{il, ir}};
            vst2_s32(reinterpret_cast<int32_t*>(p), z);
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
    constexpr double scale = Bits16 ? 32768.0 : (Bits32 ? kScale32 : kScale24);
    constexpr double minv = Bits16 ? -32768.0 : (Bits32 ? kMin32 : kMin24);
    constexpr double maxv = Bits16 ? 32767.0 : (Bits32 ? kMax32 : kMax24);
    uint8_t* p = dest;
    if constexpr (Bits16) {
        if (state->mode == quantapDitherModePsychoacoustic &&
            state->outputBits <= 16 && state->sampleRate <= 96000.0) {
            (void)scanFinitePeaksDoubles(left, right, frames, peakL, peakR);
            packPsycho16<Pack32, ShiftLeft>(state, left, right, frames, p);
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

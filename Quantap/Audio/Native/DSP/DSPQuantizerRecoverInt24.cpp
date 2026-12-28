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
inline void packHPTPDF(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* p,
    double scale,
    double minv,
    double maxv) {
    if constexpr (!Shaped) {
        state->errorHistoryL = 0.0;
        state->errorHistoryR = 0.0;
    }
    uint32_t rng = state->ditherState;
    const float64x2_t vScale = vdupq_n_f64(scale);
    const float64x2_t vMin = vdupq_n_f64(minv);
    const float64x2_t vMax = vdupq_n_f64(maxv);
    const float64x2_t vErrMin = vdupq_n_f64(-kErrorClamp);
    const float64x2_t vErrMax = vdupq_n_f64(kErrorClamp);
    float64x2_t vPrev = {state->prevRandL, state->prevRandR};
    float64x2_t vErr = {state->errorHistoryL, state->errorHistoryR};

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
    state->prevRandL = vgetq_lane_f64(vPrev, 0);
    state->prevRandR = vgetq_lane_f64(vPrev, 1);
    if constexpr (Shaped) {
        state->errorHistoryL = vgetq_lane_f64(vErr, 0);
        state->errorHistoryR = vgetq_lane_f64(vErr, 1);
    }
}

template <bool Pack32, int ShiftLeft, bool IsTPDF>
inline void packUnshapedDither(
    QuantapDSPQuantizerState* state,
    const double* left,
    const double* right,
    int frames,
    uint8_t* p,
    double scale,
    double minv,
    double maxv) {
    state->errorHistoryL = 0.0;
    state->errorHistoryR = 0.0;
    uint32_t rng = state->ditherState;
    const float64x2_t vScale = vdupq_n_f64(scale);
    const float64x2_t vMin = vdupq_n_f64(minv);
    const float64x2_t vMax = vdupq_n_f64(maxv);
    auto stepSample = [&](double sL, double sR) -> int32x2_t {
        double dL = 0.0;
        double dR = 0.0;
        if constexpr (IsTPDF) {
            dL = quantap::ditherUniform(rng) - quantap::ditherUniform(rng);
            dR = quantap::ditherUniform(rng) - quantap::ditherUniform(rng);
        } else {
            dL = quantap::ditherUniform(rng) - 0.5;
            dR = quantap::ditherUniform(rng) - 0.5;
        }
        const float64x2_t vD = {dL, dR};
        const float64x2_t vQ = vminq_f64(
            vMax, vmaxq_f64(vMin, vrndaq_f64(vaddq_f64(vmulq_f64(float64x2_t{sL, sR}, vScale), vD))));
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
    static constexpr double kW9[9] = {
        2.412, -3.370, 3.937, -4.174, 3.353, -2.205, 1.281, -0.569, 0.0847};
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
                fb = vfmaq_n_f64(fb, err[k], kW9[k]);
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
    const bool allFinite = scanFinitePeaksDoubles(left, right, frames, peakL, peakR);
    uint8_t* p = dest;
    if constexpr (Bits16) {
        if (state->mode == quantapDitherModePsychoacoustic &&
            state->outputBits <= 16 && state->sampleRate <= 96000.0) {
            packPsycho16<Pack32, ShiftLeft>(state, left, right, frames, p);
            return;
        }
    }
    if (allFinite && std::isfinite(state->errorHistoryL) && std::isfinite(state->errorHistoryR)) {
        if (state->mode == quantapDitherModeTruncate) {
            state->errorHistoryL = 0.0;
            state->errorHistoryR = 0.0;
            packTruncateNEON<Pack32, ShiftLeft>(left, right, frames, p, scale, minv, maxv);
            return;
        }
        if (state->mode == quantapDitherModeHPTPDFShaped ||
            state->mode == quantapDitherModePsychoacoustic) {
            packHPTPDF<Pack32, ShiftLeft, true>(state, left, right, frames, p, scale, minv, maxv);
            return;
        }
        if (state->mode == quantapDitherModeHPTPDF) {
            packHPTPDF<Pack32, ShiftLeft, false>(state, left, right, frames, p, scale, minv, maxv);
            return;
        }
        if (state->mode == quantapDitherModeTPDF) {
            packUnshapedDither<Pack32, ShiftLeft, true>(state, left, right, frames, p, scale, minv, maxv);
            return;
        }
        if (state->mode == quantapDitherModeRPDF) {
            packUnshapedDither<Pack32, ShiftLeft, false>(state, left, right, frames, p, scale, minv, maxv);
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

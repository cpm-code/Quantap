#include "DSPQuantizer.h"
#include "DSPQuantizerInternal.hpp"
#include "QuantapDither.hpp"
#include "QuantapNow.h"
#include "QuantapRTLog.h"

#include <arm_neon.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <cstring>
#include <os/lock.h>
#include <time.h>

namespace {
constexpr uint64_t kPeakNonFiniteLogThrottleNs = 1500000000ull;
} // namespace

static double nextUniform(QuantapDSPQuantizerState* q) {
    return quantap::ditherUniform(q->ditherState);
}

static double noiseForChannel(QuantapDSPQuantizerState* q, double* prevRand) {
    switch (q->mode) {
    case quantapDitherModeTruncate:
        return 0.0;
    case quantapDitherModeRPDF:
        return nextUniform(q) - 0.5;
    case quantapDitherModeTPDF:
        return nextUniform(q) - nextUniform(q);
    default: {
        const double r = nextUniform(q);
        const double t = r - *prevRand;
        *prevRand = r;
        return t;
    }
    }
}

static int32_t finishQuantize(
    QuantapDSPQuantizerState* q,
    double sample,
    double tpdf,
    double* errorHistory,
    double scale,
    double minv,
    double maxv) {
    const bool shape =
        q->mode == quantapDitherModeHPTPDFShaped || q->mode == quantapDitherModePsychoacoustic;
    // Scrub NaN/Inf before `std::min`/`std::max` and `int32_t` cast so non-finite input quantizes to 0 without poisoning shaper history.
    if (!std::isfinite(sample)) {
        sample = 0.0;
    }
    if (!std::isfinite(*errorHistory)) {
        *errorHistory = 0.0;
    }
    const double hist = shape ? *errorHistory : 0.0;
    const double ideal = (sample * scale) - hist;
    const double dithered = ideal + tpdf;
    const double clipped = std::max(minv, std::min(maxv, std::round(dithered)));
    const int32_t quantized = static_cast<int32_t>(clipped);
    if (shape) {
        const double rawError = static_cast<double>(quantized) - ideal;
        *errorHistory = std::max(-kErrorClamp, std::min(kErrorClamp, rawError));
    } else {
        *errorHistory = 0.0;
    }
    return quantized;
}

QuantapDSPQuantizerState* quantap_dsp_quantizer_create(uint32_t seed) {
    auto q = std::make_unique<QuantapDSPQuantizerState>();
    q->ditherState = seed;
    return q.release();
}

void quantap_dsp_quantizer_state_destroy(QuantapDSPQuantizerState* state) {
    auto owned = std::unique_ptr<QuantapDSPQuantizerState>(state);
}

void quantap_dsp_quantizer_state_set_dither(QuantapDSPQuantizerState* state, QuantapDitherMode mode) {
    if (!state || state->mode == mode) {
        return;
    }
    state->mode = mode;
    state->prevRandL = 0.0;
    state->prevRandR = 0.0;
    state->errorHistoryL = 0.0;
    state->errorHistoryR = 0.0;
    for (int i = 0; i < 9; ++i) {
        state->psychoErrL[i] = 0.0;
        state->psychoErrR[i] = 0.0;
    }
}

void quantap_dsp_quantizer_state_set_format(
    QuantapDSPQuantizerState* state, int outputBits, double sampleRate) {
    if (!state) {
        return;
    }
    const int prevBits = state->outputBits;
    const double prevRate = state->sampleRate;
    const auto regimeOf = [](double r) { return r <= 46000.0 ? 0 : (r <= 48000.0 ? 1 : (r <= 96000.0 ? 2 : 3)); };
    state->outputBits = outputBits > 0 ? outputBits : 24;
    if (std::isfinite(sampleRate) && sampleRate > 0.0) {
        state->sampleRate = sampleRate;
    }
    if (state->outputBits != prevBits || regimeOf(state->sampleRate) != regimeOf(prevRate)) {
        for (int i = 0; i < 9; ++i) {
            state->psychoErrL[i] = 0.0;
            state->psychoErrR[i] = 0.0;
        }
    }
}

int16_t quantap_dsp_quantizer_state_quantize16(
    QuantapDSPQuantizerState* state, double sample, int channel) {
    if (!state) {
        return 0;
    }
    double* prevRand = (channel == 0) ? &state->prevRandL : &state->prevRandR;
    double* errHist = (channel == 0) ? &state->errorHistoryL : &state->errorHistoryR;
    const bool usePsycho48 = state->mode == quantapDitherModePsychoacoustic &&
                             state->outputBits <= 16 && state->sampleRate <= 48000.0;
    const bool usePsycho96 = state->mode == quantapDitherModePsychoacoustic &&
                             state->outputBits <= 16 && state->sampleRate > 48000.0 && state->sampleRate <= 96000.0;
    constexpr double kScale16 = 32768.0;
    constexpr double kMin16 = -32768.0;
    constexpr double kMax16 = 32767.0;
    if (!usePsycho48 && !usePsycho96) {
        const double dither = noiseForChannel(state, prevRand);
        return static_cast<int16_t>(finishQuantize(state, sample, dither, errHist, kScale16, kMin16, kMax16));
    }
    const double tpdf = nextUniform(state) - nextUniform(state);
    double* e = (channel == 0) ? state->psychoErrL : state->psychoErrR;
    const double clean = std::isfinite(sample) ? sample : 0.0;
    const int order = usePsycho48 ? 9 : 3;
    for (int k = 0; k < order; ++k) {
        if (!std::isfinite(e[k])) {
            e[k] = 0.0;
        }
    }
    double fb = 0.0;
    if (usePsycho48) {
        // 9th-order Wannamaker Modified E-weighted shapers tuned separately for 44.1 kHz and 48 kHz.
        static constexpr double kW9At44k[9] = {
            2.412, -3.370, 3.937, -4.174, 3.353, -2.205, 1.281, -0.569, 0.0847};
        static constexpr double kW9At48k[9] = {
            2.2374, -2.9301, 3.3105, -3.4188, 2.6810, -1.7204, 0.9712, -0.4150, 0.0598};
        const double* w = state->sampleRate <= 46000.0 ? kW9At44k : kW9At48k;
        for (int k = 0; k < 9; ++k) {
            fb += w[k] * e[k];
        }
    } else {
        // 3rd-order ultrasonic shaper for 88.2/96 kHz 16-bit.
        static constexpr double kF3[3] = {1.623, -0.982, 0.109};
        for (int k = 0; k < 3; ++k) {
            fb += kF3[k] * e[k];
        }
    }
    const double ideal = (clean * kScale16) - fb;
    const double clipped = std::max(kMin16, std::min(kMax16, std::round(ideal + tpdf)));
    const int16_t quantized = static_cast<int16_t>(clipped);
    const double rawErr = std::max(-kErrorClamp, std::min(kErrorClamp, static_cast<double>(quantized) - ideal));
    for (int k = order - 1; k > 0; --k) {
        e[k] = e[k - 1];
    }
    e[0] = rawErr;
    return quantized;
}

int32_t quantap_dsp_quantizer_quantize_sample(
    uint32_t* ditherState,
    double* prevRand,
    double* errorHistory,
    QuantapDitherMode mode,
    double sample,
    int bits32) {
    if (!ditherState || !prevRand || !errorHistory) {
        return 0;
    }
    QuantapDSPQuantizerState q{};
    q.ditherState = *ditherState;
    q.mode = mode;
    const double tpdf = noiseForChannel(&q, prevRand);
    const bool wide = bits32 != 0;
    const int32_t word = finishQuantize(
        &q,
        sample,
        tpdf,
        errorHistory,
        wide ? kScale32 : kScale24,
        wide ? kMin32 : kMin24,
        wide ? kMax32 : kMax24);
    *ditherState = q.ditherState;
    return word;
}

static void notePeakNonFinite(int frames, int dirty, double peakL, double peakR) {
    if (!quantap_rt_log_allows(quantapLogAmountQuiet)) {
        return;
    }
    static std::atomic<uint64_t> s_lastNs{0};
    const uint64_t now = quantap_now_ns();
    const uint64_t prev = s_lastNs.load(std::memory_order_relaxed);
    if (prev != 0 && now - prev < kPeakNonFiniteLogThrottleNs) {
        return;
    }
    s_lastNs.store(now == 0 ? 1 : now, std::memory_order_relaxed);
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    record.amount = static_cast<uint8_t>(quantapLogAmountQuiet);
    record.kind = static_cast<uint8_t>(quantapRTLogKindNote);
    record.component = (uint32_t)quantapLogComponentDSP;
    record.i0 = frames;
    record.i1 = dirty;
    record.f0 = static_cast<float>(peakL);
    record.f1 = static_cast<float>(peakR);
    quantap_rt_log_defer(
        &record, "quant-peak nonFinite frames=%d dirty=%d peakL=%.3f peakR=%.3f", frames, dirty,
        std::isfinite(peakL) ? peakL : 0.0, std::isfinite(peakR) ? peakR : 0.0);
    (void)quantap_rt_log_push(&record);
}

bool allFiniteStereoDoublesNeon(const double* left, const double* right, int frames) {
    const uint64x2_t expMask = vdupq_n_u64(0x7FF0000000000000ULL);
    uint64x2_t badAcc = vdupq_n_u64(0);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const uint64x2_t l0 = vreinterpretq_u64_f64(vld1q_f64(left + i));
        const uint64x2_t l1 = vreinterpretq_u64_f64(vld1q_f64(left + i + 2));
        const uint64x2_t r0 = vreinterpretq_u64_f64(vld1q_f64(right + i));
        const uint64x2_t r1 = vreinterpretq_u64_f64(vld1q_f64(right + i + 2));
        badAcc = vorrq_u64(badAcc, vceqq_u64(vandq_u64(l0, expMask), expMask));
        badAcc = vorrq_u64(badAcc, vceqq_u64(vandq_u64(l1, expMask), expMask));
        badAcc = vorrq_u64(badAcc, vceqq_u64(vandq_u64(r0, expMask), expMask));
        badAcc = vorrq_u64(badAcc, vceqq_u64(vandq_u64(r1, expMask), expMask));
    }
    if ((vgetq_lane_u64(badAcc, 0) | vgetq_lane_u64(badAcc, 1)) != 0) {
        return false;
    }
    for (; i < frames; ++i) {
        if (!std::isfinite(left[i]) || !std::isfinite(right[i])) {
            return false;
        }
    }
    return true;
}

bool scanFinitePeaksDoubles(
    const double* left, const double* right, int frames, float* peakL, float* peakR) {
    if (!peakL && !peakR) {
        return allFiniteStereoDoublesNeon(left, right, frames);
    }
    const uint64x2_t expMask = vdupq_n_u64(0x7FF0000000000000ULL);
    uint64x2_t badAcc = vdupq_n_u64(0);
    float64x2_t maxL0 = vdupq_n_f64(0.0);
    float64x2_t maxL1 = vdupq_n_f64(0.0);
    float64x2_t maxR0 = vdupq_n_f64(0.0);
    float64x2_t maxR1 = vdupq_n_f64(0.0);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float64x2_t fl0 = vld1q_f64(left + i);
        const float64x2_t fl1 = vld1q_f64(left + i + 2);
        const float64x2_t fr0 = vld1q_f64(right + i);
        const float64x2_t fr1 = vld1q_f64(right + i + 2);
        badAcc = vorrq_u64(badAcc, vceqq_u64(vandq_u64(vreinterpretq_u64_f64(fl0), expMask), expMask));
        badAcc = vorrq_u64(badAcc, vceqq_u64(vandq_u64(vreinterpretq_u64_f64(fl1), expMask), expMask));
        badAcc = vorrq_u64(badAcc, vceqq_u64(vandq_u64(vreinterpretq_u64_f64(fr0), expMask), expMask));
        badAcc = vorrq_u64(badAcc, vceqq_u64(vandq_u64(vreinterpretq_u64_f64(fr1), expMask), expMask));
        maxL0 = vmaxq_f64(maxL0, vabsq_f64(fl0));
        maxL1 = vmaxq_f64(maxL1, vabsq_f64(fl1));
        maxR0 = vmaxq_f64(maxR0, vabsq_f64(fr0));
        maxR1 = vmaxq_f64(maxR1, vabsq_f64(fr1));
    }
    bool allFinite = (vgetq_lane_u64(badAcc, 0) | vgetq_lane_u64(badAcc, 1)) == 0;
    double mL = 0;
    double mR = 0;
    if (allFinite) {
        const float64x2_t ml = vmaxq_f64(maxL0, maxL1);
        const float64x2_t mr = vmaxq_f64(maxR0, maxR1);
        mL = std::max(vgetq_lane_f64(ml, 0), vgetq_lane_f64(ml, 1));
        mR = std::max(vgetq_lane_f64(mr, 0), vgetq_lane_f64(mr, 1));
        for (; i < frames; ++i) {
            if (!std::isfinite(left[i]) || !std::isfinite(right[i])) {
                allFinite = false;
                break;
            }
            mL = std::max(mL, std::fabs(left[i]));
            mR = std::max(mR, std::fabs(right[i]));
        }
    }
    if (!allFinite) {
        mL = 0;
        mR = 0;
        int dirty = 0;
        for (int k = 0; k < frames; ++k) {
            const bool badL = !std::isfinite(left[k]);
            const bool badR = !std::isfinite(right[k]);
            if (badL || badR) {
                ++dirty;
            }
            mL = std::max(mL, std::fabs(badL ? 0.0 : left[k]));
            mR = std::max(mR, std::fabs(badR ? 0.0 : right[k]));
        }
        notePeakNonFinite(frames, dirty, mL, mR);
    }
    if (peakL) *peakL = static_cast<float>(mL);
    if (peakR) *peakR = static_cast<float>(mR);
    return allFinite;
}

int quantap_dsp_shaped_pcm_decode(
    const uint8_t* packed,
    int frames,
    int outputBits,
    float* dest) {
    if (!packed || !dest || frames <= 0) {
        return 0;
    }
    if (outputBits >= 32) {
        int i = 0;
        constexpr double kInvScale32 = 1.0 / kScale32;
        for (; i + 2 <= frames; i += 2) {
            int32_t words[4];
            std::memcpy(words, packed + i * 8, sizeof(words));
            const int32x4_t w = vld1q_s32(words);
            const float64x2_t d0 = vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(w))), kInvScale32);
            const float64x2_t d1 = vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(w))), kInvScale32);
            vst1q_f32(dest + i * 2, vcombine_f32(vcvt_f32_f64(d0), vcvt_f32_f64(d1)));
        }
        for (; i < frames; ++i) {
            const int32_t left = readPackedWord(packed + i * 8, 4);
            const int32_t right = readPackedWord(packed + i * 8 + 4, 4);
            dest[i * 2] = static_cast<float>(static_cast<double>(left) / kScale32);
            dest[i * 2 + 1] = static_cast<float>(static_cast<double>(right) / kScale32);
        }
        return frames;
    }
    int i = 0;
    for (; i + 2 <= frames; i += 2) {
        int32_t words[4] = {
            readPackedWord(packed + i * 6, 3),
            readPackedWord(packed + i * 6 + 3, 3),
            readPackedWord(packed + (i + 1) * 6, 3),
            readPackedWord(packed + (i + 1) * 6 + 3, 3)};
        vst1q_f32(dest + i * 2, vcvtq_n_f32_s32(vld1q_s32(words), 23));
    }
    for (; i < frames; ++i) {
        const int32_t left = readPackedWord(packed + i * 6, 3);
        const int32_t right = readPackedWord(packed + i * 6 + 3, 3);
        dest[i * 2] = static_cast<float>(static_cast<double>(left) / kScale24);
        dest[i * 2 + 1] = static_cast<float>(static_cast<double>(right) / kScale24);
    }
    return frames;
}

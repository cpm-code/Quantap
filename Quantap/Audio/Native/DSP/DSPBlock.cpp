#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPHybridHelpers.hpp"
#include "DSPBlockLane.hpp"
#include "HPSSOverlap.hpp"
#include "MixPlaybackBridge.h"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoConvert.hpp"

#include <memory>

QuantapDSPBlock* quantap_dsp_block_create(
    int blockFrames, int multiplier, double sampleRate, int outputBits, int truePeak,
    double ceilingDb, int ditherMode, void* upL, void* upR, void* quantizer, void* limiter,
    QuantapToneEQ* tone, const QuantapRenderBuild* build) {
    auto b = std::make_unique<QuantapDSPBlock>();
    b->blockFrames = std::max(blockFrames, 1);
    b->multiplier = std::max(multiplier, 1);
    b->outFrames = b->blockFrames * b->multiplier;
    b->sampleRate = sampleRate > 1 ? sampleRate : 1;
    b->publishedSampleRate.store(b->sampleRate, std::memory_order_release);
    b->outputBits = outputBits;
    b->truePeak = truePeak ? 1 : 0;
    b->quantizer = quantizer;
    b->limiter = limiter;
    b->tone = tone;
    const int mode = build != nullptr ? build->mode : 0;
    if (mode == 1 && build != nullptr) {
        b->hybrid = quantap_hybrid_assemble(
            build->phaseTransient, b->blockFrames, b->multiplier, b->sampleRate,
            build->filterLength, build->passbandCode, build->allowImaging, build->prototype,
            build->spectralMix, build->hpssSplit, nullptr);
        if (b->hybrid == nullptr) return nullptr;
        b->ownsHybrid = 1;
    } else if (mode == 2 && build != nullptr) {
        b->bandwidth = quantap_bandwidth_assemble(
            b->blockFrames, b->multiplier, b->sampleRate,
            build->filterLength, build->passbandCode, build->allowImaging, build->prototype,
            build->hpssSplit, nullptr);
        if (b->bandwidth == nullptr) return nullptr;
        b->ownsBandwidth = 1;
    } else if (mode == 3 && build != nullptr) {
        b->cascade = quantap_cascade_assemble(
            build->filterLength, b->blockFrames, b->multiplier, build->prototype, nullptr);
        if (b->cascade == nullptr) return nullptr;
        b->ownsCascade = 1;
    } else {
        // Mode 0 installs caller-designed kernels directly (`designLinear` DC-matches with `M_PI`, not `kPi`).
        b->upL = quantap_interpolator_backing(upL);
        b->upR = quantap_interpolator_backing(upR);
    }
    b->inL.assign((size_t)b->blockFrames, 0);
    b->inR.assign((size_t)b->blockFrames, 0);
    b->dryL.assign((size_t)b->blockFrames, 0);
    b->dryR.assign((size_t)b->blockFrames, 0);
    constexpr int kToneABDelayCap = 131072;
    b->toneABDryDelayL.ensureCap(kToneABDelayCap);
    b->toneABDryDelayR.ensureCap(kToneABDelayCap);
    b->outL.assign((size_t)b->outFrames, 0);
    b->outR.assign((size_t)b->outFrames, 0);
    b->scratch.assign((size_t)b->blockFrames, 0);
    b->i16.assign((size_t)b->blockFrames, 0);
    b->i32.assign((size_t)b->blockFrames, 0);
    prefaultBytes(b->inL.data(), b->inL.size() * sizeof(double));
    prefaultBytes(b->outL.data(), b->outL.size() * sizeof(double));
    prefaultBytes(b->outR.data(), b->outR.size() * sizeof(double));
    if (limiter != nullptr) {
        quantap_dsp_true_peak_limiter_state_prepare((QuantapDSPTruePeakLimiterState*)limiter, b->sampleRate * b->multiplier, b->outFrames, b->multiplier);
        quantap_dsp_true_peak_limiter_state_set_ceiling_db((QuantapDSPTruePeakLimiterState*)limiter, ceilingDb);
        quantap_dsp_true_peak_limiter_state_set_enabled((QuantapDSPTruePeakLimiterState*)limiter, b->truePeak);
    }
    if (quantizer != nullptr) {
        quantap_dsp_quantizer_state_set_dither((QuantapDSPQuantizerState*)quantizer, ditherMode);
        quantap_dsp_quantizer_state_set_format(
            (QuantapDSPQuantizerState*)quantizer, b->outputBits, b->sampleRate * std::max(b->multiplier, 1));
    }
    if (tone != nullptr) toneEQAdoptBlockFrames(tone, b->blockFrames);
    quantap_loudness_prepare(&b->loudness, b->sampleRate);
    quantap_crossfeed_prepare(&b->xfeed, b->sampleRate);
    quantap_binaural_prepare(&b->binaural, b->sampleRate);
    dspOneXAllocate(b.get());
    dspOneXPrepare(b.get());
    return b.release();
}

void quantap_dsp_block_destroy(QuantapDSPBlock* b) {
    if (b == nullptr) return;
    dspOneXRelease(b);
    if (b->ownsHybrid) quantap_hybrid_destroy(b->hybrid);
    if (b->ownsBandwidth) quantap_bandwidth_destroy(b->bandwidth);
    if (b->ownsCascade) quantap_cascade_destroy(b->cascade);
    b->hybrid = nullptr;
    b->bandwidth = nullptr;
    b->cascade = nullptr;
    auto owned = std::unique_ptr<QuantapDSPBlock>(b);
}

static void resetBlockStages(QuantapDSPBlock* b) {
    if (b->hybrid) quantap_hybrid_reset(b->hybrid);
    if (b->bandwidth) quantap_bandwidth_reset(b->bandwidth);
    quantap_interpolator_reset_dsp(b->upL);
    quantap_interpolator_reset_dsp(b->upR);
    if (b->cascade) quantap_cascade_reset(b->cascade);
}

static void resetBlockCommonRT(QuantapDSPBlock* b) QUANTAP_RT {
    quantap_loudness_reset(&b->loudness);
    quantap_crossfeed_reset(&b->xfeed);
    quantap_binaural_reset(&b->binaural);
    b->toneABPrimed = 0;
    b->toneABDelayFrames = 0;
    b->toneABDryDelayL.rewind(0);
    b->toneABDryDelayR.rewind(0);
    b->dcPrevInL = 0.0;
    b->dcPrevInR = 0.0;
    b->dcPrevOutL = 0.0;
    b->dcPrevOutR = 0.0;
    b->outGainPrimed = 0;
    b->outGainRampLeft = 0;
    b->outGainStepL = 0.0;
    b->outGainStepR = 0.0;
    b->outGainL = b->outGainTargetL;
    b->outGainR = b->outGainTargetR;
    b->holdGainL = b->outGainTargetL;
    b->holdGainR = b->outGainTargetR;
    b->holdGainTargetL = b->outGainTargetL;
    b->holdGainTargetR = b->outGainTargetR;
    b->holdGainStepL = 0.0;
    b->holdGainStepR = 0.0;
    b->holdGainRampLeft = 0;
    b->holdGainPrimed = 0;
    b->ispHeadroomPrimed = 0;
    b->ispHeadroomRampLeft = 0;
    b->ispHeadroomStep = 0.0;
    b->ispHeadroomGain = b->ispHeadroomTarget;
    b->sourceBits = 0;
}

void quantap_dsp_block_reset(QuantapDSPBlock* b) {
    if (b == nullptr) return;
    resetBlockStages(b);
    if (b->tone) quantap_tone_eq_reset(b->tone);
    resetBlockCommonRT(b);
    if (b->limiter) quantap_dsp_true_peak_limiter_state_reset((QuantapDSPTruePeakLimiterState*)b->limiter);
    dspOneXAllocate(b);
    dspOneXPrepare(b);
}

void dspBlockResetRT(QuantapDSPBlock* b) QUANTAP_RT {
    if (b == nullptr) return;
    resetBlockStages(b);
    if (b->tone) toneEQResetRT(b->tone);
    resetBlockCommonRT(b);
    if (b->limiter) quantap_dsp_true_peak_limiter_state_reset((QuantapDSPTruePeakLimiterState*)b->limiter);
    dspOneXPrepare(b);
}

void dspBlockApplyRateRT(QuantapDSPBlock* b, double sampleRate, const double* xoTaps, int xoTapCount, bool forceCrossover) QUANTAP_RT {
    if (b == nullptr) return;
    double sr = sampleRate > 1 ? sampleRate : 1;
    if (sr != b->sampleRate) {
        quantap_loudness_prepare(&b->loudness, sr);
        quantap_crossfeed_prepare(&b->xfeed, sr);
        quantap_binaural_prepare(&b->binaural, sr);
    }
    b->sampleRate = sr;
    if (b->hybrid && (forceCrossover || quantap_hal_rate_matches(sr, b->hybrid->sampleRate) == 0)) {
        quantapHybridLoadCrossoverRT(b->hybrid, xoTaps, xoTapCount, sr);
    }
    quantap_bandwidth_set_rate(b->bandwidth, sr);
    if (b->limiter) quantap_dsp_true_peak_limiter_state_set_rate((QuantapDSPTruePeakLimiterState*)b->limiter, sr * b->multiplier, b->multiplier);
    if (b->quantizer != nullptr) {
        quantap_dsp_quantizer_state_set_format(
            (QuantapDSPQuantizerState*)b->quantizer, b->outputBits, sr * std::max(b->multiplier, 1));
    }
    dspOneXPrepare(b);
    b->publishedSampleRate.store(sr, std::memory_order_release);
}

void quantap_dsp_block_set_bits(QuantapDSPBlock* b, int outputBits) {
    if (b) {
        b->outputBits = outputBits;
        if (b->quantizer != nullptr) {
            quantap_dsp_quantizer_state_set_format(
                (QuantapDSPQuantizerState*)b->quantizer, outputBits, b->sampleRate * std::max(b->multiplier, 1));
        }
    }
}
void quantap_dsp_block_set_container(QuantapDSPBlock* b, int containerBits) {
    if (b) b->containerBits = containerBits;
}
void quantap_dsp_block_set_solo(QuantapDSPBlock* b, int solo) {
    if (b) b->solo = solo ? 1 : 0;
}
void quantap_dsp_block_set_crossfeed(QuantapDSPBlock* b, int code) {
    if (b) quantap_crossfeed_request(&b->xfeed, code);
}
void quantap_dsp_block_set_binaural(QuantapDSPBlock* b, int code) {
    if (b) quantap_binaural_request(&b->binaural, code);
}
void quantap_dsp_block_set_loudness(QuantapDSPBlock* b, uint64_t code) {
    if (!b) return;
    quantap_loudness_request(&b->loudness, code & quantapLoudnessCodeBaseMask);
    // gainBits: 0 = inactive (unity), 1 = true silence, 2..65535 = fixed-point dB (0.002 dB/step).
    const uint32_t balBits = static_cast<uint32_t>((code >> quantapLoudnessCodeBalanceShift) & quantapLoudnessCodeBalanceMask);
    const uint32_t gainBits = static_cast<uint32_t>((code >> quantapLoudnessCodeSoftGainShift) & quantapLoudnessCodeSoftGainMask);
    double baseGain = 1.0;
    if (gainBits == 1) {
        baseGain = 0.0;
    } else if (gainBits >= 2 && gainBits < 65535) {
        const double attenDb = static_cast<double>(65535 - gainBits) / 500.0;
        baseGain = std::pow(10.0, -attenDb / 20.0);
    }
    const int bal = balBits == 0 ? 0 : std::clamp(static_cast<int>(balBits) - 128, -50, 50);
    const double newTargetL = baseGain * (bal > 0 ? (1.0 - static_cast<double>(bal) / 50.0) : 1.0);
    const double newTargetR = baseGain * (bal < 0 ? (1.0 + static_cast<double>(bal) / 50.0) : 1.0);
    if (b->outGainPrimed == 0) {
        b->outGainL = newTargetL;
        b->outGainR = newTargetR;
        b->outGainTargetL = newTargetL;
        b->outGainTargetR = newTargetR;
        b->outGainRampLeft = 0;
        b->outGainStepL = 0.0;
        b->outGainStepR = 0.0;
        b->outGainPrimed = 1;
    } else if (newTargetL != b->outGainTargetL || newTargetR != b->outGainTargetR) {
        const double outRate = std::max(b->sampleRate * std::max(b->multiplier, 1), 1.0);
        const int rampFrames = std::max(1, static_cast<int>(std::llround(outRate * 0.020)));
        b->outGainTargetL = newTargetL;
        b->outGainTargetR = newTargetR;
        b->outGainRampLeft = rampFrames;
        b->outGainStepL = (newTargetL - b->outGainL) / static_cast<double>(rampFrames);
        b->outGainStepR = (newTargetR - b->outGainR) / static_cast<double>(rampFrames);
    }
    // Bit 48 enables optional -3 dB pre-upsample ISP headroom trim (applied when multiplier > 1).
    constexpr double kISPHeadroomGain = 0.7079457843841379; // 10^(-3.0 / 20.0)
    const double newISPTarget = (code & quantapLoudnessCodeISPHeadroomBit) != 0 ? kISPHeadroomGain : 1.0;
    if (b->ispHeadroomPrimed == 0) {
        b->ispHeadroomGain = newISPTarget;
        b->ispHeadroomTarget = newISPTarget;
        b->ispHeadroomRampLeft = 0;
        b->ispHeadroomStep = 0.0;
        b->ispHeadroomPrimed = 1;
    } else if (newISPTarget != b->ispHeadroomTarget) {
        const double inRate = std::max(b->sampleRate, 1.0);
        const int rampFrames = std::max(1, static_cast<int>(std::llround(inRate * 0.020)));
        b->ispHeadroomTarget = newISPTarget;
        b->ispHeadroomRampLeft = rampFrames;
        b->ispHeadroomStep = (newISPTarget - b->ispHeadroomGain) / static_cast<double>(rampFrames);
    }
}

namespace {

template <bool HasPreGain>
void applyDCBlockerImpl(QuantapDSPBlock* b, double* pL, double* pR, int n, double preGain) QUANTAP_RT {
    const double outRate = std::max(b->sampleRate * std::max(b->multiplier, 1), 1.0);
    if (outRate != b->dcRate) {
        b->dcRate = outRate;
        b->dcR = std::exp(-2.0 * M_PI * 3.0 / outRate);
        b->dcNorm = 0.5 * (1.0 + b->dcR);
    }
    const double dcR = b->dcR;
    const double r2 = dcR * dcR;
    const double dcNorm = b->dcNorm;
    float64x2_t prevIn{b->dcPrevInL, b->dcPrevInR};
    float64x2_t prevOut{b->dcPrevOutL, b->dcPrevOutR};
    int i = 0;
    for (; i + 1 < n; i += 2) {
        float64x2_t x0{pL[i], pR[i]};
        float64x2_t x1{pL[i + 1], pR[i + 1]};
        if constexpr (HasPreGain) {
            x0 = vmulq_n_f64(x0, preGain);
            x1 = vmulq_n_f64(x1, preGain);
        }
        const float64x2_t u0 = vmulq_n_f64(vsubq_f64(x0, prevIn), dcNorm);
        const float64x2_t u1 = vmulq_n_f64(vsubq_f64(x1, x0), dcNorm);
        const float64x2_t y0 = vfmaq_n_f64(u0, prevOut, dcR);
        const float64x2_t y1 = vfmaq_n_f64(vfmaq_n_f64(u1, u0, dcR), prevOut, r2);
        prevIn = x1;
        prevOut = y1;
        pL[i] = vgetq_lane_f64(y0, 0);
        pR[i] = vgetq_lane_f64(y0, 1);
        pL[i + 1] = vgetq_lane_f64(y1, 0);
        pR[i + 1] = vgetq_lane_f64(y1, 1);
    }
    if (i < n) {
        float64x2_t x{pL[i], pR[i]};
        if constexpr (HasPreGain) {
            x = vmulq_n_f64(x, preGain);
        }
        const float64x2_t y = vfmaq_n_f64(vmulq_n_f64(vsubq_f64(x, prevIn), dcNorm), prevOut, dcR);
        prevIn = x;
        prevOut = y;
        pL[i] = vgetq_lane_f64(y, 0);
        pR[i] = vgetq_lane_f64(y, 1);
    }
    const double inL = vgetq_lane_f64(prevIn, 0);
    const double inR = vgetq_lane_f64(prevIn, 1);
    const double outL = vgetq_lane_f64(prevOut, 0);
    const double outR = vgetq_lane_f64(prevOut, 1);
    auto sanitize = [](double v) { return std::isfinite(v) && std::abs(v) >= 1e-30 ? v : 0.0; };
    b->dcPrevInL = sanitize(inL);
    b->dcPrevInR = sanitize(inR);
    b->dcPrevOutL = sanitize(outL);
    b->dcPrevOutR = sanitize(outR);
}

} // namespace

void dspBlockApplyDCBlockerRT(QuantapDSPBlock* b, double* pL, double* pR, int n, double preGain) QUANTAP_RT {
    if (b == nullptr || pL == nullptr || pR == nullptr || n <= 0) return;
    if (preGain != 1.0) {
        applyDCBlockerImpl<true>(b, pL, pR, n, preGain);
    } else {
        applyDCBlockerImpl<false>(b, pL, pR, n, 1.0);
    }
}

void dspBlockApplyOutGainRT(QuantapDSPBlock* b, double* pL, double* pR, int n) QUANTAP_RT {
    if (b == nullptr || pL == nullptr || pR == nullptr || n <= 0) return;
    if (b->outGainRampLeft == 0 && b->outGainL == 1.0 && b->outGainR == 1.0) return;
    int offset = 0;
    if (b->outGainRampLeft > 0) {
        const int k = std::min(n, b->outGainRampLeft);
        float64x2_t cur{b->outGainL, b->outGainR};
        const float64x2_t step{b->outGainStepL, b->outGainStepR};
        for (int i = 0; i < k; ++i) {
            cur = vaddq_f64(cur, step);
            pL[i] *= vgetq_lane_f64(cur, 0);
            pR[i] *= vgetq_lane_f64(cur, 1);
        }
        b->outGainRampLeft -= k;
        if (b->outGainRampLeft == 0) {
            b->outGainL = b->outGainTargetL;
            b->outGainR = b->outGainTargetR;
        } else {
            b->outGainL = vgetq_lane_f64(cur, 0);
            b->outGainR = vgetq_lane_f64(cur, 1);
        }
        offset = k;
    }
    const int rem = n - offset;
    if (rem <= 0) return;
    if (b->outGainL == 0.0) {
        std::memset(pL + offset, 0, static_cast<size_t>(rem) * sizeof(double));
    } else if (b->outGainL != 1.0) {
        const double gL = b->outGainL;
        vDSP_vsmulD(pL + offset, 1, &gL, pL + offset, 1, (vDSP_Length)rem);
    }
    if (b->outGainR == 0.0) {
        std::memset(pR + offset, 0, static_cast<size_t>(rem) * sizeof(double));
    } else if (b->outGainR != 1.0) {
        const double gR = b->outGainR;
        vDSP_vsmulD(pR + offset, 1, &gR, pR + offset, 1, (vDSP_Length)rem);
    }
}

static void applyISPHeadroomRT(QuantapDSPBlock* b, double* pL, double* pR, int n) QUANTAP_RT {
    if (b == nullptr || pL == nullptr || pR == nullptr || n <= 0) return;
    if (b->ispHeadroomRampLeft == 0 && b->ispHeadroomGain == 1.0) return;
    int offset = 0;
    if (b->ispHeadroomRampLeft > 0) {
        const int k = std::min(n, b->ispHeadroomRampLeft);
        double cur = b->ispHeadroomGain;
        const double step = b->ispHeadroomStep;
        for (int i = 0; i < k; ++i) {
            cur += step;
            pL[i] *= cur;
            pR[i] *= cur;
        }
        b->ispHeadroomRampLeft -= k;
        b->ispHeadroomGain = (b->ispHeadroomRampLeft == 0) ? b->ispHeadroomTarget : cur;
        offset = k;
    }
    const int rem = n - offset;
    if (rem > 0 && b->ispHeadroomGain != 1.0) {
        const double g = b->ispHeadroomGain;
        vDSP_vsmulD(pL + offset, 1, &g, pL + offset, 1, (vDSP_Length)rem);
        vDSP_vsmulD(pR + offset, 1, &g, pR + offset, 1, (vDSP_Length)rem);
    }
}
void dspBlockPreOutGainPeaksRT(const QuantapDSPBlock* b, int frames, float* outL, float* outR) QUANTAP_RT {
    if (b == nullptr || frames <= 0) {
        if (outL != nullptr) *outL = 0.0f;
        if (outR != nullptr) *outR = 0.0f;
        return;
    }
    if (outL != nullptr) {
        double pL = 0.0;
        vDSP_maxmgvD(b->outL.data(), 1, &pL, (vDSP_Length)frames);
        *outL = static_cast<float>(std::min(pL, 1.0));
    }
    if (outR != nullptr) {
        double pR = 0.0;
        vDSP_maxmgvD(b->outR.data(), 1, &pR, (vDSP_Length)frames);
        *outR = static_cast<float>(std::min(pR, 1.0));
    }
}
void quantap_dsp_block_set_dither(QuantapDSPBlock* b, int mode) {
    if (b && b->quantizer) quantap_dsp_quantizer_state_set_dither((QuantapDSPQuantizerState*)b->quantizer, mode);
}
void quantap_dsp_block_set_ceiling(QuantapDSPBlock* b, double db) {
    if (b && b->limiter && b->truePeak) quantap_dsp_true_peak_limiter_state_set_ceiling_db((QuantapDSPTruePeakLimiterState*)b->limiter, db);
}
const double* quantap_dsp_block_out_l(const QuantapDSPBlock* b) { return b ? b->outL.data() : nullptr; }
const double* quantap_dsp_block_out_r(const QuantapDSPBlock* b) { return b ? b->outR.data() : nullptr; }
float quantap_dsp_block_delta_peak(const QuantapDSPBlock* b) {
    return b ? b->deltaPeak.load(std::memory_order_relaxed) : 0;
}
float quantap_dsp_block_limiter_gain(const QuantapDSPBlock* b) {
    if (b == nullptr || b->limiter == nullptr || !b->truePeak) return 1;
    return quantap_dsp_true_peak_limiter_state_last_gain((QuantapDSPTruePeakLimiterState*)b->limiter);
}

float quantap_dsp_block_render(
    QuantapDSPBlock* b, const double* inL, const double* inR, double* outL, double* outR, int solo) {
    if (b == nullptr || inL == nullptr || inR == nullptr || outL == nullptr || outR == nullptr) return 0;
    float dp = 0;
    if (b->hybrid) {
        dp = quantap_hybrid_render(b->hybrid, inL, inR, outL, outR, solo, nullptr);
    } else if (b->bandwidth) {
        dp = quantap_bandwidth_render(b->bandwidth, inL, inR, outL, outR, solo, nullptr);
    } else if (b->cascade) {
        quantap_cascade_process(b->cascade, inL, inR, outL, outR);
    } else if (b->upL && b->upR) {
        quantap_fir_stereo(b->upL, b->upR, inL, inR, outL, outR);
    } else if (b->multiplier == 1) {
        if (outL != inL) memcpy(outL, inL, (size_t)b->blockFrames * sizeof(double));
        if (outR != inR) memcpy(outR, inR, (size_t)b->blockFrames * sizeof(double));
    }
    b->deltaPeak.store(dp, std::memory_order_relaxed);
    return dp;
}

static int dspBlockRenderIsCopy(const QuantapDSPBlock* b) {
    return b->multiplier == 1 && b->hybrid == nullptr && b->bandwidth == nullptr &&
           b->cascade == nullptr && b->upL == nullptr && b->upR == nullptr &&
           b->inL.size() == b->outL.size() && b->inR.size() == b->outR.size();
}

static void renderBlock(QuantapDSPBlock* b) {
    if (b->zohHold != 0) {
        quantap_hybrid_hold_tap(b->inL.data(), b->blockFrames, b->multiplier, b->outL.data());
        quantap_hybrid_hold_tap(b->inR.data(), b->blockFrames, b->multiplier, b->outR.data());
        b->deltaPeak.store(0, std::memory_order_relaxed);
        return;
    }
    if (dspBlockRenderIsCopy(b)) {
        b->inL.swap(b->outL);
        b->inR.swap(b->outR);
        b->deltaPeak.store(0, std::memory_order_relaxed);
        return;
    }
    quantap_dsp_block_render(b, b->inL.data(), b->inR.data(), b->outL.data(), b->outR.data(), b->solo);
}

void quantap_dsp_lift_i32(const int32_t* src, double* left, double* right, int frames) {
    if (src == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    const double inv = quantap::pcm::kLJUnit;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const int32x4x2_t s = vld2q_s32(src + static_cast<size_t>(i) * 2);
        vst1q_f64(left + i, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(s.val[0]))), inv));
        vst1q_f64(left + i + 2, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(s.val[0]))), inv));
        vst1q_f64(right + i, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(s.val[1]))), inv));
        vst1q_f64(right + i + 2, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(s.val[1]))), inv));
    }
    for (; i < frames; ++i) {
        left[i] = static_cast<double>(src[i * 2]) * inv;
        right[i] = static_cast<double>(src[i * 2 + 1]) * inv;
    }
}

// Keep 1-pass NEON: fuses bit-depth detection and i32 lift instead of 5 separate passes.
static int liftI32AndDetectBitsNeon(const int32_t* src, double* left, double* right, int frames) QUANTAP_RT {
    const double inv = quantap::pcm::kLJUnit;
    uint32x4_t acc = vdupq_n_u32(0);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const int32x4x2_t s = vld2q_s32(src + static_cast<size_t>(i) * 2);
        acc = vorrq_u32(acc, vorrq_u32(vreinterpretq_u32_s32(s.val[0]), vreinterpretq_u32_s32(s.val[1])));
        vst1q_f64(left + i, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(s.val[0]))), inv));
        vst1q_f64(left + i + 2, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(s.val[0]))), inv));
        vst1q_f64(right + i, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_low_s32(s.val[1]))), inv));
        vst1q_f64(right + i + 2, vmulq_n_f64(vcvtq_f64_s64(vmovl_s32(vget_high_s32(s.val[1]))), inv));
    }
    const uint64x2_t acc64 = vreinterpretq_u64_u32(acc);
    const uint64_t merged = vgetq_lane_u64(acc64, 0) | vgetq_lane_u64(acc64, 1);
    uint32_t mask = static_cast<uint32_t>(merged) | static_cast<uint32_t>(merged >> 32);
    for (; i < frames; ++i) {
        const int32_t l = src[i * 2];
        const int32_t r = src[i * 2 + 1];
        mask |= static_cast<uint32_t>(l) | static_cast<uint32_t>(r);
        left[i] = static_cast<double>(l) * inv;
        right[i] = static_cast<double>(r) * inv;
    }
    if ((mask & 0xFFu) != 0) return 32;
    if ((mask & 0xFFFFu) != 0) return 24;
    return 16;
}

static void processPlanar(
    QuantapDSPBlock* b, uint8_t* packed, float* toneTap,
    int toneABBypass, QuantapDSPNanos* nanos, float* peakL, float* peakR, uint64_t t0) {
    double abTarget = toneABBypass ? 1 : 0;
    int keepDry = toneABBypass || b->toneABPhase > 0;
    if (b->tone && b->tone->owners.load(std::memory_order_acquire) > 0) {
        toneEQServiceRT(b->tone);
    }
    const int toneDelay = b->tone ? std::max(0, toneEQCurrentGroupDelayRT(b->tone)) : 0;
    if (toneDelay != b->toneABDelayFrames) {
        b->toneABDryDelayL.rewind(toneDelay);
        b->toneABDryDelayR.rewind(toneDelay);
        b->toneABDelayFrames = toneDelay;
    }
    if (toneDelay > 0) {
        if (keepDry) {
            b->toneABDryDelayL.process(b->inL.data(), b->dryL.data(), b->blockFrames);
            b->toneABDryDelayR.process(b->inR.data(), b->dryR.data(), b->blockFrames);
        } else {
            b->toneABDryDelayL.pushOnly(b->inL.data(), b->blockFrames);
            b->toneABDryDelayR.pushOnly(b->inR.data(), b->blockFrames);
        }
    } else if (keepDry) {
        memcpy(b->dryL.data(), b->inL.data(), (size_t)b->blockFrames * sizeof(double));
        memcpy(b->dryR.data(), b->inR.data(), (size_t)b->blockFrames * sizeof(double));
    }
    uint64_t t1 = nanos ? quantap_now_ns() : 0;
    const uint64_t widenNs = nanos ? (t1 - t0) : 0;
    t0 = t1;
    if (b->tone) {
        if (b->tone->owners.load(std::memory_order_acquire) > 0) {
            toneEQProcessRT(
                b->tone, b->inL.data(), b->inR.data(), b->blockFrames,
                b->ingressStartByte, b->hasIngressStartByte);
        } else {
            toneEQProcessAt(
                b->tone, b->inL.data(), b->inR.data(), b->blockFrames,
                b->ingressStartByte, b->hasIngressStartByte);
        }
    }
    if (keepDry) {
        b->toneABPhase = quantap_dsp_mix_ab(
            b->inL.data(), b->inR.data(), b->dryL.data(), b->dryR.data(),
            b->blockFrames, b->toneABPhase, abTarget, roundedFrames(kABSeconds, b->sampleRate));
    }
    t1 = nanos ? quantap_now_ns() : 0;
    const uint64_t peqNs = nanos ? (t1 - t0) : 0;
    t0 = t1;
    // Loudness and crossfeed sit after PEQ (and its A/B) and before the analyser tap and FIR.
    quantap_loudness_process(&b->loudness, b->inL.data(), b->inR.data(), b->blockFrames);
    t1 = nanos ? quantap_now_ns() : 0;
    const uint64_t loudnessNs = nanos ? (t1 - t0) : 0;
    t0 = t1;
    quantap_crossfeed_process(&b->xfeed, b->inL.data(), b->inR.data(), b->blockFrames);
    quantap_binaural_process(&b->binaural, b->inL.data(), b->inR.data(), b->blockFrames);
    t1 = nanos ? quantap_now_ns() : 0;
    const uint64_t xfeedNs = nanos ? (t1 - t0) : 0;
    t0 = t1;
    if (toneTap) {
        quantap::stereo::interleavePlanarDoubleToFloatNeon(b->inL.data(), b->inR.data(), toneTap, b->blockFrames);
    }
    if (b->multiplier > 1 && b->zohHold == 0) {
        applyISPHeadroomRT(b, b->inL.data(), b->inR.data(), b->blockFrames);
    }
    renderBlock(b);
    t1 = nanos ? quantap_now_ns() : 0;
    const uint64_t renderNs = nanos ? (t1 - t0) : 0;
    t0 = t1;
    if (b->multiplier == 1) {
        if (nanos) {
            nanos->widen = widenNs;
            nanos->peq = peqNs;
            nanos->loudness = loudnessNs;
            nanos->xfeed = xfeedNs;
            nanos->render = renderNs;
        }
        dspOneXLimitAndPack(b, packed, nanos, peakL, peakR, t0);
        return;
    }
    b->oneXTransparent = 0;
    if (b->zohHold == 0 && b->truePeak && b->limiter) {
        dspBlockApplyDCBlockerRT(b, b->outL.data(), b->outR.data(), b->outFrames, b->preLimiterGain);
        quantap_dsp_true_peak_limiter_state_process_planar(
            (QuantapDSPTruePeakLimiterState*)b->limiter, b->outL.data(), b->outR.data(), b->outFrames);
    } else if (b->preLimiterGain != 1.0) {
        const double preGain = b->preLimiterGain;
        vDSP_vsmulD(b->outL.data(), 1, &preGain, b->outL.data(), 1, (vDSP_Length)b->outFrames);
        vDSP_vsmulD(b->outR.data(), 1, &preGain, b->outR.data(), 1, (vDSP_Length)b->outFrames);
    }
    const bool hasOutGain = (b->outGainRampLeft > 0 || b->outGainL != 1.0 || b->outGainR != 1.0);
    b->hasPreOutGainPeaks = hasOutGain;
    if (hasOutGain) {
        dspBlockPreOutGainPeaksRT(b, b->outFrames, &b->preOutGainPeakL, &b->preOutGainPeakR);
    }
    const bool usePrePeaks = (packed != nullptr && hasOutGain && (peakL != nullptr || peakR != nullptr));
    dspBlockApplyOutGainRT(b, b->outL.data(), b->outR.data(), b->outFrames);
    t1 = nanos ? quantap_now_ns() : 0;
    const uint64_t limitNs = nanos ? (t1 - t0) : 0;
    t0 = t1;
    if (packed != nullptr) {
        if (usePrePeaks) {
            dspBlockPack(b, packed, nullptr, nullptr);
            if (peakL != nullptr) *peakL = b->preOutGainPeakL;
            if (peakR != nullptr) *peakR = b->preOutGainPeakR;
        } else {
            dspBlockPack(b, packed, peakL, peakR);
        }
    }
    if (nanos) {
        nanos->widen = widenNs;
        nanos->peq = peqNs;
        nanos->loudness = loudnessNs;
        nanos->xfeed = xfeedNs;
        nanos->render = renderNs;
        nanos->limit = limitNs;
        nanos->pack = quantap_now_ns() - t0;
    }
}

void quantap_dsp_block_process(
    QuantapDSPBlock* b, const float* src, uint8_t* packed, float* toneTap,
    int grid, int toneABBypass, QuantapDSPNanos* nanos, float* peakL, float* peakR) {
    if (peakL) *peakL = 0;
    if (peakR) *peakR = 0;
    if (b == nullptr || src == nullptr) return;
    uint64_t t0 = nanos ? quantap_now_ns() : 0;
    double abTarget = toneABBypass ? 1 : 0;
    if (!b->toneABPrimed) {
        b->toneABPhase = abTarget;
        b->toneABPrimed = 1;
    }
    b->sourceBits = (grid == 1) ? 16 : (grid == 2 ? 24 : 32);
    quantap_dsp_widen(src, b->inL.data(), b->inR.data(), b->blockFrames, grid, b->scratch.data(), b->i16.data(), b->i32.data());
    processPlanar(b, packed, toneTap, toneABBypass, nanos, peakL, peakR, t0);
}

void quantap_dsp_block_process_words(
    QuantapDSPBlock* b, const int32_t* src, uint8_t* packed, float* toneTap,
    int toneABBypass, QuantapDSPNanos* nanos, float* peakL, float* peakR) {
    if (peakL) *peakL = 0;
    if (peakR) *peakR = 0;
    if (b == nullptr || src == nullptr) return;
    uint64_t t0 = nanos ? quantap_now_ns() : 0;
    double abTarget = toneABBypass ? 1 : 0;
    if (!b->toneABPrimed) {
        b->toneABPhase = abTarget;
        b->toneABPrimed = 1;
    }
    b->sourceBits = std::max(b->sourceBits, liftI32AndDetectBitsNeon(src, b->inL.data(), b->inR.data(), b->blockFrames));
    processPlanar(b, packed, toneTap, toneABBypass, nanos, peakL, peakR, t0);
}

void quantap_bandwidth_destroy(QuantapBandwidth* m) {
    auto owned = std::unique_ptr<QuantapBandwidth>(m);
}

void quantap_bandwidth_reset(QuantapBandwidth* m) {
    if (m == nullptr) return;
    quantap_interpolator_reset_dsp(m->brickL);
    quantap_interpolator_reset_dsp(m->brickR);
    m->delayL.clear();
    m->delayR.clear();
    m->mixDelay.clear();
    m->hpssL.reset();
    m->hpssR.reset();
    m->detector.clear();
    m->prevTapMix = 0;
}

void quantap_bandwidth_set_rate(QuantapBandwidth* m, double sampleRate) {
    if (m == nullptr) return;
    double sr = sampleRate > 1 ? sampleRate : 1;
    if (quantap_hal_rate_matches(sr, m->sampleRate) != 0) return;
    m->sampleRate = sr;
    m->hpssL.setSampleRate(sr);
    m->hpssR.setSampleRate(sr);
    m->detector.clear();
}

float quantap_bandwidth_render(
    QuantapBandwidth* m, const double* inL, const double* inR,
    double* outL, double* outR, int soloDelta, const double* mixTapOverride) {
    if (m == nullptr) return 0;
    int n = m->blockFrames, outN = m->outFrames;
    int useHPSS = mixTapOverride == nullptr && m->hpss;
    // The convolution does not read the split, so the right ear runs during it.
    const int posted = useHPSS != 0
                           ? quantap_hpss_fill_mix_post(&m->hpssL, &m->hpssR, inL, inR, n, m->harmL.data(), m->percL.data())
                           : 0;
    quantap_fir_dual(
        m->brickL, m->brickR, inL, inR,
        m->brickLbuf.data(), m->wideL.data(), m->brickRbuf.data(), m->wideR.data());
    if (useHPSS) {
        if (posted != 0) {
            m->hpssL.fillMix(inL, n, m->harmL.data());
            quantap_hpss_fill_wait();
        } else {
            m->hpssL.fillMix(inL, n, m->harmL.data());
            m->hpssR.fillMix(inR, n, m->percL.data());
        }
        vDSP_vmaxD(m->harmL.data(), 1, m->percL.data(), 1, m->mix.data(), 1, (vDSP_Length)n);
    } else if (mixTapOverride != nullptr) {
        memcpy(m->mix.data(), mixTapOverride, (size_t)n * sizeof(double));
    } else {
        m->detector.process(inL, inR, n, m->sampleRate, m->mix.data());
    }
    m->prevTapMix = quantap_lerp_tap(m->mix.data(), n, m->multiplier, m->prevTapMix, m->mixHR.data());
    m->mixDelay.process(m->mixHR.data(), m->mixDelayed.data(), outN);
    const double* brickL = m->brickLbuf.data();
    const double* brickR = m->brickRbuf.data();
    const double* wideL = m->wideL.data();
    const double* wideR = m->wideR.data();
    if (m->delayBrick != 0) {
        m->delayL.process(brickL, m->alignedL.data(), outN);
        m->delayR.process(brickR, m->alignedR.data(), outN);
        brickL = m->alignedL.data();
        brickR = m->alignedR.data();
    } else {
        m->delayL.process(wideL, m->alignedL.data(), outN);
        m->delayR.process(wideR, m->alignedR.data(), outN);
        wideL = m->alignedL.data();
        wideR = m->alignedR.data();
    }
    if (soloDelta) {
        const double peak = std::max(
            quantap_delta_peak_of(brickL, wideL, outN, outL),
            quantap_delta_peak_of(brickR, wideR, outN, outR));
        return (float)peak;
    }
    const double peak = std::max(
        quantap_mix_per_sample_and_delta_peak(brickL, wideL, m->mixDelayed.data(), outN, outL),
        quantap_mix_per_sample_and_delta_peak(brickR, wideR, m->mixDelayed.data(), outN, outR));
    return (float)peak;
}

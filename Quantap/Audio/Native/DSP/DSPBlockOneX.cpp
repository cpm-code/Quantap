#include "DSPBlockInternal.hpp"
#include "QuantapStereoMix.hpp"
#include "CrossoverOverlap.hpp"
#include "DSPHybridHelpers.hpp"
#include "HPSSOverlap.hpp"
#include <arm_neon.h>
#include <memory>

namespace {

constexpr double kEngageSeconds = 0.002;
constexpr double kDisengageSeconds = 0.015;
// 12 ms at 768 kHz, above the limiter look-ahead of about 4–9.4 ms.
constexpr int kOneXDelayCap = 16384;

int toneShapes(const QuantapToneEQ* tone) QUANTAP_RT {
    if (tone == nullptr) return 0;
    auto shapes = [](const ToneStage* s) { return s != nullptr && !s->bypass ? 1 : 0; };
    return shapes(tone->current) || shapes(tone->incoming);
}

int crossfeedWanted(const QuantapCrossfeed* xf) QUANTAP_RT {
    if (xf == nullptr) return 0;
    if (quantap_crossfeed_code_preset(xf->requested.load(std::memory_order_acquire)) != 0) return 1;
    return quantap_crossfeed_is_active(xf);
}

int wantLimit(const QuantapDSPBlock* b) QUANTAP_RT {
    if (b->toneABPhase < 1.0 && toneShapes(b->tone)) return 1;
    if (quantap_loudness_wanted(&b->loudness) != 0) return 1;
    return crossfeedWanted(&b->xfeed);
}

void startFade(QuantapDSPBlock* b, double target, double seconds) QUANTAP_RT {
    if (b->oneXMix == target && b->oneXFadeLen == 0) return;
    b->oneXFadeFrom = b->oneXMix;
    b->oneXFadeTo = target;
    b->oneXFadePos = 0;
    b->oneXFadeLen = roundedFrames(seconds, b->sampleRate);
}

void stepMix(QuantapDSPBlock* b) QUANTAP_RT {
    if (b->oneXHold > 0) {
        b->oneXHold -= 1;
        if (b->oneXHold == 0) startFade(b, 0, kDisengageSeconds);
    }
    if (b->oneXFadeLen <= 0) return;
    b->oneXFadePos += 1;
    const double t = (double)b->oneXFadePos / (double)b->oneXFadeLen;
    if (t >= 1) {
        b->oneXMix = b->oneXFadeTo;
        b->oneXFadeLen = 0;
        b->oneXFadePos = 0;
        return;
    }
    const double w = quantap_tone_crossfade_weight(t);
    b->oneXMix = b->oneXFadeFrom + (b->oneXFadeTo - b->oneXFadeFrom) * w;
}

void armDelay(QuantapDSPBlock* b) {
    int D = 0;
    if (b->limiter != nullptr) {
        auto* lim = (QuantapDSPTruePeakLimiterState*)b->limiter;
        quantap_dsp_true_peak_limiter_state_set_enabled(lim, b->truePeak ? 1 : 0);
        if (b->truePeak) {
            D = std::max(0, quantap_dsp_true_peak_limiter_state_look_ahead_samples(lim));
        }
    }
    b->oneXDelay = D;
    b->oneXRawL.rewind(D);
    b->oneXRawR.rewind(D);
    const int frames = std::max(b->outFrames, 1);
    if ((int)b->oneXScratchL.size() >= frames) {
        std::fill(b->oneXScratchL.begin(), b->oneXScratchL.begin() + frames, 0);
        std::fill(b->oneXScratchR.begin(), b->oneXScratchR.begin() + frames, 0);
    }
    b->oneXMix = 0;
    b->oneXHold = 0;
    b->oneXFadePos = 0;
    b->oneXFadeLen = 0;
    b->oneXFadeFrom = 0;
    b->oneXFadeTo = 0;
    b->oneXQuiet = D + frames;
    b->oneXWarm = 0;
    b->oneXTransparent = 0;
}

} // namespace

void dspOneXAllocate(QuantapDSPBlock* b) {
    if (b == nullptr || b->multiplier != 1) return;
    int D = 0;
    if (b->limiter != nullptr) {
        D = std::max(0, quantap_dsp_true_peak_limiter_state_look_ahead_samples(
                            (QuantapDSPTruePeakLimiterState*)b->limiter));
    }
    const int cap = std::max(D, kOneXDelayCap);
    b->oneXRawL.ensureCap(cap);
    b->oneXRawR.ensureCap(cap);
    const int frames = std::max(b->outFrames, 1);
    if ((int)b->oneXScratchL.size() != frames) {
        b->oneXScratchL.assign((size_t)frames, 0);
        b->oneXScratchR.assign((size_t)frames, 0);
        prefault(b->oneXScratchL.data(), b->oneXScratchL.size() * sizeof(double));
        prefault(b->oneXScratchR.data(), b->oneXScratchR.size() * sizeof(double));
    }
}

void dspOneXPrepare(QuantapDSPBlock* b) {
    if (b == nullptr || b->multiplier != 1) return;
    armDelay(b);
}

void dspOneXRelease(QuantapDSPBlock* b) {
    if (b == nullptr) return;
    b->oneXRawL.reset(0);
    b->oneXRawR.reset(0);
    b->oneXScratchL.clear();
    b->oneXScratchR.clear();
    b->oneXDelay = 0;
    b->oneXHold = 0;
    b->oneXQuiet = 0;
    b->oneXWarm = 0;
    b->oneXFadePos = 0;
    b->oneXFadeLen = 0;
    b->oneXMix = 0;
    b->oneXTransparent = 0;
}

void dspBlockPackPlanar(
    QuantapDSPBlock* b, const double* outL, const double* outR, uint8_t* packed, float* peakL, float* peakR) {
    if (b == nullptr || packed == nullptr) return;
    float pL = 0, pR = 0;
    auto* q = (QuantapDSPQuantizerState*)b->quantizer;
    const int transparent = (b->multiplier == 1 && b->oneXTransparent != 0) ? 1 : 0;
    const QuantapDitherMode saved = q != nullptr ? q->mode : quantapDitherModeTruncate;
    if (transparent && q != nullptr && saved != quantapDitherModeTruncate) {
        quantap_dsp_quantizer_state_set_dither(q, quantapDitherModeTruncate);
    }
    if (b->outputBits <= 16 && q != nullptr) {
        const bool pack32 = b->containerBits >= 32;
        const int stride = pack32 ? 8 : 6;
        uint8_t* dst = packed;
        for (int i = 0; i < b->outFrames; ++i) {
            const double l = outL[i];
            const double r = outR[i];
            pL = std::max(pL, (float)std::abs(l));
            pR = std::max(pR, (float)std::abs(r));
            const int16_t sL = quantap_dsp_quantizer_state_quantize16(q, l, 0);
            const int16_t sR = quantap_dsp_quantizer_state_quantize16(q, r, 1);
            if (pack32) {
                const int32_t wL = static_cast<int32_t>(sL) << 16;
                const int32_t wR = static_cast<int32_t>(sR) << 16;
                std::memcpy(dst, &wL, 4);
                std::memcpy(dst + 4, &wR, 4);
            } else {
                const int32_t wL = static_cast<int32_t>(sL) << 8;
                const int32_t wR = static_cast<int32_t>(sR) << 8;
                dst[0] = (uint8_t)(wL & 0xFF);
                dst[1] = (uint8_t)((wL >> 8) & 0xFF);
                dst[2] = (uint8_t)((wL >> 16) & 0xFF);
                dst[3] = (uint8_t)(wR & 0xFF);
                dst[4] = (uint8_t)((wR >> 8) & 0xFF);
                dst[5] = (uint8_t)((wR >> 16) & 0xFF);
            }
            dst += stride;
        }
    } else if (b->outputBits >= 32) {
        quantap_dsp_quantizer_state_pack_stereo32(q, outL, outR, b->outFrames, packed, &pL, &pR);
    } else if (b->containerBits >= 32) {
        packStereo24In32(q, outL, outR, b->outFrames, packed, &pL, &pR);
    } else {
        quantap_dsp_quantizer_state_pack_stereo24(q, outL, outR, b->outFrames, packed, &pL, &pR);
    }
    if (transparent && q != nullptr && saved != quantapDitherModeTruncate) {
        quantap_dsp_quantizer_state_set_dither(q, saved);
    }
    if (peakL) *peakL = pL;
    if (peakR) *peakR = pR;
}

void dspBlockPack(QuantapDSPBlock* b, uint8_t* packed, float* peakL, float* peakR) {
    dspBlockPackPlanar(b, b->outL.data(), b->outR.data(), packed, peakL, peakR);
}

void dspOneXLimitAndPack(
    QuantapDSPBlock* b, uint8_t* packed, QuantapDSPNanos* nanos, float* peakL, float* peakR, uint64_t t0) {
    const int frames = b->outFrames;
    int dirty = wantLimit(b);
    const double preGain = b->preLimiterGain;
    if (preGain != 1.0) {
        dirty = 1;
        vDSP_vsmulD(b->outL.data(), 1, &preGain, b->outL.data(), 1, (vDSP_Length)frames);
        vDSP_vsmulD(b->outR.data(), 1, &preGain, b->outR.data(), 1, (vDSP_Length)frames);
    }
    const int wasTransparent = b->oneXMix == 0 && b->oneXFadeLen == 0 && b->oneXHold == 0 &&
                               b->oneXWarm == 0 && b->oneXQuiet >= b->oneXDelay + frames;
    if (dirty) {
        b->oneXHold = 0;
        b->oneXQuiet = 0;
        if (wasTransparent && b->oneXDelay > 0 && b->oneXWarm == 0) {
            b->oneXWarm = b->oneXDelay;
            if (b->limiter != nullptr) {
                quantap_dsp_true_peak_limiter_state_reset((QuantapDSPTruePeakLimiterState*)b->limiter);
            }
        } else if (b->oneXWarm == 0 && b->oneXMix < 1 &&
                   (b->oneXFadeLen == 0 || b->oneXFadeTo != 1)) {
            startFade(b, 1, kEngageSeconds);
        }
    } else {
        b->oneXWarm = 0;
        b->oneXQuiet = std::min(b->oneXQuiet + frames, b->oneXDelay + frames);
        if (b->oneXMix > 0 && b->oneXHold == 0 && (b->oneXFadeLen == 0 || b->oneXFadeTo == 1)) {
            b->oneXFadeLen = 0;
            b->oneXHold = b->oneXDelay + frames;
        }
    }

    if (b->truePeak && b->limiter != nullptr) {
        const int skipLimit = dirty == 0 && wasTransparent;
        const bool needScratch =
            skipLimit ||
            b->oneXWarm > 0 ||
            b->oneXFadeLen > 0 ||
            (b->oneXHold > 0 && b->oneXHold <= frames) ||
            b->oneXMix != 1.0;
        if (needScratch) {
            b->oneXRawL.process(b->outL.data(), b->oneXScratchL.data(), frames);
            b->oneXRawR.process(b->outR.data(), b->oneXScratchR.data(), frames);
        } else {
            b->oneXRawL.pushOnly(b->outL.data(), frames);
            b->oneXRawR.pushOnly(b->outR.data(), frames);
        }
        if (!skipLimit) {
            quantap_dsp_true_peak_limiter_state_process_planar(
                (QuantapDSPTruePeakLimiterState*)b->limiter, b->outL.data(), b->outR.data(), frames);
        }
        if (skipLimit) {
            memcpy(b->outL.data(), b->oneXScratchL.data(), (size_t)frames * sizeof(double));
            memcpy(b->outR.data(), b->oneXScratchR.data(), (size_t)frames * sizeof(double));
        } else {
            int startIdx = 0;
            if (b->oneXWarm > 0) {
                const int warmCount = std::min(b->oneXWarm, frames);
                memcpy(b->outL.data(), b->oneXScratchL.data(), (size_t)warmCount * sizeof(double));
                memcpy(b->outR.data(), b->oneXScratchR.data(), (size_t)warmCount * sizeof(double));
                b->oneXWarm -= warmCount;
                startIdx = warmCount;
                if (b->oneXWarm == 0 && dirty && b->oneXMix < 1 &&
                    (b->oneXFadeLen == 0 || b->oneXFadeTo != 1)) {
                    startFade(b, 1, kEngageSeconds);
                }
            }
            if (startIdx < frames) {
                if (b->oneXFadeLen <= 0 && (b->oneXHold == 0 || b->oneXHold > frames - startIdx)) {
                    if (b->oneXHold > frames - startIdx) b->oneXHold -= (frames - startIdx);
                    const double w = b->oneXMix;
                    const int rem = frames - startIdx;
                    if (w == 0.0) {
                        memcpy(b->outL.data() + startIdx, b->oneXScratchL.data() + startIdx, (size_t)rem * sizeof(double));
                        memcpy(b->outR.data() + startIdx, b->oneXScratchR.data() + startIdx, (size_t)rem * sizeof(double));
                    } else if (w != 1.0) {
                        quantap::mix::lerp(
                            b->outL.data() + startIdx, b->oneXScratchL.data() + startIdx, b->outL.data() + startIdx, w, rem);
                        quantap::mix::lerp(
                            b->outR.data() + startIdx, b->oneXScratchR.data() + startIdx, b->outR.data() + startIdx, w, rem);
                    }
                } else {
                    double w[64];
                    int i = startIdx;
                    while (i < frames) {
                        const int n = std::min(64, frames - i);
                        for (int k = 0; k < n; ++k) {
                            stepMix(b);
                            w[k] = b->oneXMix;
                        }
                        quantap::mix::lerp(
                            b->outL.data() + i, b->oneXScratchL.data() + i, b->outL.data() + i, w, n);
                        quantap::mix::lerp(
                            b->outR.data() + i, b->oneXScratchR.data() + i, b->outR.data() + i, w, n);
                        i += n;
                    }
                }
            }
        }
    }
    const uint64_t limitNs = nanos ? (quantap_now_ns() - t0) : 0;
    if (nanos) t0 = quantap_now_ns();

    b->oneXTransparent =
        (b->oneXMix == 0 && dirty == 0 && b->oneXQuiet >= b->oneXDelay + frames) ? 1 : 0;
    dspBlockPack(b, packed, peakL, peakR);
    if (nanos) {
        nanos->limit = limitNs;
        nanos->pack = quantap_now_ns() - t0;
    }
}

void sizeHybrid(QuantapHybrid* h) {
    size_t b = (size_t)h->blockFrames, o = (size_t)h->outFrames;
    h->lowL.assign(b, 0);
    h->lowR.assign(b, 0);
    h->highL.assign(b, 0);
    h->highR.assign(b, 0);
    h->linL.assign(o, 0);
    h->linR.assign(o, 0);
    h->minOutL.assign(o, 0);
    h->minOutR.assign(o, 0);
    h->alignedL.assign(o, 0);
    h->alignedR.assign(o, 0);
    h->scratch.assign(o, 0);
    h->mix.assign(b, 0);
    h->mixHR.assign(o, 0);
    h->mixDelayed.assign(o, 0);
}

void quantap_hybrid_destroy(QuantapHybrid* h) {
    auto owned = std::unique_ptr<QuantapHybrid>(h);
}

void quantap_hybrid_reset(QuantapHybrid* h) {
    if (h == nullptr) return;
    quantap_interpolator_reset_dsp(h->unitLinL);
    quantap_interpolator_reset_dsp(h->unitLinR);
    quantap_interpolator_reset_dsp(h->unitMinL);
    quantap_interpolator_reset_dsp(h->unitMinR);
    h->delayL.clear();
    h->delayR.clear();
    h->mixDelay.clear();
    h->xoL.clear();
    h->xoR.clear();
    h->hpssL.reset();
    h->hpssR.reset();
    h->detector.clear();
    h->prevTapMix = 0;
}

void quantap_hybrid_set_crossover(QuantapHybrid* h, const double* taps, int tapCount, double sampleRate) {
    if (h == nullptr) return;
    h->sampleRate = sampleRate > 1 ? sampleRate : 1;
    h->xoL.set(taps, tapCount, h->blockFrames);
    h->xoR.set(taps, tapCount, h->blockFrames);
    h->detector.clear();
}

void quantapHybridLoadCrossoverRT(QuantapHybrid* h, const double* taps, int tapCount, double sampleRate) {
    if (h == nullptr) return;
    h->sampleRate = sampleRate > 1 ? sampleRate : 1;
    h->xoL.loadSameSize(taps, tapCount);
    h->xoR.loadSameSize(taps, tapCount);
    h->detector.clear();
}

void quantap_hybrid_copy_probe(const QuantapHybrid* h, double* linL, double* alignedL, double* mixDelayed) {
    if (h == nullptr) return;
    size_t n = (size_t)h->outFrames * sizeof(double);
    if (linL != nullptr) memcpy(linL, h->linL.data(), n);
    if (alignedL != nullptr) memcpy(alignedL, h->alignedL.data(), n);
    if (mixDelayed != nullptr) memcpy(mixDelayed, h->mixDelayed.data(), n);
}

static void hybridInterps(QuantapHybrid* h, const double* a, const double* b, const double* c, const double* d) {
    if (h->spectral) {
        quantap_fir_dual(h->unitLinL, h->unitLinR, a, b, h->linL.data(), h->minOutL.data(), h->linR.data(), h->minOutR.data());
        return;
    }
    quantap_fir_quad(
        h->unitLinL, h->unitLinR, h->unitMinL, h->unitMinR,
        a, b, c, d,
        h->linL.data(), h->linR.data(), h->minOutL.data(), h->minOutR.data());
}

float quantap_hybrid_render(
    QuantapHybrid* h, const double* inL, const double* inR,
    double* outL, double* outR, int soloDelta, const double* mixTapOverride) {
    if (h == nullptr) return 0;
    int n = h->blockFrames;
    int outN = h->outFrames;
    if (h->transient) {
        int useHPSS = mixTapOverride == nullptr && h->hpss;
        if (useHPSS) {
            // The interpolators read the input, not the split, so the right ear overlaps them.
            const int posted = quantap_hpss_fill_mix_post(
                &h->hpssL, &h->hpssR, inL, inR, n, h->lowL.data(), h->highL.data());
            hybridInterps(h, inL, inR, inL, inR);
            if (posted != 0) {
                h->hpssL.fillMix(inL, n, h->lowL.data());
                quantap_hpss_fill_wait();
            } else {
                h->hpssL.fillMix(inL, n, h->lowL.data());
                h->hpssR.fillMix(inR, n, h->highL.data());
            }
            vDSP_vaddD(h->lowL.data(), 1, h->highL.data(), 1, h->mix.data(), 1, (vDSP_Length)n);
            double half = 0.5;
            vDSP_vsmulD(h->mix.data(), 1, &half, h->mix.data(), 1, (vDSP_Length)n);
        } else {
            hybridInterps(h, inL, inR, inL, inR);
            if (mixTapOverride != nullptr)
                memcpy(h->mix.data(), mixTapOverride, (size_t)n * sizeof(double));
            else
                h->detector.process(inL, inR, n, h->sampleRate, h->mix.data());
        }
        h->prevTapMix = quantap_lerp_tap(h->mix.data(), n, h->multiplier, h->prevTapMix, h->mixHR.data());
        h->mixDelay.process(h->mixHR.data(), h->mixDelayed.data(), outN);
    } else if (soloDelta) {
        hybridInterps(h, inL, inR, inL, inR);
    } else if (h->hpss) {
        quantap_hpss_split_pair(
            &h->hpssL, &h->hpssR, inL, inR, n, h->lowL.data(), h->highL.data(), h->lowR.data(), h->highR.data());
        hybridInterps(h, h->lowL.data(), h->lowR.data(), h->highL.data(), h->highR.data());
    } else {
        quantap_crossover_split_pair(
            &h->xoL, &h->xoR, inL, inR, n, h->lowL.data(), h->highL.data(), h->lowR.data(), h->highR.data());
        hybridInterps(h, h->lowL.data(), h->lowR.data(), h->highL.data(), h->highR.data());
    }
    h->delayL.process(h->minOutL.data(), h->alignedL.data(), outN);
    h->delayR.process(h->minOutR.data(), h->alignedR.data(), outN);
    double peak = std::max(
        quantap_delta_peak_of(h->linL.data(), h->alignedL.data(), outN, soloDelta ? outL : h->scratch.data()),
        quantap_delta_peak_of(h->linR.data(), h->alignedR.data(), outN, soloDelta ? outR : h->scratch.data()));
    if (soloDelta) return (float)peak;
    if (!h->transient) {
        vDSP_vaddD(h->linL.data(), 1, h->alignedL.data(), 1, outL, 1, (vDSP_Length)outN);
        vDSP_vaddD(h->linR.data(), 1, h->alignedR.data(), 1, outR, 1, (vDSP_Length)outN);
    } else {
        quantap_mix_per_sample(h->linL.data(), h->alignedL.data(), h->mixDelayed.data(), outN, outL);
        quantap_mix_per_sample(h->linR.data(), h->alignedR.data(), h->mixDelayed.data(), outN, outR);
    }
    return (float)peak;
}

void quantap_cascade_destroy(QuantapCascade* c) {
    auto owned = std::unique_ptr<QuantapCascade>(c);
}

void quantap_cascade_reset(QuantapCascade* c) {
    if (c == nullptr) return;
    for (int i = 0; i < c->stages; i++) {
        quantap_interpolator_reset_dsp(c->left[(size_t)i]);
        quantap_interpolator_reset_dsp(c->right[(size_t)i]);
    }
}

void quantap_cascade_process(QuantapCascade* c, const double* inL, const double* inR, double* outL, double* outR) {
    if (c == nullptr || c->stages <= 0) return;
    const int last = c->stages - 1;
    // Last stage writes to caller buffers (process copies input first, so 1-stage in-place is safe).
    if (last == 0) {
        quantap_fir_stereo(c->left[0], c->right[0], inL, inR, outL, outR);
        return;
    }
    quantap_fir_stereo(
        c->left[0], c->right[0], inL, inR, c->bufL.data() + c->bufOffset[0], c->bufR.data() + c->bufOffset[0]);
    for (int s = 1; s < last; s++) {
        quantap_fir_stereo(
            c->left[(size_t)s], c->right[(size_t)s],
            c->bufL.data() + c->bufOffset[(size_t)s - 1], c->bufR.data() + c->bufOffset[(size_t)s - 1],
            c->bufL.data() + c->bufOffset[(size_t)s], c->bufR.data() + c->bufOffset[(size_t)s]);
    }
    quantap_fir_stereo(
        c->left[(size_t)last], c->right[(size_t)last],
        c->bufL.data() + c->bufOffset[(size_t)last - 1], c->bufR.data() + c->bufOffset[(size_t)last - 1],
        outL,
        outR);
}

struct QuantapCrossover : Crossover {};
struct QuantapIntegerDelay : DelayLine {
    using DelayLine::DelayLine;
};
struct QuantapTransientDetector : Detector {};

QuantapCrossover* quantap_crossover_create(const double* taps, int tapCount, int blockFrames) {
    auto xo = std::make_unique<QuantapCrossover>();
    xo->set(taps, tapCount, blockFrames);
    return xo.release();
}
void quantap_crossover_destroy(QuantapCrossover* xo) { auto owned = std::unique_ptr<QuantapCrossover>(xo); }
void quantap_crossover_reset(QuantapCrossover* xo) {
    if (xo) xo->clear();
}
void quantap_crossover_split(QuantapCrossover* xo, const double* input, int frames, double* low, double* high) {
    if (xo) xo->split(input, frames, low, high);
}
QuantapIntegerDelay* quantap_integer_delay_create(int length) {
    return std::make_unique<QuantapIntegerDelay>(length).release();
}
void quantap_integer_delay_destroy(QuantapIntegerDelay* d) { auto owned = std::unique_ptr<QuantapIntegerDelay>(d); }
void quantap_integer_delay_reset(QuantapIntegerDelay* d) {
    if (d) d->clear();
}
void quantap_integer_delay_process(QuantapIntegerDelay* d, const double* input, double* output, int frames) {
    if (d) d->process(input, output, frames);
}
QuantapTransientDetector* quantap_transient_detector_create(void) {
    return std::make_unique<QuantapTransientDetector>().release();
}
void quantap_transient_detector_destroy(QuantapTransientDetector* d) {
    auto owned = std::unique_ptr<QuantapTransientDetector>(d);
}
void quantap_transient_detector_process(QuantapTransientDetector* d, const double* left, const double* right, int frames, double sampleRate, double* mixOut) {
    if (d) d->process(left, right, frames, sampleRate, mixOut);
}
void quantap_hybrid_mix_hold(const double* linear, const double* alignedMin, const double* mixIn, int inputFrames, int multiplier, double* out) {
    int l = std::max(multiplier, 1);
    for (int i = 0; i < inputFrames; i++) {
        double m = mixIn[i], a = 1.0 - m, b = m;
        int base = i * l, p = 0;
        for (; p + 8 <= l; p += 8) {
            float64x2_t va0 = vmulq_n_f64(vld1q_f64(linear + base + p), a);
            float64x2_t vb0 = vmulq_n_f64(vld1q_f64(alignedMin + base + p), b);
            float64x2_t va1 = vmulq_n_f64(vld1q_f64(linear + base + p + 2), a);
            float64x2_t vb1 = vmulq_n_f64(vld1q_f64(alignedMin + base + p + 2), b);
            float64x2_t va2 = vmulq_n_f64(vld1q_f64(linear + base + p + 4), a);
            float64x2_t vb2 = vmulq_n_f64(vld1q_f64(alignedMin + base + p + 4), b);
            float64x2_t va3 = vmulq_n_f64(vld1q_f64(linear + base + p + 6), a);
            float64x2_t vb3 = vmulq_n_f64(vld1q_f64(alignedMin + base + p + 6), b);
            vst1q_f64(out + base + p, vaddq_f64(va0, vb0));
            vst1q_f64(out + base + p + 2, vaddq_f64(va1, vb1));
            vst1q_f64(out + base + p + 4, vaddq_f64(va2, vb2));
            vst1q_f64(out + base + p + 6, vaddq_f64(va3, vb3));
        }
        for (; p + 2 <= l; p += 2) {
            float64x2_t va = vmulq_n_f64(vld1q_f64(linear + base + p), a);
            float64x2_t vb = vmulq_n_f64(vld1q_f64(alignedMin + base + p), b);
            vst1q_f64(out + base + p, vaddq_f64(va, vb));
        }
        for (; p < l; p++) out[base + p] = a * linear[base + p] + b * alignedMin[base + p];
    }
}
void quantap_hybrid_hold_tap(const double* tap, int tapFrames, int multiplier, double* out) {
    int l = std::max(multiplier, 1);
    for (int i = 0; i < tapFrames; i++) {
        double m = tap[i];
        int base = i * l, p = 0;
        float64x2_t vm = vdupq_n_f64(m);
        for (; p + 8 <= l; p += 8) {
            vst1q_f64(out + base + p, vm);
            vst1q_f64(out + base + p + 2, vm);
            vst1q_f64(out + base + p + 4, vm);
            vst1q_f64(out + base + p + 6, vm);
        }
        for (; p + 2 <= l; p += 2) vst1q_f64(out + base + p, vm);
        for (; p < l; p++) out[base + p] = m;
    }
}
double quantap_hybrid_lerp_tap(const double* tap, int tapFrames, int multiplier, double prevTap, double* out) { return quantap_lerp_tap(tap, tapFrames, multiplier, prevTap, out); }
void quantap_hybrid_mix_per_sample(const double* linear, const double* alignedMin, const double* mix, int frames, double* out) { quantap_mix_per_sample(linear, alignedMin, mix, frames, out); }
double quantap_hybrid_delta_peak(const double* a, const double* b, int frames, double* out) {
    if (out != nullptr) return quantap_delta_peak_of(a, b, frames, out);
    double maxA = 0, maxB = 0;
    vDSP_maxmgvD(a, 1, &maxA, (vDSP_Length)frames);
    vDSP_maxmgvD(b, 1, &maxB, (vDSP_Length)frames);
    return std::max(maxA, maxB);
}

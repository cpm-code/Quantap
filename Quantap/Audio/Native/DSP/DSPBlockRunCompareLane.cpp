#include "DSPBlockInternal.hpp"
#include "DSPBlockLane.hpp"
#include "DSPBlockXInternal.h"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoMix.hpp"

#include <algorithm>
#include <arm_neon.h>
#include <cmath>

namespace {

void scanStereoPeakInt32NEON(const int32_t* interleaved, int frames, int32_t& maxL, int32_t& maxR) noexcept {
    int32x4_t vMaxL = vdupq_n_s32(0);
    int32x4_t vMaxR = vdupq_n_s32(0);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const int32x4x2_t lr = vld2q_s32(interleaved + i * 2);
        vMaxL = vmaxq_s32(vMaxL, vqabsq_s32(lr.val[0]));
        vMaxR = vmaxq_s32(vMaxR, vqabsq_s32(lr.val[1]));
    }
    int32_t pL = vmaxvq_s32(vMaxL);
    int32_t pR = vmaxvq_s32(vMaxR);
    for (; i < frames; ++i) {
        const int32_t wL = interleaved[i * 2];
        const int32_t wR = interleaved[i * 2 + 1];
        const int32_t mL = wL == quantap::pcm::kInt32Min ? quantap::pcm::kInt32Max : (wL < 0 ? -wL : wL);
        const int32_t mR = wR == quantap::pcm::kInt32Min ? quantap::pcm::kInt32Max : (wR < 0 ? -wR : wR);
        if (mL > pL) pL = mL;
        if (mR > pR) pR = mR;
    }
    maxL = pL;
    maxR = pR;
}

void scanStereoPeakFloatNEON(const float* interleaved, int frames, float& maxL, float& maxR) noexcept {
    float32x4_t vMaxL = vdupq_n_f32(0.0f);
    float32x4_t vMaxR = vdupq_n_f32(0.0f);
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        const float32x4x2_t lr = vld2q_f32(interleaved + i * 2);
        vMaxL = vmaxnmq_f32(vMaxL, vabsq_f32(lr.val[0]));
        vMaxR = vmaxnmq_f32(vMaxR, vabsq_f32(lr.val[1]));
    }
    float pL = vmaxnmvq_f32(vMaxL);
    float pR = vmaxnmvq_f32(vMaxR);
    for (; i < frames; ++i) {
        const float aL = std::fabs(interleaved[i * 2]);
        const float aR = std::fabs(interleaved[i * 2 + 1]);
        if (aL > pL) pL = aL;
        if (aR > pR) pR = aR;
    }
    maxL = pL;
    maxR = pR;
}

void dspRunPackScaledPlanar(
    QuantapDSPBlock* blk,
    const double* inL,
    const double* inR,
    double gain,
    double* tmpL,
    double* tmpR,
    int frames,
    uint8_t* dst,
    float* pL,
    float* pR) noexcept {
    if (gain == 1.0) {
        dspBlockPackPlanar(blk, inL, inR, dst, pL, pR);
        return;
    }
    vDSP_vsmulD(inL, 1, &gain, tmpL, 1, (vDSP_Length)frames);
    vDSP_vsmulD(inR, 1, &gain, tmpR, 1, (vDSP_Length)frames);
    dspBlockPackPlanar(blk, tmpL, tmpR, dst, pL, pR);
}

} // namespace

void dspRunProcessCompare(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    uint64_t blockStartByte,
    uint64_t cEpoch,
    uint32_t chromeMask,
    int frames,
    bool hearingHold,
    bool leavingHold,
    CompareBusyGuard& compareGuard,
    CompareStepState& st,
    float* pL,
    float* pR) noexcept {
    if (run->compare.load(std::memory_order_acquire) == nullptr && run->seenCompare == nullptr) {
        return;
    }
    run->compareBusy.store(1, std::memory_order_seq_cst);
    compareGuard.active = true;
    const uint32_t cmpEpoch = run->compareEpoch.load(std::memory_order_seq_cst);
    QuantapDSPBlock* cmp = run->compare.load(std::memory_order_seq_cst);
    st.cmp = cmp;
    if (cmp != run->seenCompare || cmpEpoch != run->seenCompareEpoch) {
        run->seenCompare = cmp;
        run->seenCompareEpoch = cmpEpoch;
        run->seenCompareCeiling = 0;
        run->compareFrames = 0;
        run->lastCompareFrames.store(0, std::memory_order_release);
        run->egressDelayA.clear();
        run->egressDelayAFill = 0;
        run->egressDelayB.clear();
    }
    st.compareNeed = run->compareNeed.load(std::memory_order_acquire);
    if (cmp == nullptr) return;

    if (cEpoch != run->seenCompareCeiling) {
        run->seenCompareCeiling = cEpoch;
        uint64_t bits = run->ceilingBits.load(std::memory_order_acquire);
        double db = 0;
        memcpy(&db, &bits, sizeof(db));
        quantap_dsp_block_set_ceiling(cmp, db);
    }
    quantap_dsp_block_set_bits(cmp, run->outputBits.load(std::memory_order_acquire));
    const int cmpTransportBpf = run->packedBpf.load(std::memory_order_acquire);
    quantap_dsp_block_set_container(cmp, cmpTransportBpf >= 8 ? 32 : 24);
    quantap_dsp_block_set_solo(cmp, run->solo.load(std::memory_order_acquire));
    const int cmpXfeed = run->compareCrossfeed.load(std::memory_order_acquire);
    quantap_dsp_block_set_crossfeed(cmp, cmpXfeed >= 0 ? cmpXfeed : run->crossfeed.load(std::memory_order_acquire));
    quantap_dsp_block_set_binaural(cmp, cmpXfeed >= 0 ? 0 : run->binaural.load(std::memory_order_acquire));
    quantap_dsp_block_set_loudness(cmp, run->loudness.load(std::memory_order_acquire));
    quantap_dsp_block_set_dither(cmp, run->dither.load(std::memory_order_acquire));
    const double rawGainB = run->compareGainB.load(std::memory_order_acquire);
    // Positive A/B trim runs pre-limiter so cmp's True-Peak Limiter prevents clipping.
    cmp->preLimiterGain = rawGainB > 1.0 ? rawGainB : 1.0;
    st.postGainB = rawGainB > 1.0 ? 1.0 : rawGainB;

    float cL = 0, cR = 0;
    cmp->ingressStartByte = blockStartByte;
    cmp->hasIngressStartByte = true;
    quantap_dsp_block_process_words(
        cmp, scratch.words, nullptr, nullptr,
        run->compareBypass.load(std::memory_order_acquire),
        nullptr, &cL, &cR);
    cmp->hasIngressStartByte = false;
    st.padAOut = run->comparePadA.load(std::memory_order_acquire);
    const int padBOut = run->comparePadB.load(std::memory_order_acquire);
    if (st.padAOut > 0 && b != nullptr) {
        run->egressDelayA.push(b->outL.data(), b->outR.data(), frames);
        run->egressDelayAFill = std::min(run->egressDelayAFill + frames, st.padAOut + frames);
        if (run->egressDelayAFill >= st.padAOut) {
            run->egressDelayA.read(scratch.aL, scratch.aR, frames, st.padAOut);
            st.effAL = scratch.aL;
            st.effAR = scratch.aR;
        }
    }
    st.effBL = cmp->outL.data();
    st.effBR = cmp->outR.data();
    if (padBOut > 0) {
        run->egressDelayB.push(cmp->outL.data(), cmp->outR.data(), frames);
        run->egressDelayB.read(scratch.bL, scratch.bR, frames, padBOut);
        st.effBL = scratch.bL;
        st.effBR = scratch.bR;
    }
    run->compareFrames += (uint64_t)cmp->blockFrames;
    run->lastCompareFrames.store(run->compareFrames, std::memory_order_release);
    const int padAPrimed = st.padAOut <= 0 || run->egressDelayAFill >= st.padAOut ? 1 : 0;
    if (padAPrimed != 0 &&
        quantap_dsp_run_compare_chrome_due(
            run->compareChromeOn.load(std::memory_order_acquire),
            (chromeMask & (uint32_t)quantapDSPChromeMaskCompare) != 0 ? 1 : 0) != 0) {
        dspRunPublishCompareChromeRT(run, cmp, st.effBL, st.effBR, st.postGainB);
    }
    if (hearingHold || leavingHold) {
        const bool usePre = cmp->hasPreOutGainPeaks;
        dspRunPackScaledPlanar(
            cmp, st.effBL, st.effBR, st.postGainB,
            scratch.mixL, scratch.mixR, frames, scratch.comparePacked,
            usePre ? nullptr : &cL, usePre ? nullptr : &cR);
        if (usePre) {
            cL = std::min(1.0f, static_cast<float>(cmp->preOutGainPeakL * st.postGainB));
            cR = std::min(1.0f, static_cast<float>(cmp->preOutGainPeakR * st.postGainB));
        }
    }
    if (quantap_dsp_lane_compare_ready(
            1, run->hearCompare.load(std::memory_order_acquire), run->compareFrames, st.compareNeed)) {
        st.comparePtr = scratch.comparePacked;
        *pL = cL;
        *pR = cR;
    }
}

void dspRunPrepareHold(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    int toneABBypass,
    int container,
    int dryDue,
    bool hearingHold,
    bool leavingHold,
    int abHoldSnap,
    const float** outHoldSrc,
    const uint8_t** outHoldPtr,
    int* outWantHold,
    float* pL,
    float* pR) noexcept {
    run->holdMeterBlock += 1;
    const int compareActive = run->hearCompare.load(std::memory_order_acquire) != 0;
    const int wantHold = (hearingHold || leavingHold)
                             ? quantap_may_pack_diagnostic_hold(
                                   hearingHold, leavingHold, compareActive, 0, run->holdMeterBlock)
                             : 0;
    const double holdGainB = run->compareGainB.load(std::memory_order_acquire);
    const bool wantDryTone = (run->holdDry.load(std::memory_order_acquire) != 0) || !toneShapesRT(b, toneABBypass);
    const bool loudnessActive = quantap_loudness_wanted(&b->loudness) != 0;
    const int cmpXf = run->compareCrossfeed.load(std::memory_order_acquire);
    const bool xfeedActive = cmpXf >= 0
                                 ? (quantap_crossfeed_code_preset(cmpXf) != 0)
                                 : (quantap_crossfeed_code_preset(b->xfeed.requested.load(std::memory_order_acquire)) != 0 ||
                                    quantap_crossfeed_is_active(&b->xfeed) != 0);
    const bool binauralActive = cmpXf >= 0
                                    ? false
                                    : (quantap_binaural_code_preset(b->binaural.requested.load(std::memory_order_acquire)) != 0 ||
                                       quantap_binaural_is_active(&b->binaural) != 0);
    const bool canUseDryWords = (dryDue != 0) && wantDryTone && !loudnessActive && !xfeedActive && !binauralActive;
    const float* const holdSrc = canUseDryWords ? scratch.dryHold : scratch.holdFloat;
    const uint8_t* holdPtr = nullptr;

    if (wantHold) {
        float hL = 0, hR = 0;
        const int holdBits = container >= 32 ? 32 : 24;
        const double targetL = b->outGainTargetL;
        const double targetR = b->outGainTargetR;
        if (b->holdGainPrimed == 0) {
            b->holdGainL = b->outGainL;
            b->holdGainR = b->outGainR;
            b->holdGainTargetL = b->holdGainL;
            b->holdGainTargetR = b->holdGainR;
            b->holdGainRampLeft = 0;
            b->holdGainStepL = 0.0;
            b->holdGainStepR = 0.0;
            b->holdGainPrimed = 1;
        }
        if (targetL != b->holdGainTargetL || targetR != b->holdGainTargetR) {
            const int rampFrames = std::max(1, static_cast<int>(std::llround(std::max(b->sampleRate, 1.0) * 0.020)));
            b->holdGainTargetL = targetL;
            b->holdGainTargetR = targetR;
            b->holdGainRampLeft = rampFrames;
            b->holdGainStepL = (targetL - b->holdGainL) / static_cast<double>(rampFrames);
            b->holdGainStepR = (targetR - b->holdGainR) / static_cast<double>(rampFrames);
        }
        const int rampK = std::min(b->blockFrames, b->holdGainRampLeft);
        const double startL = b->holdGainL;
        const double startR = b->holdGainR;
        const double stepL = b->holdGainStepL;
        const double stepR = b->holdGainStepR;
        const bool ramping = rampK > 0;
        const bool hasOutGain = ramping || (startL != 1.0 || startR != 1.0) || (targetL != 1.0 || targetR != 1.0);
        auto sampleGainAt = [&](int i, double& curL, double& curR) {
            if (i < rampK) {
                if (i + 1 == b->holdGainRampLeft) {
                    curL = targetL;
                    curR = targetR;
                } else {
                    const double stepIdx = static_cast<double>(i + 1);
                    curL = startL + stepL * stepIdx;
                    curR = startR + stepR * stepIdx;
                }
            } else {
                curL = targetL;
                curR = targetR;
            }
        };
        bool havePreHoldPeaks = false;
        float preHoldL = 0.0f;
        float preHoldR = 0.0f;
        if (canUseDryWords && holdGainB == 1.0 && !hasOutGain) {
            quantap_dsp_pack_hold_words(scratch.dryWords, b->blockFrames, b->multiplier, holdBits, scratch.holdPacked, &hL, &hR);
        } else if (canUseDryWords) {
            double effHoldGain = holdGainB;
            int32_t preMaxL = 0;
            int32_t preMaxR = 0;
            if (effHoldGain > 1.0 || hasOutGain) {
                scanStereoPeakInt32NEON(scratch.dryWords, b->blockFrames, preMaxL, preMaxR);
                if (effHoldGain > 1.0) {
                    const double peakNorm = static_cast<double>(std::max(preMaxL, preMaxR)) / quantap::pcm::kInt32MaxD;
                    if (peakNorm * effHoldGain > 1.0) effHoldGain = 1.0 / peakNorm;
                }
                if (hasOutGain) {
                    havePreHoldPeaks = true;
                    preHoldL = std::min(
                        1.0f, static_cast<float>((static_cast<double>(preMaxL) / quantap::pcm::kInt32MaxD) * effHoldGain));
                    preHoldR = std::min(
                        1.0f, static_cast<float>((static_cast<double>(preMaxR) / quantap::pcm::kInt32MaxD) * effHoldGain));
                }
            }
            for (int i = 0; i < b->blockFrames; ++i) {
                double curL = targetL;
                double curR = targetR;
                sampleGainAt(i, curL, curR);
                const double scaleL = effHoldGain * curL;
                const double scaleR = effHoldGain * curR;
                const int idxL = i * 2;
                const int idxR = idxL + 1;
                const double scaledL = std::clamp(
                    static_cast<double>(scratch.dryWords[idxL]) * scaleL,
                    quantap::pcm::kInt32MinD,
                    quantap::pcm::kInt32MaxD);
                const double scaledR = std::clamp(
                    static_cast<double>(scratch.dryWords[idxR]) * scaleR,
                    quantap::pcm::kInt32MinD,
                    quantap::pcm::kInt32MaxD);
                scratch.dryWords[idxL] = static_cast<int32_t>(std::llrint(scaledL));
                scratch.dryWords[idxR] = static_cast<int32_t>(std::llrint(scaledR));
                scratch.dryHold[idxL] = static_cast<float>(static_cast<double>(scratch.dryHold[idxL]) * scaleL);
                scratch.dryHold[idxR] = static_cast<float>(static_cast<double>(scratch.dryHold[idxR]) * scaleR);
            }
            quantap_dsp_pack_hold_words(
                scratch.dryWords, b->blockFrames, b->multiplier, holdBits, scratch.holdPacked,
                havePreHoldPeaks ? nullptr : &hL, havePreHoldPeaks ? nullptr : &hR);
        } else {
            if (holdGainB != 1.0 || hasOutGain) {
                double effHoldGain = holdGainB;
                float preMaxL = 0.0f;
                float preMaxR = 0.0f;
                if (effHoldGain > 1.0 || hasOutGain) {
                    scanStereoPeakFloatNEON(scratch.holdFloat, b->blockFrames, preMaxL, preMaxR);
                    if (effHoldGain > 1.0) {
                        const float maxFloat = std::max(preMaxL, preMaxR);
                        if (static_cast<double>(maxFloat) * effHoldGain > 1.0) {
                            effHoldGain = 1.0 / static_cast<double>(maxFloat);
                        }
                    }
                    if (hasOutGain) {
                        havePreHoldPeaks = true;
                        preHoldL = std::min(1.0f, static_cast<float>(static_cast<double>(preMaxL) * effHoldGain));
                        preHoldR = std::min(1.0f, static_cast<float>(static_cast<double>(preMaxR) * effHoldGain));
                    }
                }
                for (int i = 0; i < b->blockFrames; ++i) {
                    double curL = targetL;
                    double curR = targetR;
                    sampleGainAt(i, curL, curR);
                    const int idxL = i * 2;
                    const int idxR = idxL + 1;
                    scratch.holdFloat[idxL] *= static_cast<float>(effHoldGain * curL);
                    scratch.holdFloat[idxR] *= static_cast<float>(effHoldGain * curR);
                }
            }
            quantap_dsp_pack_hold(
                holdSrc, b->blockFrames, b->multiplier, holdBits, scratch.holdPacked,
                havePreHoldPeaks ? nullptr : &hL, havePreHoldPeaks ? nullptr : &hR);
        }
        if (havePreHoldPeaks) {
            hL = preHoldL;
            hR = preHoldR;
        }
        if (rampK > 0) {
            b->holdGainRampLeft -= rampK;
            if (b->holdGainRampLeft == 0) {
                b->holdGainL = targetL;
                b->holdGainR = targetR;
                b->holdGainStepL = 0.0;
                b->holdGainStepR = 0.0;
            } else {
                b->holdGainL = startL + stepL * static_cast<double>(rampK);
                b->holdGainR = startR + stepR * static_cast<double>(rampK);
            }
        }
        holdPtr = scratch.holdPacked;
        if (abHoldSnap != 0) {
            *pL = hL;
            *pR = hR;
        }
    } else {
        b->holdGainL = b->outGainL;
        b->holdGainR = b->outGainR;
        b->holdGainTargetL = b->outGainL;
        b->holdGainTargetR = b->outGainR;
        b->holdGainRampLeft = 0;
        b->holdGainStepL = 0.0;
        b->holdGainStepR = 0.0;
        b->holdGainPrimed = 1;
    }
    *outHoldSrc = holdSrc;
    *outHoldPtr = holdPtr;
    *outWantHold = wantHold;
}

int dspRunMixAndSelectLane(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    const CompareStepState& st,
    bool deferPackA,
    const uint8_t* holdPtr,
    int abHoldSnap,
    int frames,
    int container,
    const double** outMeterL,
    const double** outMeterR,
    float* pL,
    float* pR) noexcept {
    const int want = quantap_dsp_lane_want(abHoldSnap, st.comparePtr != nullptr ? 1 : 0);
    const int fadeFrames = quantap_dsp_lane_fade_frames(b->sampleRate * b->multiplier, frames);
    const double* meterL = st.effAL != nullptr ? st.effAL : b->outL.data();
    const double* meterR = st.effAR != nullptr ? st.effAR : b->outR.data();
    int lane = quantapDSPLaneLive;

    if (st.cmp != nullptr && st.effAL != nullptr && st.effAR != nullptr && st.effBL != nullptr && st.effBR != nullptr &&
        want != quantapDSPLaneHold && run->lane != quantapDSPLaneHold) {
        const int from = run->lane;
        const int primed = run->lanePrimed;
        run->lane = want;
        run->lanePrimed = 1;
        lane = want;
        if (!primed || from == want || fadeFrames <= 0) {
            if (want == quantapDSPLaneCompare) {
                const bool usePre = st.cmp != nullptr && st.cmp->hasPreOutGainPeaks;
                dspRunPackScaledPlanar(
                    st.cmp, st.effBL, st.effBR, st.postGainB,
                    scratch.mixL, scratch.mixR, frames, scratch.packed,
                    usePre ? nullptr : pL, usePre ? nullptr : pR);
                if (usePre) {
                    if (pL != nullptr) *pL = std::min(1.0f, static_cast<float>(st.cmp->preOutGainPeakL * st.postGainB));
                    if (pR != nullptr) *pR = std::min(1.0f, static_cast<float>(st.cmp->preOutGainPeakR * st.postGainB));
                }
                meterL = st.postGainB == 1.0 ? st.effBL : scratch.mixL;
                meterR = st.postGainB == 1.0 ? st.effBR : scratch.mixR;
            } else {
                if (deferPackA || st.padAOut > 0) {
                    const bool usePre = b->hasPreOutGainPeaks;
                    dspBlockPackPlanar(
                        b, st.effAL, st.effAR, scratch.packed,
                        usePre ? nullptr : pL, usePre ? nullptr : pR);
                    if (usePre) {
                        if (pL != nullptr) *pL = b->preOutGainPeakL;
                        if (pR != nullptr) *pR = b->preOutGainPeakR;
                    }
                }
                meterL = st.effAL;
                meterR = st.effAR;
            }
        } else {
            const int nFade = std::min(fadeFrames, frames);
            constexpr int kFadeChunk = 64;
            double weights[kFadeChunk];
            const double* bSrcL = st.effBL;
            const double* bSrcR = st.effBR;
            if (st.postGainB != 1.0) {
                vDSP_vsmulD(st.effBL, 1, &st.postGainB, scratch.bL, 1, (vDSP_Length)frames);
                vDSP_vsmulD(st.effBR, 1, &st.postGainB, scratch.bR, 1, (vDSP_Length)frames);
                bSrcL = scratch.bL;
                bSrcR = scratch.bR;
            }
            const double* outL = want == quantapDSPLaneCompare ? st.effAL : bSrcL;
            const double* outR = want == quantapDSPLaneCompare ? st.effAR : bSrcR;
            const double* inL = want == quantapDSPLaneCompare ? bSrcL : st.effAL;
            const double* inR = want == quantapDSPLaneCompare ? bSrcR : st.effAR;
            for (int off = 0; off < nFade; off += kFadeChunk) {
                const int chunk = std::min(kFadeChunk, nFade - off);
                for (int k = 0; k < chunk; ++k) {
                    weights[k] = quantap_dsp_lane_incoming_weight(off + k, nFade);
                }
                quantap::mix::lerp(scratch.mixL + off, outL + off, inL + off, weights, chunk);
                quantap::mix::lerp(scratch.mixR + off, outR + off, inR + off, weights, chunk);
            }
            if (nFade < frames) {
                const size_t tailBytes = (size_t)(frames - nFade) * sizeof(double);
                memcpy(scratch.mixL + nFade, inL + nFade, tailBytes);
                memcpy(scratch.mixR + nFade, inR + nFade, tailBytes);
            }
            QuantapDSPBlock* fadeOwner = want == quantapDSPLaneCompare ? st.cmp : b;
            const bool usePre = fadeOwner != nullptr && fadeOwner->hasPreOutGainPeaks;
            dspBlockPackPlanar(
                fadeOwner, scratch.mixL, scratch.mixR, scratch.packed,
                usePre ? nullptr : pL, usePre ? nullptr : pR);
            if (usePre) {
                const double fadePostGain = want == quantapDSPLaneCompare ? st.postGainB : 1.0;
                if (pL != nullptr) *pL = std::min(1.0f, static_cast<float>(fadeOwner->preOutGainPeakL * fadePostGain));
                if (pR != nullptr) *pR = std::min(1.0f, static_cast<float>(fadeOwner->preOutGainPeakR * fadePostGain));
            }
            meterL = scratch.mixL;
            meterR = scratch.mixR;
        }
    } else {
        if (deferPackA && st.effAL != nullptr && st.effAR != nullptr) {
            const bool usePre = b->hasPreOutGainPeaks;
            dspBlockPackPlanar(
                b, st.effAL, st.effAR, scratch.packed,
                usePre ? nullptr : pL, usePre ? nullptr : pR);
            if (usePre) {
                if (pL != nullptr) *pL = b->preOutGainPeakL;
                if (pR != nullptr) *pR = b->preOutGainPeakR;
            }
        }
        lane = applyDSPLane(
            &run->lane, &run->lanePrimed, run->laneDither, want,
            scratch.packed, st.comparePtr, holdPtr, frames, fadeFrames, container, nullptr);
        if (lane == quantapDSPLaneCompare && st.effBL != nullptr && st.effBR != nullptr) {
            meterL = st.effBL;
            meterR = st.effBR;
        }
    }
    *outMeterL = meterL;
    *outMeterR = meterR;
    return lane;
}

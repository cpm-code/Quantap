#include "DSPBlockInternal.hpp"
#include "AudioTimingAcc.hpp"
#include "DSPBlockLane.hpp"
#include "DSPLoopPressureDoor.h"
#include "LivePipelineDoor.h"
#include "SourceToSinkHTTPFeed.hpp"
#include "QuantapHeap.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoMix.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <memory>

int dspRunRingWrite(
    QuantapDSPRun* run,
    LockFreePCMRingBuffer* ring,
    const void* bytes,
    int length,
    int bpf,
    int ceiling,
    uint32_t gen);

static void notePeak(std::atomic<float>& slot, float v) {
    float cur = slot.load(std::memory_order_relaxed);
    while (v > cur && !slot.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
    }
}

/// Pre-PEQ TAP as float: the same scale and rounding as the tone buffer when PEQ is flat.
static void liftDryRT(const int32_t* words, float* out, int frames) QUANTAP_RT {
    const auto n = (vDSP_Length)(frames * 2);
    vDSP_vflt32(words, 1, out, 1, n);
    const float inv = quantap::pcm::kInt32UnitF;
    vDSP_vsmul(out, 1, &inv, out, 1, n);
}

static int toneShapesRT(const QuantapDSPBlock* b, int toneABBypass) QUANTAP_RT {
    if (b == nullptr || b->tone == nullptr || toneABBypass != 0) return 0;
    const ToneStage* stage = b->tone->incoming != nullptr ? b->tone->incoming : b->tone->current;
    return stage != nullptr && !stage->bypass ? 1 : 0;
}

/// One contiguous, zeroed, prefaulted block holds every per-block buffer the DSP thread
/// uses, sized once for the block and output frame counts; allocation failure fails closed.
struct RunScratch {
    int32_t* words = nullptr;
    int32_t* dryWords = nullptr;
    float *tone = nullptr, *holdFloat = nullptr, *dryIn = nullptr, *dryHold = nullptr;
    double *aL = nullptr, *aR = nullptr, *bL = nullptr, *bR = nullptr, *mixL = nullptr, *mixR = nullptr;
    uint8_t *packed = nullptr, *comparePacked = nullptr, *holdPacked = nullptr;
    QuantapHeapPtr<void> base;

    static size_t aligned(size_t bytes) { return (bytes + 63) & ~static_cast<size_t>(63); }

    bool carve(int blockFrames, int outFrames) {
        const size_t wordBytes = static_cast<size_t>(std::max(blockFrames, 0)) * 2 * sizeof(int32_t);
        const size_t floatBytes = static_cast<size_t>(std::max(blockFrames, 0)) * 2 * sizeof(float);
        const size_t doubleOutBytes = static_cast<size_t>(std::max(outFrames, 0)) * sizeof(double);
        const size_t packBytes = static_cast<size_t>(std::max(outFrames, 0)) * 8;
        const size_t total =
            aligned(wordBytes) * 2 + 4 * aligned(floatBytes) + 6 * aligned(doubleOutBytes) + 3 * aligned(packBytes);
        if (total == 0) return true;
        base.reset(std::calloc(total, 1));
        if (base == nullptr) return false;
        auto* at = static_cast<uint8_t*>(base.get());
        const auto take = [&at](size_t bytes) {
            uint8_t* p = at;
            at += aligned(bytes);
            return p;
        };
        words = reinterpret_cast<int32_t*>(take(wordBytes));
        dryWords = reinterpret_cast<int32_t*>(take(wordBytes));
        tone = reinterpret_cast<float*>(take(floatBytes));
        holdFloat = reinterpret_cast<float*>(take(floatBytes));
        dryIn = reinterpret_cast<float*>(take(floatBytes));
        dryHold = reinterpret_cast<float*>(take(floatBytes));
        aL = reinterpret_cast<double*>(take(doubleOutBytes));
        aR = reinterpret_cast<double*>(take(doubleOutBytes));
        bL = reinterpret_cast<double*>(take(doubleOutBytes));
        bR = reinterpret_cast<double*>(take(doubleOutBytes));
        mixL = reinterpret_cast<double*>(take(doubleOutBytes));
        mixR = reinterpret_cast<double*>(take(doubleOutBytes));
        packed = take(packBytes);
        comparePacked = take(packBytes);
        holdPacked = take(packBytes);
        prefault(base.get(), total);
        return true;
    }
};

namespace {

struct CompareBusyGuard {
    QuantapDSPRun* run;
    bool active = false;
    ~CompareBusyGuard() {
        if (active) dspRunCompareDone(run);
    }
};

struct CompareStepState {
    QuantapDSPBlock* cmp = nullptr;
    const uint8_t* comparePtr = nullptr;
    int compareNeed = 0;
    const double* effAL = nullptr;
    const double* effAR = nullptr;
    const double* effBL = nullptr;
    const double* effBR = nullptr;
    int padAOut = 0;
    double postGainB = 1.0;
};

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

bool dspRunHandleReset(QuantapDSPRun* run, QuantapDSPBlock* b) noexcept {
    if (!run->reset.exchange(0, std::memory_order_acq_rel)) {
        return false;
    }
    dspBlockResetRT(b);
    run->compareBusy.store(1, std::memory_order_seq_cst);
    if (QuantapDSPBlock* cmp = run->compare.load(std::memory_order_seq_cst)) {
        dspBlockResetRT(cmp);
    }
    dspRunCompareDone(run);
    run->tapDelay.clear();
    run->dryDelay.clear();
    run->dryWordsDelay.clear();
    run->egressDelayA.clear();
    run->egressDelayAFill = 0;
    run->egressDelayB.clear();
    quantap_dsp_lane_clear(&run->lane, &run->lanePrimed);
    run->compareFrames = 0;
    run->tapFrames.store(0, std::memory_order_relaxed);
    // Wipe ingress so pre-reset samples cannot re-enter the FDL.
    if (LockFreePCMRingBuffer* ring = run->ingressRing.load(std::memory_order_acquire)) ring->wipe();
    run->timing.reset();
    run->ingressFedNs = 0;
    run->ingressStarveNotedNs = 0;
    run->peakL.store(0, std::memory_order_relaxed);
    run->peakR.store(0, std::memory_order_relaxed);
    run->peakHeldL.store(0, std::memory_order_relaxed);
    run->peakHeldR.store(0, std::memory_order_relaxed);
    run->peakNoted.store(0, std::memory_order_relaxed);
    dspRunClearMeterWindows(run);
    return true;
}

void dspRunSyncBlockParams(QuantapDSPRun* run, QuantapDSPBlock* b, uint64_t cEpoch) noexcept {
    if (b == nullptr) return;
    if (cEpoch != run->seenCeiling) {
        run->seenCeiling = cEpoch;
        uint64_t bits = run->ceilingBits.load(std::memory_order_acquire);
        double db = 0;
        memcpy(&db, &bits, sizeof(db));
        quantap_dsp_block_set_ceiling(b, db);
    }
    quantap_dsp_block_set_bits(b, run->outputBits.load(std::memory_order_acquire));
    const int transportBpf = run->packedBpf.load(std::memory_order_acquire);
    quantap_dsp_block_set_container(b, transportBpf >= 8 ? 32 : 24);
    quantap_dsp_block_set_solo(b, run->solo.load(std::memory_order_acquire));
    quantap_dsp_block_set_crossfeed(b, run->crossfeed.load(std::memory_order_acquire));
    quantap_dsp_block_set_loudness(b, run->loudness.load(std::memory_order_acquire));
    quantap_dsp_block_set_dither(b, run->dither.load(std::memory_order_acquire));
}

bool dspRunWaitForIngress(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    LockFreePCMRingBuffer* ingressRing,
    int inBytes,
    int64_t* outInFrames) noexcept {
    const int leadFrames = std::max(run->egressLeadFrames.load(std::memory_order_acquire), 0);
    ingressRing->setConsumerFloorFor(leadFrames, inBytes / 8, 8);
    size_t avail = ingressRing->availableBytes();
    const size_t need = (size_t)inBytes + (size_t)leadFrames * 8u;
    if (avail < need) {
        const uint64_t nowNs = quantap_now_ns();
        const double budgetNs = quantap_live_pipeline_block_budget_ns(b->sampleRate, b->blockFrames);
        uint64_t noted = run->ingressStarveNotedNs;
        if (quantap_dsp_loop_starve_note(nowNs, run->ingressFedNs, noted, budgetNs, &noted) != 0) {
            run->diagIngressStarve.fetch_add(1, std::memory_order_relaxed);
        }
        run->ingressStarveNotedNs = noted;
        quantap_timing_dsp_tick(&run->timing, nowNs);
        run->asleep.store(1, std::memory_order_seq_cst);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        avail = ingressRing->availableBytes();
        if (avail < need) run->wake.waitFor(20LL * 1000 * 1000);
        run->asleep.store(0, std::memory_order_release);
        return false;
    }
    *outInFrames = (int64_t)(avail / 8u);
    return true;
}

void dspRunProcessCompare(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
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
    quantap_dsp_block_set_loudness(cmp, run->loudness.load(std::memory_order_acquire));
    quantap_dsp_block_set_dither(cmp, run->dither.load(std::memory_order_acquire));
    const double rawGainB = run->compareGainB.load(std::memory_order_acquire);
    // Positive A/B trim runs pre-limiter so cmp's True-Peak Limiter prevents clipping.
    cmp->preLimiterGain = rawGainB > 1.0 ? rawGainB : 1.0;
    st.postGainB = rawGainB > 1.0 ? 1.0 : rawGainB;

    float cL = 0, cR = 0;
    quantap_dsp_block_process_words(
        cmp, scratch.words, nullptr, nullptr,
        run->compareBypass.load(std::memory_order_acquire),
        nullptr, &cL, &cR);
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
    const int padAPrimed = st.padAOut <= 0 || run->egressDelayAFill >= st.padAOut ? 1 : 0;
    if (padAPrimed != 0 &&
        quantap_dsp_run_compare_chrome_due(
            run->compareChromeOn.load(std::memory_order_acquire),
            (chromeMask & (uint32_t)quantapDSPChromeMaskCompare) != 0 ? 1 : 0) != 0) {
        dspRunPublishCompareChromeRT(run, cmp, st.effBL, st.effBR, st.postGainB);
    }
    if (hearingHold || leavingHold) {
        dspRunPackScaledPlanar(
            cmp, st.effBL, st.effBR, st.postGainB,
            scratch.mixL, scratch.mixR, frames, scratch.comparePacked, &cL, &cR);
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
    const bool canUseDryWords = (dryDue != 0) && wantDryTone && !loudnessActive && !xfeedActive;
    const float* const holdSrc = canUseDryWords ? scratch.dryHold : scratch.holdFloat;
    const uint8_t* holdPtr = nullptr;

    if (wantHold) {
        float hL = 0, hR = 0;
        const int holdBits = container >= 32 ? 32 : 24;
        if (canUseDryWords && holdGainB == 1.0) {
            quantap_dsp_pack_hold_words(scratch.dryWords, b->blockFrames, b->multiplier, holdBits, scratch.holdPacked, &hL, &hR);
        } else if (canUseDryWords) {
            double effHoldGain = holdGainB;
            if (effHoldGain > 1.0) {
                int32_t maxSample = 0;
                for (int i = 0; i < b->blockFrames * 2; ++i) {
                    const int32_t v = scratch.dryWords[i];
                    const int32_t mag = v == INT32_MIN ? INT32_MAX : (v < 0 ? -v : v);
                    if (mag > maxSample) maxSample = mag;
                }
                const double peakNorm = static_cast<double>(maxSample) / static_cast<double>(INT32_MAX);
                if (peakNorm * effHoldGain > 1.0) effHoldGain = 1.0 / peakNorm;
            }
            for (int i = 0; i < b->blockFrames * 2; ++i) {
                const double scaled = std::clamp(
                    static_cast<double>(scratch.dryWords[i]) * effHoldGain,
                    static_cast<double>(INT32_MIN),
                    static_cast<double>(INT32_MAX));
                scratch.dryWords[i] = static_cast<int32_t>(std::llrint(scaled));
                scratch.dryHold[i] = static_cast<float>(static_cast<double>(scratch.dryHold[i]) * effHoldGain);
            }
            quantap_dsp_pack_hold_words(scratch.dryWords, b->blockFrames, b->multiplier, holdBits, scratch.holdPacked, &hL, &hR);
        } else {
            if (holdGainB != 1.0) {
                double effHoldGain = holdGainB;
                if (effHoldGain > 1.0) {
                    float maxFloat = 0.f;
                    for (int i = 0; i < b->blockFrames * 2; ++i) {
                        const float a = std::fabs(scratch.holdFloat[i]);
                        if (a > maxFloat) maxFloat = a;
                    }
                    if (static_cast<double>(maxFloat) * effHoldGain > 1.0) {
                        effHoldGain = 1.0 / static_cast<double>(maxFloat);
                    }
                }
                const float g = static_cast<float>(effHoldGain);
                for (int i = 0; i < b->blockFrames * 2; ++i) {
                    scratch.holdFloat[i] *= g;
                }
            }
            quantap_dsp_pack_hold(holdSrc, b->blockFrames, b->multiplier, holdBits, scratch.holdPacked, &hL, &hR);
        }
        holdPtr = scratch.holdPacked;
        if (abHoldSnap != 0) {
            *pL = hL;
            *pR = hR;
        }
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
                dspRunPackScaledPlanar(
                    st.cmp, st.effBL, st.effBR, st.postGainB,
                    scratch.mixL, scratch.mixR, frames, scratch.packed, pL, pR);
                meterL = st.postGainB == 1.0 ? st.effBL : scratch.mixL;
                meterR = st.postGainB == 1.0 ? st.effBR : scratch.mixR;
            } else {
                if (deferPackA || st.padAOut > 0) {
                    dspBlockPackPlanar(b, st.effAL, st.effAR, scratch.packed, pL, pR);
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
            dspBlockPackPlanar(fadeOwner, scratch.mixL, scratch.mixR, scratch.packed, pL, pR);
            meterL = scratch.mixL;
            meterR = scratch.mixR;
        }
    } else {
        if (deferPackA && st.effAL != nullptr && st.effAR != nullptr) {
            dspBlockPackPlanar(b, st.effAL, st.effAR, scratch.packed, pL, pR);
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

bool dspRunWriteEgressAndMetrics(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    const CompareStepState& st,
    QuantapDSPNanos& nanos,
    int frames,
    int bpf,
    int container,
    uint32_t egressGen,
    int64_t e2eFrame,
    uint64_t e2eOrigin,
    int64_t inFrames,
    uint64_t t0,
    int abHoldSnap,
    int wantHold,
    const float* holdSrc,
    const double* meterL,
    const double* meterR,
    float pL,
    float pR,
    int toneABBypass,
    int chromeOn,
    int meterTap,
    int dryDue,
    int lane) noexcept {
    const int nbytes = frames * bpf;
    LockFreePCMRingBuffer* egressRing = run->egressRing.load(std::memory_order_acquire);
    const int packedBpf = run->packedBpf.load(std::memory_order_acquire);
    const int packedCeiling = run->packedCeiling.load(std::memory_order_acquire);
    if (quantap_dsp_run_egress_silent_until_hold(
            run->tapFrames.load(std::memory_order_relaxed),
            run->holdDelay.load(std::memory_order_acquire)) != 0) {
        memset(scratch.packed, 0, (size_t)nbytes);
    }
    const uint64_t e2eAt = egressRing != nullptr ? egressRing->totalWritten() : 0;
    const int written = dspRunRingWrite(
        run, egressRing, scratch.packed, nbytes, packedBpf, packedCeiling, egressGen);
    if (written > 0) {
        quantap_source_to_sink_http_feed_from_ring(
            egressRing, scratch.packed, written, packedBpf, packedCeiling);
    }
    // Retract `written` bytes if a reset arrived after the pre-write check and raced the session's ring flush.
    if (run->reset.load(std::memory_order_acquire)) {
        if (written > 0 && egressRing != nullptr) {
            egressRing->discardNewest((size_t)written);
            quantap_source_to_sink_http_feed_discard_newest(egressRing, written);
            run->diagResetDiscard.fetch_add(1, std::memory_order_relaxed);
        }
        return false;
    }
    if (written > 0 && e2eFrame >= 0 && b->blockFrames > 0) {
        quantap_timing_e2e_forward(
            egressRing, e2eAt, written, e2eFrame, (double)frames / (double)b->blockFrames, bpf, e2eOrigin);
    }
    if (written > 0) {
        run->diagBlocks.fetch_add(1, std::memory_order_relaxed);
        run->diagEgressBytes.fetch_add((uint64_t)written, std::memory_order_relaxed);
    }
    if (abHoldSnap != 0 && wantHold != 0) {
        quantap_dsp_run_enqueue_meter_windows_interleaved(run, holdSrc, b->blockFrames, b->sampleRate);
    } else {
        const QuantapDSPBlock* meterBlock = (lane == quantapDSPLaneCompare && st.cmp != nullptr) ? st.cmp : b;
        const int mult = meterBlock->multiplier > 0 ? meterBlock->multiplier : 1;
        const int n = std::min(frames, (int)std::min(meterBlock->outL.size(), meterBlock->outR.size()));
        quantap_dsp_run_enqueue_meter_windows(run, meterL, meterR, n, meterBlock->sampleRate * mult);
    }
    notePeak(run->peakL, pL);
    notePeak(run->peakR, pR);
    run->peakNoted.store(1, std::memory_order_release);
    run->tapFrames.fetch_add((uint64_t)b->blockFrames, std::memory_order_relaxed);
    const uint64_t totalNs = quantap_now_ns() - t0;
    dspRunNoteTimingRT(run, b, &nanos, totalNs, inFrames);
    dspRunPublishBlockChromeRT(
        run, b, st.effAL, st.effAR, nanos, pL, pR, scratch.tone, scratch.holdFloat,
        dryDue ? scratch.dryHold : nullptr, scratch.packed,
        frames, container, toneShapesRT(b, toneABBypass), chromeOn, meterTap, lane, st.cmp, st.compareNeed, totalNs);
    return true;
}

int dspRunLiftTapAndDry(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    uint32_t chromeMask,
    int holdPriming,
    int leavingHold,
    int meterTap) noexcept {
    if (meterTap) {
        run->tapDelay.push(scratch.tone, b->blockFrames);
        run->tapDelay.read(scratch.holdFloat, b->blockFrames, run->holdDelay.load(std::memory_order_acquire));
    }
    const int dryDue = quantap_dsp_run_dry_lift_due(
        holdPriming, leavingHold, (chromeMask & (uint32_t)quantapDSPChromeMaskDry) != 0 ? 1 : 0);
    if (dryDue != 0) {
        const int dryDelayCfg = run->dryHoldDelay.load(std::memory_order_acquire);
        const int delay = dryDelayCfg > 0 ? dryDelayCfg : run->holdDelay.load(std::memory_order_acquire);
        liftDryRT(scratch.words, scratch.dryIn, b->blockFrames);
        run->dryDelay.push(scratch.dryIn, b->blockFrames);
        run->dryDelay.read(scratch.dryHold, b->blockFrames, delay);
        run->dryWordsDelay.push(scratch.words, b->blockFrames);
        run->dryWordsDelay.read(scratch.dryWords, b->blockFrames, delay);
    }
    return dryDue;
}

bool dspRunSetupAndProcessMain(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const RunScratch& scratch,
    int* outToneABBypass,
    uint32_t* outChromeMask,
    int* outChromeOn,
    int* outAbHoldSnap,
    bool* outHearingHold,
    int* outLeavingHold,
    int* outHoldPriming,
    int* outMeterTap,
    bool* outDeferPackA,
    QuantapDSPNanos* outNanos,
    float* pL,
    float* pR) noexcept {
    const int toneABBypass = run->toneAB.load(std::memory_order_acquire);
    const uint32_t chromeMask = run->chromeMask.load(std::memory_order_acquire);
    const int chromeOn = chromeMask != 0 ? 1 : 0;
    const int abHoldSnap = run->abHold.load(std::memory_order_acquire) != 0 ? 1 : 0;
    const int holdArmedSnap = run->holdArmed.load(std::memory_order_acquire) != 0 ? 1 : 0;
    const bool hearingHold = abHoldSnap != 0;
    const int leavingHold = run->lane == 2;
    const int holdPriming = (hearingHold || leavingHold || holdArmedSnap) ? 1 : 0;
    const int meterTap = quantap_dsp_run_meter_tap_wanted(chromeOn, holdPriming, leavingHold);
    const bool deferPackA = !hearingHold && !leavingHold &&
                            run->compare.load(std::memory_order_acquire) != nullptr;
    quantap_signpost_dsp_begin();
    quantap_dsp_block_process_words(
        b, scratch.words, deferPackA ? nullptr : scratch.packed,
        meterTap ? scratch.tone : nullptr, toneABBypass, outNanos, pL, pR);
    quantap_signpost_dsp_end();
    *outToneABBypass = toneABBypass;
    *outChromeMask = chromeMask;
    *outChromeOn = chromeOn;
    *outAbHoldSnap = abHoldSnap;
    *outHearingHold = hearingHold;
    *outLeavingHold = leavingHold;
    *outHoldPriming = holdPriming;
    *outMeterTap = meterTap;
    *outDeferPackA = deferPackA;
    // Drop in-flight output if a reset arrived mid-block so pre-wipe audio is not emitted.
    return run->reset.load(std::memory_order_acquire) == 0;
}

} // namespace

void* runMain(void* arg) {
    auto* run = (QuantapDSPRun*)arg;
    int appliedPri = -1;
    quantap_prefer_path_worker_refresh(&appliedPri);
    QuantapWorkgroupMember wg;
    wg.refresh();
    pthread_setname_np("Quantap.DSP");
    QuantapDSPBlock* b = run->block;
    const int inBytes = b ? b->blockFrames * (int)sizeof(int32_t) * 2 : 0;
    RunScratch scratch;
    if (!scratch.carve(b ? b->blockFrames : 0, b ? b->outFrames : 0)) {
        run->running.store(0, std::memory_order_release);
        return nullptr;
    }
    while (run->running.load(std::memory_order_acquire)) {
        quantap_prefer_path_worker_refresh(&appliedPri);
        wg.refresh();
        if (run->cancel.load(std::memory_order_acquire)) break;
        dspRunAckRingsRT(run);
        const bool didReset = dspRunHandleReset(run, b);
        dspRunApplyHandoffsRT(run, b, didReset);
        const uint64_t cEpoch = run->ceilingEpoch.load(std::memory_order_acquire);
        dspRunSyncBlockParams(run, b, cEpoch);

        LockFreePCMRingBuffer* ingressRing = run->ingressRing.load(std::memory_order_acquire);
        if (ingressRing == nullptr || b == nullptr) {
            run->wake.waitFor(20LL * 1000 * 1000);
            continue;
        }
        if (run->ingest.load(std::memory_order_acquire) == 0) {
            dspRunIngestOffWipeRT(run, ingressRing);
            run->diagIngestOff.fetch_add(1, std::memory_order_relaxed);
            run->wake.waitFor(2LL * 1000 * 1000);
            continue;
        }
        int64_t inFrames = 0;
        if (!dspRunWaitForIngress(run, b, ingressRing, inBytes, &inFrames)) {
            continue;
        }
        // Loaded before the read: a block made from pre-bump input carries the old generation.
        const uint32_t egressGen = run->egressGen.load(std::memory_order_acquire);
        const size_t got = ingressRing->read(scratch.words, (size_t)inBytes);
        if ((int)got < inBytes) continue;
        run->ingressFedNs = quantap_now_ns();
        run->ingressStarveNotedNs = 0;
        uint64_t e2eOrigin = 0;
        const int64_t e2eFrame = quantap_timing_e2e_take(ingressRing, got, 8, &e2eOrigin);
        const uint64_t t0 = quantap_now_ns();
        QuantapDSPNanos nanos{};
        float pL = 0, pR = 0;
        int toneABBypass = 0, chromeOn = 0, abHoldSnap = 0, leavingHold = 0, holdPriming = 0, meterTap = 0;
        uint32_t chromeMask = 0;
        bool hearingHold = false, deferPackA = false;
        if (!dspRunSetupAndProcessMain(
                run, b, scratch, &toneABBypass, &chromeMask, &chromeOn, &abHoldSnap,
                &hearingHold, &leavingHold, &holdPriming, &meterTap, &deferPackA, &nanos, &pL, &pR)) {
            continue;
        }

        const int frames = b->outFrames;
        const int container = b->containerBits >= 32 || b->outputBits >= 32 ? 32 : 24;
        const int bpf = container >= 32 ? 8 : 6;
        CompareStepState st;
        st.effAL = b != nullptr ? b->outL.data() : nullptr;
        st.effAR = b != nullptr ? b->outR.data() : nullptr;
        // Keep compareBusy held across meter/chrome reads of cmp (including early reset continue).
        CompareBusyGuard compareGuard{run, false};
        dspRunProcessCompare(
            run, b, scratch, cEpoch, chromeMask, frames,
            hearingHold, leavingHold != 0, compareGuard, st, &pL, &pR);

        const int dryDue = dspRunLiftTapAndDry(
            run, b, scratch, chromeMask, holdPriming, leavingHold, meterTap);

        const float* holdSrc = nullptr;
        const uint8_t* holdPtr = nullptr;
        int wantHold = 0;
        dspRunPrepareHold(
            run, b, scratch, toneABBypass, container, dryDue,
            hearingHold, leavingHold != 0, abHoldSnap, &holdSrc, &holdPtr, &wantHold, &pL, &pR);

        const double* meterL = nullptr;
        const double* meterR = nullptr;
        const int lane = dspRunMixAndSelectLane(
            run, b, scratch, st, deferPackA, holdPtr, abHoldSnap, frames, container,
            &meterL, &meterR, &pL, &pR);

        if (!dspRunWriteEgressAndMetrics(
                run, b, scratch, st, nanos, frames, bpf, container, egressGen,
                e2eFrame, e2eOrigin, inFrames, t0, abHoldSnap, wantHold, holdSrc,
                meterL, meterR, pL, pR, toneABBypass, chromeOn, meterTap, dryDue, lane)) {
            continue;
        }
    }
    run->running.store(0, std::memory_order_release);
    return nullptr;
}

QuantapDSPRun* quantap_dsp_run_create(void) {
    auto run = std::make_unique<QuantapDSPRun>();
    run->wake.open();
    run->compareIdle.open();
    return run.release();
}

void quantap_dsp_run_destroy(QuantapDSPRun* run) {
    if (run == nullptr) return;
    quantap_dsp_run_request_stop(run);
    quantap_dsp_run_join(run);
    quantap_dsp_run_wait_readers(run);
    dspRunQuiesceKick(run);
    run->wake.close();
    run->compareIdle.close();
    auto owned = std::unique_ptr<QuantapDSPRun>(run);
}

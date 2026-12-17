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

void* runMain(void* arg) {
    auto* run = (QuantapDSPRun*)arg;
    int appliedPri = -1;
    quantap_prefer_path_worker_refresh(&appliedPri);
    QuantapWorkgroupMember wg;
    wg.refresh();
    pthread_setname_np("Quantap.DSP");
    QuantapDSPBlock* b = run->block;
    int inBytes = b ? b->blockFrames * (int)sizeof(int32_t) * 2 : 0;
    RunScratch scratch;
    if (!scratch.carve(b ? b->blockFrames : 0, b ? b->outFrames : 0)) {
        run->running.store(0, std::memory_order_release);
        return nullptr;
    }
    int32_t* const words = scratch.words;
    int32_t* const dryWords = scratch.dryWords;
    float* const tone = scratch.tone;
    float* const holdFloat = scratch.holdFloat;
    float* const dryIn = scratch.dryIn;
    float* const dryHold = scratch.dryHold;
    uint8_t* const packed = scratch.packed;
    uint8_t* const comparePacked = scratch.comparePacked;
    uint8_t* const holdPacked = scratch.holdPacked;
    while (run->running.load(std::memory_order_acquire)) {
        quantap_prefer_path_worker_refresh(&appliedPri);
        wg.refresh();
        if (run->cancel.load(std::memory_order_acquire)) break;
        dspRunAckRingsRT(run);
        bool didReset = false;
        if (run->reset.exchange(0, std::memory_order_acq_rel)) {
            didReset = true;
            dspBlockResetRT(b);
            run->compareBusy.store(1, std::memory_order_seq_cst);
            QuantapDSPBlock* cmp = run->compare.load(std::memory_order_seq_cst);
            if (cmp) dspBlockResetRT(cmp);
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
        }
        dspRunApplyHandoffsRT(run, b, didReset);
        uint64_t cEpoch = run->ceilingEpoch.load(std::memory_order_acquire);
        if (cEpoch != run->seenCeiling && b != nullptr) {
            run->seenCeiling = cEpoch;
            uint64_t bits = run->ceilingBits.load(std::memory_order_acquire);
            double db = 0;
            memcpy(&db, &bits, sizeof(db));
            quantap_dsp_block_set_ceiling(b, db);
        }
        if (b != nullptr) {
            quantap_dsp_block_set_bits(b, run->outputBits.load(std::memory_order_acquire));
            int transportBpf = run->packedBpf.load(std::memory_order_acquire);
            quantap_dsp_block_set_container(b, transportBpf >= 8 ? 32 : 24);
            quantap_dsp_block_set_solo(b, run->solo.load(std::memory_order_acquire));
            quantap_dsp_block_set_crossfeed(b, run->crossfeed.load(std::memory_order_acquire));
            quantap_dsp_block_set_loudness(b, run->loudness.load(std::memory_order_acquire));
            quantap_dsp_block_set_dither(b, run->dither.load(std::memory_order_acquire));
        }
        LockFreePCMRingBuffer* ingressRing =
            run->ingressRing.load(std::memory_order_acquire);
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
        int leadFrames = std::max(run->egressLeadFrames.load(std::memory_order_acquire), 0);
        ingressRing->setConsumerFloorFor(leadFrames, inBytes / 8, 8);
        size_t avail = ingressRing->availableBytes();
        if (avail < (size_t)inBytes + (size_t)leadFrames * 8u) {
            const uint64_t nowNs = quantap_now_ns();
            const double budgetNs = quantap_live_pipeline_block_budget_ns(b->sampleRate, b->blockFrames);
            uint64_t noted = run->ingressStarveNotedNs;
            if (quantap_dsp_loop_starve_note(nowNs, run->ingressFedNs, noted, budgetNs, &noted) != 0) {
                run->diagIngressStarve.fetch_add(1, std::memory_order_relaxed);
            }
            run->ingressStarveNotedNs = noted;
            quantap_timing_dsp_tick(&run->timing, nowNs);
            const size_t need = (size_t)inBytes + (size_t)leadFrames * 8u;
            run->asleep.store(1, std::memory_order_seq_cst);
            std::atomic_thread_fence(std::memory_order_seq_cst);
            avail = ingressRing->availableBytes();
            if (avail < need) run->wake.waitFor(20LL * 1000 * 1000);
            run->asleep.store(0, std::memory_order_release);
            continue;
        }
        // Loaded before the read: a block made from pre-bump input carries the old generation.
        const int64_t inFrames = (int64_t)(avail / 8u);
        const uint32_t egressGen = run->egressGen.load(std::memory_order_acquire);
        size_t got = ingressRing->read(words, (size_t)inBytes);
        if ((int)got < inBytes) continue;
        run->ingressFedNs = quantap_now_ns();
        run->ingressStarveNotedNs = 0;
        uint64_t e2eOrigin = 0;
        const int64_t e2eFrame = quantap_timing_e2e_take(ingressRing, got, 8, &e2eOrigin);
        uint64_t t0 = quantap_now_ns();
        QuantapDSPNanos nanos{};
        float pL = 0, pR = 0;
        const int toneABBypass = run->toneAB.load(std::memory_order_acquire);
        const uint32_t chromeMask = run->chromeMask.load(std::memory_order_acquire);
        const int chromeOn = chromeMask != 0 ? 1 : 0;
        const int abHoldSnap = run->abHold.load(std::memory_order_acquire) != 0 ? 1 : 0;
        const int holdArmedSnap = run->holdArmed.load(std::memory_order_acquire) != 0 ? 1 : 0;
        const int hearingHold = abHoldSnap != 0;
        const int leavingHold = run->lane == 2;
        const int holdPriming = (hearingHold || leavingHold || holdArmedSnap) ? 1 : 0;
        const int meterTap = quantap_dsp_run_meter_tap_wanted(
            chromeOn, holdPriming, leavingHold);
        const bool deferPackA = !hearingHold && !leavingHold &&
                                run->compare.load(std::memory_order_acquire) != nullptr;
        quantap_signpost_dsp_begin();
        quantap_dsp_block_process_words(
            b, words, deferPackA ? nullptr : packed, meterTap ? tone : nullptr, toneABBypass, &nanos, &pL, &pR);
        quantap_signpost_dsp_end();
        // Drop in-flight output if a reset arrived mid-block so pre-wipe audio is not emitted.
        if (run->reset.load(std::memory_order_acquire)) continue;
        int frames = b->outFrames;
        int container = b->containerBits >= 32 || b->outputBits >= 32 ? 32 : 24;
        int bpf = container >= 32 ? 8 : 6;
        const uint8_t* comparePtr = nullptr;
        QuantapDSPBlock* cmp = nullptr;
        int compareNeed = 0;
        int compareReady = 0;
        const double* effAL = b != nullptr ? b->outL.data() : nullptr;
        const double* effAR = b != nullptr ? b->outR.data() : nullptr;
        const double* effBL = nullptr;
        const double* effBR = nullptr;
        int padAOut = 0;
        double postGainB = 1.0;
        // Keep compareBusy held across meter/chrome reads of cmp (including early reset continue).
        struct CompareBusyGuard {
            QuantapDSPRun* run;
            bool active = false;
            ~CompareBusyGuard() {
                if (active) dspRunCompareDone(run);
            }
        } compareGuard{run, false};
        if (run->compare.load(std::memory_order_acquire) != nullptr || run->seenCompare != nullptr) {
            run->compareBusy.store(1, std::memory_order_seq_cst);
            compareGuard.active = true;
            uint32_t cmpEpoch = run->compareEpoch.load(std::memory_order_seq_cst);
            cmp = run->compare.load(std::memory_order_seq_cst);
            if (cmp != run->seenCompare || cmpEpoch != run->seenCompareEpoch) {
                run->seenCompare = cmp;
                run->seenCompareEpoch = cmpEpoch;
                run->seenCompareCeiling = 0;
                run->compareFrames = 0;
                run->egressDelayA.clear();
                run->egressDelayAFill = 0;
                run->egressDelayB.clear();
            }
            compareNeed = run->compareNeed.load(std::memory_order_acquire);
            if (cmp != nullptr) {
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
                postGainB = rawGainB > 1.0 ? 1.0 : rawGainB;
                const double gainB = postGainB;
                float cL = 0, cR = 0;
                quantap_dsp_block_process_words(
                    cmp, words, nullptr, nullptr,
                    run->compareBypass.load(std::memory_order_acquire),
                    nullptr, &cL, &cR);
                padAOut = run->comparePadA.load(std::memory_order_acquire);
                const int padBOut = run->comparePadB.load(std::memory_order_acquire);
                if (padAOut > 0 && b != nullptr) {
                    run->egressDelayA.push(b->outL.data(), b->outR.data(), frames);
                    run->egressDelayAFill = std::min(run->egressDelayAFill + frames, padAOut + frames);
                    if (run->egressDelayAFill >= padAOut) {
                        run->egressDelayA.read(scratch.aL, scratch.aR, frames, padAOut);
                        effAL = scratch.aL;
                        effAR = scratch.aR;
                    }
                }
                effBL = cmp->outL.data();
                effBR = cmp->outR.data();
                if (padBOut > 0) {
                    run->egressDelayB.push(cmp->outL.data(), cmp->outR.data(), frames);
                    run->egressDelayB.read(scratch.bL, scratch.bR, frames, padBOut);
                    effBL = scratch.bL;
                    effBR = scratch.bR;
                }
                run->compareFrames += (uint64_t)cmp->blockFrames;
                if (quantap_dsp_run_compare_chrome_due(
                        run->compareChromeOn.load(std::memory_order_acquire),
                        (chromeMask & (uint32_t)quantapDSPChromeMaskCompare) != 0 ? 1 : 0) != 0) {
                    dspRunPublishCompareChromeRT(run, cmp, effBL, effBR, gainB);
                }
                if (hearingHold || leavingHold) {
                    if (gainB == 1.0) {
                        dspBlockPackPlanar(cmp, effBL, effBR, comparePacked, &cL, &cR);
                    } else {
                        vDSP_vsmulD(effBL, 1, &gainB, scratch.mixL, 1, (vDSP_Length)frames);
                        vDSP_vsmulD(effBR, 1, &gainB, scratch.mixR, 1, (vDSP_Length)frames);
                        dspBlockPackPlanar(cmp, scratch.mixL, scratch.mixR, comparePacked, &cL, &cR);
                    }
                }
                if (quantap_dsp_lane_compare_ready(
                        1,
                        run->hearCompare.load(std::memory_order_acquire),
                        run->compareFrames,
                        compareNeed)) {
                    compareReady = 1;
                    comparePtr = comparePacked;
                    pL = cL;
                    pR = cR;
                }
            }
        }
        if (meterTap) {
            run->tapDelay.push(tone, b->blockFrames);
            run->tapDelay.read(holdFloat, b->blockFrames, run->holdDelay.load(std::memory_order_acquire));
        }
        const int dryDue = quantap_dsp_run_dry_lift_due(
            holdPriming, leavingHold, (chromeMask & (uint32_t)quantapDSPChromeMaskDry) != 0 ? 1 : 0);
        if (dryDue != 0) {
            const int dryDelayCfg = run->dryHoldDelay.load(std::memory_order_acquire);
            const int delay = dryDelayCfg > 0 ? dryDelayCfg : run->holdDelay.load(std::memory_order_acquire);
            liftDryRT(words, dryIn, b->blockFrames);
            run->dryDelay.push(dryIn, b->blockFrames);
            run->dryDelay.read(dryHold, b->blockFrames, delay);
            run->dryWordsDelay.push(words, b->blockFrames);
            run->dryWordsDelay.read(dryWords, b->blockFrames, delay);
        }
        const uint8_t* holdPtr = nullptr;
        run->holdMeterBlock += 1;
        int compareActive = run->hearCompare.load(std::memory_order_acquire) != 0;
        int wantHold = 0;
        if (hearingHold || leavingHold) {
            wantHold = quantap_may_pack_diagnostic_hold(
                hearingHold, leavingHold, compareActive, 0, run->holdMeterBlock);
        }
        const double rawGainB = run->compareGainB.load(std::memory_order_acquire);
        const double holdGainB = rawGainB;
        const bool wantDryTone = (run->holdDry.load(std::memory_order_acquire) != 0) || !toneShapesRT(b, toneABBypass);
        const bool loudnessActive = quantap_loudness_wanted(&b->loudness) != 0;
        const int cmpXf = run->compareCrossfeed.load(std::memory_order_acquire);
        const bool xfeedActive = cmpXf >= 0
                                     ? (quantap_crossfeed_code_preset(cmpXf) != 0)
                                     : (quantap_crossfeed_code_preset(b->xfeed.requested.load(std::memory_order_acquire)) != 0 ||
                                        quantap_crossfeed_is_active(&b->xfeed) != 0);
        const bool canUseDryWords = (dryDue != 0) && wantDryTone && !loudnessActive && !xfeedActive;
        const bool useHoldDry = canUseDryWords && (holdGainB == 1.0);
        const float* const holdSrc = canUseDryWords ? dryHold : holdFloat;
        if (wantHold) {
            float hL = 0, hR = 0;
            const int holdBits = container >= 32 ? 32 : 24;
            if (useHoldDry) {
                quantap_dsp_pack_hold_words(dryWords, b->blockFrames, b->multiplier, holdBits, holdPacked, &hL, &hR);
            } else if (canUseDryWords) {
                double effHoldGain = holdGainB;
                if (effHoldGain > 1.0) {
                    int32_t maxSample = 0;
                    for (int i = 0; i < b->blockFrames * 2; ++i) {
                        const int32_t v = dryWords[i];
                        const int32_t mag = v == INT32_MIN ? INT32_MAX : (v < 0 ? -v : v);
                        if (mag > maxSample) maxSample = mag;
                    }
                    const double peakNorm = static_cast<double>(maxSample) / static_cast<double>(INT32_MAX);
                    if (peakNorm * effHoldGain > 1.0) {
                        effHoldGain = 1.0 / peakNorm;
                    }
                }
                for (int i = 0; i < b->blockFrames * 2; ++i) {
                    const double scaled = std::clamp(
                        static_cast<double>(dryWords[i]) * effHoldGain,
                        static_cast<double>(INT32_MIN),
                        static_cast<double>(INT32_MAX));
                    dryWords[i] = static_cast<int32_t>(std::llrint(scaled));
                    dryHold[i] = static_cast<float>(static_cast<double>(dryHold[i]) * effHoldGain);
                }
                quantap_dsp_pack_hold_words(dryWords, b->blockFrames, b->multiplier, holdBits, holdPacked, &hL, &hR);
            } else {
                if (holdGainB != 1.0) {
                    double effHoldGain = holdGainB;
                    if (effHoldGain > 1.0) {
                        float maxFloat = 0.f;
                        for (int i = 0; i < b->blockFrames * 2; ++i) {
                            const float a = std::fabs(holdFloat[i]);
                            if (a > maxFloat) maxFloat = a;
                        }
                        if (static_cast<double>(maxFloat) * effHoldGain > 1.0) {
                            effHoldGain = 1.0 / static_cast<double>(maxFloat);
                        }
                    }
                    const float g = static_cast<float>(effHoldGain);
                    for (int i = 0; i < b->blockFrames * 2; ++i) {
                        holdFloat[i] *= g;
                    }
                }
                quantap_dsp_pack_hold(holdSrc, b->blockFrames, b->multiplier, holdBits, holdPacked, &hL, &hR);
            }
            holdPtr = holdPacked;
            if (abHoldSnap != 0) {
                pL = hL;
                pR = hR;
            }
        }
        int want = quantap_dsp_lane_want(
            abHoldSnap,
            comparePtr != nullptr ? 1 : 0);
        int fadeFrames = quantap_dsp_lane_fade_frames(b->sampleRate * b->multiplier, frames);
        int lane = quantapDSPLaneLive;
        const double* meterL = effAL != nullptr ? effAL : b->outL.data();
        const double* meterR = effAR != nullptr ? effAR : b->outR.data();
        if (cmp != nullptr && effAL != nullptr && effAR != nullptr && effBL != nullptr && effBR != nullptr &&
            want != quantapDSPLaneHold && run->lane != quantapDSPLaneHold) {
            const double gainB = postGainB;
            const int from = run->lane;
            const int primed = run->lanePrimed;
            run->lane = want;
            run->lanePrimed = 1;
            lane = want;
            if (!primed || from == want || fadeFrames <= 0) {
                if (want == quantapDSPLaneCompare) {
                    if (gainB == 1.0) {
                        dspBlockPackPlanar(cmp, effBL, effBR, packed, &pL, &pR);
                        meterL = effBL;
                        meterR = effBR;
                    } else {
                        vDSP_vsmulD(effBL, 1, &gainB, scratch.mixL, 1, (vDSP_Length)frames);
                        vDSP_vsmulD(effBR, 1, &gainB, scratch.mixR, 1, (vDSP_Length)frames);
                        dspBlockPackPlanar(cmp, scratch.mixL, scratch.mixR, packed, &pL, &pR);
                        meterL = scratch.mixL;
                        meterR = scratch.mixR;
                    }
                } else {
                    if (deferPackA || padAOut > 0) {
                        dspBlockPackPlanar(b, effAL, effAR, packed, &pL, &pR);
                    }
                    meterL = effAL;
                    meterR = effAR;
                }
            } else {
                const int nFade = std::min(fadeFrames, frames);
                constexpr int kFadeChunk = 64;
                double weights[kFadeChunk];
                const double* bSrcL = effBL;
                const double* bSrcR = effBR;
                if (gainB != 1.0) {
                    vDSP_vsmulD(effBL, 1, &gainB, scratch.bL, 1, (vDSP_Length)frames);
                    vDSP_vsmulD(effBR, 1, &gainB, scratch.bR, 1, (vDSP_Length)frames);
                    bSrcL = scratch.bL;
                    bSrcR = scratch.bR;
                }
                const double* outL = want == quantapDSPLaneCompare ? effAL : bSrcL;
                const double* outR = want == quantapDSPLaneCompare ? effAR : bSrcR;
                const double* inL = want == quantapDSPLaneCompare ? bSrcL : effAL;
                const double* inR = want == quantapDSPLaneCompare ? bSrcR : effAR;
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
                QuantapDSPBlock* fadeOwner = want == quantapDSPLaneCompare ? cmp : b;
                dspBlockPackPlanar(fadeOwner, scratch.mixL, scratch.mixR, packed, &pL, &pR);
                meterL = scratch.mixL;
                meterR = scratch.mixR;
            }
            (void)compareReady;
        } else {
            if (deferPackA && effAL != nullptr && effAR != nullptr) {
                dspBlockPackPlanar(b, effAL, effAR, packed, &pL, &pR);
            }
            lane = applyDSPLane(
                &run->lane, &run->lanePrimed, run->laneDither, want,
                packed, comparePtr, holdPtr, frames, fadeFrames, container, nullptr);
            if (lane == quantapDSPLaneCompare && effBL != nullptr && effBR != nullptr) {
                meterL = effBL;
                meterR = effBR;
            }
        }
        int nbytes = frames * bpf;
        LockFreePCMRingBuffer* egressRing =
            run->egressRing.load(std::memory_order_acquire);
        const int packedBpf = run->packedBpf.load(std::memory_order_acquire);
        const int packedCeiling = run->packedCeiling.load(std::memory_order_acquire);
        if (quantap_dsp_run_egress_silent_until_hold(
                run->tapFrames.load(std::memory_order_relaxed),
                run->holdDelay.load(std::memory_order_acquire)) != 0) {
            memset(packed, 0, (size_t)nbytes);
        }
        const uint64_t e2eAt = egressRing != nullptr ? egressRing->totalWritten() : 0;
        int written = dspRunRingWrite(
            run,
            egressRing,
            packed,
            nbytes,
            packedBpf,
            packedCeiling,
            egressGen);
        if (written > 0) {
            quantap_source_to_sink_http_feed_from_ring(
                egressRing, packed, written, packedBpf, packedCeiling);
        }
        // Retract `written` bytes if a reset arrived after the pre-write check and raced the session's ring flush.
        if (run->reset.load(std::memory_order_acquire)) {
            if (written > 0 && egressRing != nullptr) {
                egressRing->discardNewest((size_t)written);
                quantap_source_to_sink_http_feed_discard_newest(egressRing, written);
                run->diagResetDiscard.fetch_add(1, std::memory_order_relaxed);
            }
            continue;
        }
        if (written > 0 && e2eFrame >= 0 && b->blockFrames > 0) {
            quantap_timing_e2e_forward(egressRing, e2eAt, written, e2eFrame, (double)frames / (double)b->blockFrames, bpf, e2eOrigin);
        }
        if (written > 0) {
            run->diagBlocks.fetch_add(1, std::memory_order_relaxed);
            run->diagEgressBytes.fetch_add((uint64_t)written, std::memory_order_relaxed);
        }
        const int holdHeard = abHoldSnap != 0 && wantHold != 0;
        if (holdHeard) {
            quantap_dsp_run_enqueue_meter_windows_interleaved(
                run, holdSrc, b->blockFrames, b->sampleRate);
        } else {
            const QuantapDSPBlock* meterBlock = (lane == quantapDSPLaneCompare && cmp != nullptr) ? cmp : b;
            const int mult = meterBlock->multiplier > 0 ? meterBlock->multiplier : 1;
            const int n = std::min(frames, (int)std::min(meterBlock->outL.size(), meterBlock->outR.size()));
            quantap_dsp_run_enqueue_meter_windows(
                run, meterL, meterR, n, meterBlock->sampleRate * mult);
        }
        notePeak(run->peakL, pL);
        notePeak(run->peakR, pR);
        run->peakNoted.store(1, std::memory_order_release);
        run->tapFrames.fetch_add((uint64_t)b->blockFrames, std::memory_order_relaxed);
        const uint64_t totalNs = quantap_now_ns() - t0;
        dspRunNoteTimingRT(run, b, &nanos, totalNs, inFrames);
        dspRunPublishBlockChromeRT(
            run, b, effAL, effAR, nanos, pL, pR, tone, holdFloat, dryDue ? dryHold : nullptr, packed,
            frames, container, toneShapesRT(b, toneABBypass), chromeOn, meterTap, lane, cmp, compareNeed, totalNs);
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

int quantap_dsp_run_take_chrome(
    QuantapDSPRun* run, QuantapDSPChrome* chrome,
    double* outL, double* outR, int outCap,
    float* tone, int toneCap, float* hold, int holdCap,
    float* dry, int dryCap,
    uint8_t* packed, int packedCap) {
    if (run == nullptr || chrome == nullptr) return 0;
    const uint32_t r = run->chromeRead.load(std::memory_order_relaxed);
    const uint32_t w = run->chromeWrite.load(std::memory_order_acquire);
    if (r == w) return 0;
    ChromeSlot& s = run->slots[r % (uint32_t)QuantapDSPRun::kChromeSlots];
    int n = s.view.outFrames;
    int toneN = s.view.toneFrames * 2;
    int holdN = s.view.holdFrames * 2;
    int dryN = s.view.dryFrames * 2;
    int bytes = n * (s.view.outputBits >= 32 ? 8 : 6);
    if ((outL == nullptr && n > 0) || n > outCap || toneN > toneCap || holdN > holdCap || (dry != nullptr && dryN > dryCap) || bytes > packedCap) {
        run->chromeRead.store(r + 1, std::memory_order_release);
        return 0;
    }
    if (n > 0 && outL && outR) {
        std::memcpy(outL, s.outL.data(), (size_t)n * sizeof(double));
        std::memcpy(outR, s.outR.data(), (size_t)n * sizeof(double));
    }
    if (toneN > 0 && tone) std::memcpy(tone, s.tone.data(), (size_t)toneN * sizeof(float));
    if (holdN > 0 && hold) std::memcpy(hold, s.hold.data(), (size_t)holdN * sizeof(float));
    if (dryN > 0 && dry) std::memcpy(dry, s.dry.data(), (size_t)dryN * sizeof(float));
    if (bytes > 0 && packed) std::memcpy(packed, s.packed.data(), (size_t)bytes);
    *chrome = s.view;
    chrome->outL = outL;
    chrome->outR = outR;
    chrome->tone = tone;
    chrome->hold = hold;
    chrome->dry = dry;
    if (dry == nullptr) chrome->dryFrames = 0;
    chrome->packed = packed;
    run->chromeRead.store(r + 1, std::memory_order_release);
    return 1;
}

int quantap_dsp_run_peek_chrome(QuantapDSPRun* run, QuantapDSPChrome* chrome) {
    if (run == nullptr || chrome == nullptr) return 0;
    return dspChromeSlotPeek(run->chromeRead, run->chromeWrite, run->slots, chrome);
}

void quantap_dsp_run_pop_chrome(QuantapDSPRun* run) {
    if (run != nullptr) dspChromeSlotPop(run->chromeRead, run->chromeWrite);
}

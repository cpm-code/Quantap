#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "AudioTimingAcc.hpp"
#include "DSPLoopPressureBridge.h"
#include "LivePipelineBridge.h"
#include "SourceToSinkHTTPFeed.hpp"
#include "QuantapPCMWord.hpp"

#include <algorithm>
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

/// Pre-PEQ TAP as float: 1-pass NEON lift matching tone-buffer scale and rounding when PEQ is flat.
static void liftDryRT(const int32_t* words, float* out, int frames) QUANTAP_RT {
    const int n = frames * 2;
    const float inv = quantap::pcm::kInt32UnitF;
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        vst1q_f32(out + i, vmulq_n_f32(vcvtq_f32_s32(vld1q_s32(words + i)), inv));
    }
    for (; i < n; ++i) {
        out[i] = static_cast<float>(words[i]) * inv;
    }
}

namespace {

bool dspRunHandleReset(QuantapDSPRun* run, QuantapDSPBlock* b) QUANTAP_RT {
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
    run->lastCompareFrames.store(0, std::memory_order_release);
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

void dspRunSyncBlockParams(QuantapDSPRun* run, QuantapDSPBlock* b, uint64_t cEpoch) QUANTAP_RT {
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
    quantap_dsp_block_set_binaural(b, run->binaural.load(std::memory_order_acquire));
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
    uint64_t blockStartByte,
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
    b->ingressStartByte = blockStartByte;
    b->hasIngressStartByte = true;
    quantap_dsp_block_process_words(
        b, scratch.words, deferPackA ? nullptr : scratch.packed,
        meterTap ? scratch.tone : nullptr, toneABBypass, outNanos, pL, pR);
    b->hasIngressStartByte = false;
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
            run->wake.waitFor(20LL * 1000 * 1000);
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
        const uint64_t blockStartByte = ingressRing->lastReadAt();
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
                run, b, scratch, blockStartByte, &toneABBypass, &chromeMask, &chromeOn, &abHoldSnap,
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
            run, b, scratch, blockStartByte, cEpoch, chromeMask, frames,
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

#include "QuantapTestHooks.h"
#include "DSPBlockXInternal.h"
#include "DSPBlockInternal.hpp"
#include "QuantapDbLin.hpp"
#include "DSPBlockLane.hpp"
#include "MeterSyntheticBridge.h"
#include "QuantapStereoMix.hpp"
#include <cstdio>
#include <thread>
#include "QuantapPCMWord.hpp"
#include "QuiescedGlobal.hpp"

namespace {

std::atomic<void*> gKickRing{nullptr};
quantap::support::QuiescedGlobal<QuantapDSPRun> gKickRun;

} // namespace

void dspRunQuiesceKick(QuantapDSPRun* run) {
    if (run == nullptr) return;
    if (gKickRun.unpublishAndWait(run)) {
        gKickRing.store(nullptr, std::memory_order_seq_cst);
    }
}

int quantap_dsp_run_meter_tap_wanted(int chromeWanted, int hearingHold, int leavingHold) {
    return (hearingHold != 0 || leavingHold != 0 || chromeWanted != 0) ? 1 : 0;
}

int quantap_dsp_run_compare_chrome_due(int compareOn, int chromeWanted) {
    return compareOn != 0 && chromeWanted != 0 ? 1 : 0;
}

int quantap_dsp_run_dry_lift_due(int hearingHold, int leavingHold, int chromeOn) {
    return (hearingHold != 0 || leavingHold != 0 || chromeOn != 0) ? 1 : 0;
}

int quantap_dsp_run_egress_silent_until_hold(uint64_t tapFrames, int holdDelay) {
    return (holdDelay > 0 && tapFrames < static_cast<uint64_t>(holdDelay)) ? 1 : 0;
}

#include "GridHuntListen.h"

int dspRunRingWrite(
    QuantapDSPRun* run,
    LockFreePCMRingBuffer* ring,
    const void* bytes,
    int length,
    int bpf,
    int ceiling,
    uint32_t gen) {
    if (quantap_audio_hunt_egress_gated()) {
        if (run != nullptr) {
            run->diagEgressGated.fetch_add(1, std::memory_order_relaxed);
        }
        return 0;
    }
    if (ring == nullptr || length <= 0) return 0;
    // gen 0 = a run nobody stamped: untagged, like before generations.
    bool refused = false;
    const int wrote = (int)ring->writeDropOldestGen(bytes, (size_t)length, bpf, ceiling, gen, gen != 0, nullptr, &refused);
    if (run != nullptr && wrote <= 0 && !refused) {
        run->diagEgressMiss.fetch_add(1, std::memory_order_relaxed);
    }
    return wrote;
}

int quantap_may_pack_diagnostic_hold(
    int hearingHold, int leavingHold, int compareActive, int tapInOverflowing, uint64_t block) {
    if (leavingHold) return 1;
    if (compareActive) return 0;
    if (hearingHold) return 1;
    if (tapInOverflowing) return 0;
    return (block % 8) == 0 ? 1 : 0;
}

void quantap_dsp_run_kick_ingress(void* ring) {
    if (ring == nullptr || gKickRing.load(std::memory_order_acquire) != ring) return;
    gKickRun.withBorrowed([ring](QuantapDSPRun* run) {
        if (gKickRing.load(std::memory_order_seq_cst) == ring &&
            run->asleep.load(std::memory_order_seq_cst) != 0) {
            run->wake.signal();
        }
    });
}

void quantap_dsp_run_start(QuantapDSPRun* run, QuantapDSPBlock* block, void* ingressRing, void* egressRing) {
    if (run == nullptr || run->started) return;
    run->block = block;
    run->ingressRing.store((LockFreePCMRingBuffer*)ingressRing, std::memory_order_release);
    run->egressRing.store((LockFreePCMRingBuffer*)egressRing, std::memory_order_release);
    int blockFrames = block ? block->blockFrames : 4096;
    int outFrames = block ? std::max(block->outFrames, 1) : 65536;
    run->tapDelay.reset(run->holdDelay.load(std::memory_order_relaxed), blockFrames);
    run->dryDelay.reset(run->holdDelay.load(std::memory_order_relaxed), blockFrames);
    run->dryWordsDelay.reset(run->holdDelay.load(std::memory_order_relaxed), blockFrames);
    run->egressDelayA.reset(run->comparePadA.load(std::memory_order_relaxed), outFrames);
    run->egressDelayB.reset(run->comparePadB.load(std::memory_order_relaxed), outFrames);
    int toneFrames = block ? std::max(block->blockFrames, 1) : 4096;
    for (int i = 0; i < QuantapDSPRun::kChromeSlots; i++) {
        ChromeSlot& s = run->slots[i];
        s.outL.assign((size_t)outFrames, 0);
        s.outR.assign((size_t)outFrames, 0);
        s.tone.assign((size_t)toneFrames * 2, 0);
        s.hold.assign((size_t)toneFrames * 2, 0);
        s.dry.assign((size_t)toneFrames * 2, 0);
        s.packed.assign((size_t)outFrames * 8, 0);
        prefaultBytes(s.outL.data(), s.outL.size() * sizeof(double));
        prefaultBytes(s.outR.data(), s.outR.size() * sizeof(double));
        prefaultBytes(s.tone.data(), s.tone.size() * sizeof(float));
        prefaultBytes(s.hold.data(), s.hold.size() * sizeof(float));
        prefaultBytes(s.dry.data(), s.dry.size() * sizeof(float));
        prefaultBytes(s.packed.data(), s.packed.size());

        ChromeSlot& cs = run->compareSlots[i];
        cs.outL.assign((size_t)outFrames, 0.0);
        cs.outR.assign((size_t)outFrames, 0.0);
        prefaultBytes(cs.outL.data(), cs.outL.size() * sizeof(double));
        prefaultBytes(cs.outR.data(), cs.outR.size() * sizeof(double));
    }
    run->timing.reset();
    quantap_timing_bind(kTThDSP, &run->timing);
    run->running.store(1, std::memory_order_release);
    run->cancel.store(0, std::memory_order_release);
    run->started = 1;
    gKickRun.publish(run);
    gKickRing.store(ingressRing, std::memory_order_release);
    dspRunAttachTones(run);
    if (pthread_create(&run->thread, nullptr, runMain, run) != 0) {
        dspRunQuiesceKick(run);
        quantap_timing_unbind(kTThDSP, &run->timing);
        dspRunDetachTones(run);
        run->started = 0;
        run->running.store(0, std::memory_order_release);
    }
}

void quantap_dsp_run_request_stop(QuantapDSPRun* run) {
    if (run == nullptr) return;
    if (gKickRun.unpublish(run)) {
        gKickRing.store(nullptr, std::memory_order_seq_cst);
    }
    run->asleep.store(0, std::memory_order_release);
    run->cancel.store(1, std::memory_order_release);
    run->wake.signal();
}

void quantap_dsp_run_join(QuantapDSPRun* run) {
    if (run == nullptr || !run->started) return;
    pthread_join(run->thread, nullptr);
    run->started = 0;
    quantap_timing_unbind(kTThDSP, &run->timing);
    dspRunDetachTones(run);
}

void quantap_dsp_run_set_ingest(QuantapDSPRun* run, int on) {
    if (run == nullptr) return;
    run->ingest.store(on ? 1 : 0, std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_solo(QuantapDSPRun* run, int solo) {
    if (run != nullptr) run->solo.store(solo ? 1 : 0, std::memory_order_release);
}
void quantap_dsp_run_set_crossfeed(QuantapDSPRun* run, int code) {
    if (run != nullptr) run->crossfeed.store(quantap_crossfeed_code_clamp(code), std::memory_order_release);
}
void quantap_dsp_run_set_binaural(QuantapDSPRun* run, int code) {
    if (run != nullptr) run->binaural.store(quantap_binaural_code_clamp(code), std::memory_order_release);
}
void quantap_dsp_run_set_loudness(QuantapDSPRun* run, uint64_t code) {
    if (run == nullptr) return;
    run->loudness.store(quantapLoudnessCodeClampPacked(code), std::memory_order_release);
}
void quantap_dsp_run_set_dither(QuantapDSPRun* run, int mode) {
    if (run != nullptr) run->dither.store(mode, std::memory_order_release);
}
void quantap_dsp_run_set_bits(QuantapDSPRun* run, int outputBits) {
    if (run != nullptr) run->outputBits.store(outputBits, std::memory_order_release);
}
void quantap_dsp_run_set_ceiling(QuantapDSPRun* run, double db) {
    if (run == nullptr) return;
    uint64_t bits = 0;
    memcpy(&bits, &db, sizeof(bits));
    run->ceilingBits.store(bits, std::memory_order_release);
    run->ceilingEpoch.fetch_add(1, std::memory_order_acq_rel);
}
void quantap_dsp_run_set_transport(QuantapDSPRun* run, int packedBytesPerFrame, int ceilingBytes) {
    if (run == nullptr) return;
    run->packedBpf.store(std::max(packedBytesPerFrame, 1), std::memory_order_release);
    run->packedCeiling.store(std::max(ceilingBytes, 0), std::memory_order_release);
}
void quantap_dsp_run_set_egress_lead(QuantapDSPRun* run, int frames) {
    if (run == nullptr) return;
    run->egressLeadFrames.store(std::max(frames, 0), std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_egress_gen(QuantapDSPRun* run, uint32_t gen) {
    if (run == nullptr) return;
    run->egressGen.store(gen, std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_chrome_wanted(QuantapDSPRun* run, int wanted) {
    if (run != nullptr) {
        run->chromeMask.store(wanted != 0 ? (uint32_t)quantapDSPChromeMaskAll : 0u, std::memory_order_release);
    }
}
void quantap_dsp_run_set_chrome_mask(QuantapDSPRun* run, uint32_t mask) {
    if (run != nullptr) run->chromeMask.store(mask, std::memory_order_release);
}

void quantap_dsp_run_request_reset(QuantapDSPRun* run) {
    if (run == nullptr) return;
    run->diagResetRequests.fetch_add(1, std::memory_order_relaxed);
    run->peakL.store(0, std::memory_order_relaxed);
    run->peakR.store(0, std::memory_order_relaxed);
    run->peakHeldL.store(0, std::memory_order_relaxed);
    run->peakHeldR.store(0, std::memory_order_relaxed);
    run->peakNoted.store(0, std::memory_order_relaxed);
    dspRunClearMeterWindows(run);
    run->reset.store(1, std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_ab(QuantapDSPRun* run, int hold, int hearCompare) {
    if (run == nullptr) return;
    run->abHold.store(hold ? 1 : 0, std::memory_order_release);
    run->hearCompare.store(hearCompare ? 1 : 0, std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_hold_dry(QuantapDSPRun* run, int dry) {
    if (run != nullptr) run->holdDry.store(dry ? 1 : 0, std::memory_order_release);
}
#if QUANTAP_TEST_HOOKS
void quantap_dsp_run_test_bind_ingress_kick(void* run, void* ring) {
    gKickRun.publish(static_cast<QuantapDSPRun*>(run));
    gKickRing.store(ring, std::memory_order_release);
}
void quantap_dsp_run_test_set_asleep(void* run, int asleep) {
    if (run != nullptr) static_cast<QuantapDSPRun*>(run)->asleep.store(asleep != 0 ? 1 : 0, std::memory_order_release);
}
int quantap_dsp_run_test_asleep(const void* run) {
    if (run == nullptr) return 0;
    return static_cast<const QuantapDSPRun*>(run)->asleep.load(std::memory_order_acquire) != 0 ? 1 : 0;
}
int quantap_dsp_run_test_wait_kick(void* run, long long ns) {
    if (run == nullptr) return 0;
    return static_cast<QuantapDSPRun*>(run)->wake.waitFor(ns) ? 1 : 0;
}
void quantap_word_delay_probe(const int32_t* in, int32_t* out, int blocks, int blockFrames, int delayFrames) {
    if (in == nullptr || out == nullptr || blocks <= 0 || blockFrames <= 0) return;
    WordDelay d;
    d.reset(delayFrames, blockFrames);
    for (int i = 0; i < blocks; i++) {
        size_t at = (size_t)i * (size_t)blockFrames * 2;
        d.push(in + at, blockFrames);
        d.read(out + at, blockFrames, delayFrames);
    }
}
void quantap_float_delay_probe(const float* in, float* out, int blocks, int blockFrames, int delayFrames) {
    if (in == nullptr || out == nullptr || blocks <= 0 || blockFrames <= 0) return;
    FloatDelay d;
    d.reset(delayFrames, blockFrames);
    for (int i = 0; i < blocks; i++) {
        size_t at = (size_t)i * (size_t)blockFrames * 2;
        d.push(in + at, blockFrames);
        d.read(out + at, blockFrames, delayFrames);
    }
}
void quantap_planar_double_delay_probe(
    const double* inL, const double* inR, double* outL, double* outR, int blocks, int blockFrames, int delayFrames) {
    if (inL == nullptr || inR == nullptr || outL == nullptr || outR == nullptr || blocks <= 0 || blockFrames <= 0) return;
    PlanarDoubleDelay d;
    d.reset(delayFrames, blockFrames);
    for (int i = 0; i < blocks; i++) {
        size_t at = (size_t)i * (size_t)blockFrames;
        d.push(inL + at, inR + at, blockFrames);
        d.read(outL + at, outR + at, blockFrames, delayFrames);
    }
}
#endif // QUANTAP_TEST_HOOKS
void quantap_dsp_run_take_peaks(QuantapDSPRun* run, float* peakL, float* peakR) {
    float l = 0, r = 0;
    if (run != nullptr) {
        float windowL = 0.0f;
        float windowR = 0.0f;
        if (dspRunMeterPop(run, &windowL, &windowR) != 0) {
            run->meterHoldL.store(windowL, std::memory_order_relaxed);
            run->meterHoldR.store(windowR, std::memory_order_relaxed);
            l = windowL;
            r = windowR;
        } else if (run->meterWindowsLive.load(std::memory_order_acquire) != 0) {
            l = run->meterHoldL.load(std::memory_order_relaxed);
            r = run->meterHoldR.load(std::memory_order_relaxed);
        } else {
            const int noted = run->peakNoted.exchange(0, std::memory_order_acq_rel);
            l = run->peakL.exchange(0, std::memory_order_acq_rel);
            r = run->peakR.exchange(0, std::memory_order_acq_rel);
            if (noted) {
                run->peakHeldL.store(l, std::memory_order_relaxed);
                run->peakHeldR.store(r, std::memory_order_relaxed);
            } else {
                l = run->peakHeldL.load(std::memory_order_relaxed);
                r = run->peakHeldR.load(std::memory_order_relaxed);
            }
        }
    }
    if (peakL != nullptr) *peakL = l;
    if (peakR != nullptr) *peakR = r;
}

void quantap_dsp_run_pipeline_diag(const QuantapDSPRun* run, QuantapDSPRunPipelineDiag* out) {
    QuantapDSPRunPipelineDiag z{};
    if (out == nullptr) {
        return;
    }
    *out = z;
    if (run == nullptr) {
        return;
    }
    out->blocks = run->diagBlocks.load(std::memory_order_relaxed);
    out->egressBytes = run->diagEgressBytes.load(std::memory_order_relaxed);
    out->egressGated = run->diagEgressGated.load(std::memory_order_relaxed);
    out->egressMiss = run->diagEgressMiss.load(std::memory_order_relaxed);
    out->ingressStarve = run->diagIngressStarve.load(std::memory_order_relaxed);
    out->resetDiscard = run->diagResetDiscard.load(std::memory_order_relaxed);
    out->ingestOff = run->diagIngestOff.load(std::memory_order_relaxed);
    out->resetRequests = run->diagResetRequests.load(std::memory_order_relaxed);
    out->ingestOffWipes = run->diagIngestOffWipes.load(std::memory_order_relaxed);
    out->tapFrames = run->tapFrames.load(std::memory_order_relaxed);
    out->ingestOn = run->ingest.load(std::memory_order_relaxed);
    out->packedBpf = run->packedBpf.load(std::memory_order_relaxed);
    out->egressLeadFrames = run->egressLeadFrames.load(std::memory_order_relaxed);
}

void dspRunNoteDisplay(QuantapDSPRun* run, const QuantapDSPChrome& src) QUANTAP_RT {
    if (run == nullptr) {
        return;
    }
    run->lastTonePeak.store(src.tonePeak, std::memory_order_relaxed);
    run->lastDeltaPeak.store(src.deltaPeak, std::memory_order_relaxed);
    run->lastLimitGain.store(src.limitGain, std::memory_order_relaxed);
    run->lastOutGainL.store(src.outGainL, std::memory_order_relaxed);
    run->lastOutGainR.store(src.outGainR, std::memory_order_relaxed);
    run->lastOutGainActive.store(src.outGainActive, std::memory_order_relaxed);
    run->lastLimitTruePeakIn.store(src.limitTruePeakIn, std::memory_order_relaxed);
    run->lastLimitOversampling.store(src.limitOversampling, std::memory_order_relaxed);
    run->lastLimitDetectionRate.store(src.limitDetectionRate, std::memory_order_relaxed);
    run->lastLoudnessActive.store(src.loudnessActive, std::memory_order_relaxed);
    run->lastPEQDelaySamples.store(src.peqDelaySamples, std::memory_order_relaxed);
    run->lastLimitDelaySamples.store(src.limitDelaySamples, std::memory_order_relaxed);
    run->lastTapRate.store(src.tapRate, std::memory_order_relaxed);
    run->lastPipeRate.store(src.pipeRate, std::memory_order_relaxed);
    run->lastWidenNs.store(src.widenNs, std::memory_order_relaxed);
    run->lastPEQNs.store(src.peqNs, std::memory_order_relaxed);
    run->lastXfeedNs.store(src.xfeedNs, std::memory_order_relaxed);
    run->lastRenderNs.store(src.renderNs, std::memory_order_relaxed);
    run->lastLimitNs.store(src.limitNs, std::memory_order_relaxed);
    run->lastPackNs.store(src.packNs, std::memory_order_relaxed);
    run->lastTotalNs.store(src.totalNs, std::memory_order_relaxed);
    run->lastCompareFrames.store(src.compareFrames, std::memory_order_relaxed);
    run->lastLaneHold.store(src.laneHold, std::memory_order_relaxed);
    run->lastLaneCompare.store(src.laneCompare, std::memory_order_relaxed);
    run->lastCompareReady.store(src.compareReady, std::memory_order_relaxed);
    run->lastOutputBits.store(src.outputBits, std::memory_order_relaxed);
    int blockFrames = 0;
    if (run->block != nullptr) {
        blockFrames = run->block->blockFrames;
    }
    run->lastBlockFrames.store(blockFrames, std::memory_order_relaxed);
}

void quantap_dsp_run_copy_display(const QuantapDSPRun* run, QuantapDSPChrome* chrome) {
    if (chrome == nullptr) {
        return;
    }
    *chrome = {};
    if (run == nullptr) {
        return;
    }
    chrome->tonePeak = run->lastTonePeak.load(std::memory_order_relaxed);
    chrome->deltaPeak = run->lastDeltaPeak.load(std::memory_order_relaxed);
    chrome->limitGain = run->lastLimitGain.load(std::memory_order_relaxed);
    chrome->outGainL = run->lastOutGainL.load(std::memory_order_relaxed);
    chrome->outGainR = run->lastOutGainR.load(std::memory_order_relaxed);
    chrome->outGainActive = run->lastOutGainActive.load(std::memory_order_relaxed);
    chrome->limitTruePeakIn = run->lastLimitTruePeakIn.load(std::memory_order_relaxed);
    chrome->limitOversampling = run->lastLimitOversampling.load(std::memory_order_relaxed);
    chrome->limitDetectionRate = run->lastLimitDetectionRate.load(std::memory_order_relaxed);
    chrome->loudnessActive = run->lastLoudnessActive.load(std::memory_order_relaxed);
    chrome->peqDelaySamples = run->lastPEQDelaySamples.load(std::memory_order_relaxed);
    chrome->limitDelaySamples = run->lastLimitDelaySamples.load(std::memory_order_relaxed);
    chrome->tapRate = run->lastTapRate.load(std::memory_order_relaxed);
    chrome->pipeRate = run->lastPipeRate.load(std::memory_order_relaxed);
    chrome->widenNs = run->lastWidenNs.load(std::memory_order_relaxed);
    chrome->peqNs = run->lastPEQNs.load(std::memory_order_relaxed);
    chrome->xfeedNs = run->lastXfeedNs.load(std::memory_order_relaxed);
    chrome->renderNs = run->lastRenderNs.load(std::memory_order_relaxed);
    chrome->limitNs = run->lastLimitNs.load(std::memory_order_relaxed);
    chrome->packNs = run->lastPackNs.load(std::memory_order_relaxed);
    chrome->totalNs = run->lastTotalNs.load(std::memory_order_relaxed);
    chrome->compareFrames = run->lastCompareFrames.load(std::memory_order_relaxed);
    chrome->laneHold = run->lastLaneHold.load(std::memory_order_relaxed);
    chrome->laneCompare = run->lastLaneCompare.load(std::memory_order_relaxed);
    chrome->compareReady = run->lastCompareReady.load(std::memory_order_relaxed);
    chrome->outputBits = run->lastOutputBits.load(std::memory_order_relaxed);
    chrome->outFrames = run->lastBlockFrames.load(std::memory_order_relaxed);
    chrome->tapFrames = run->tapFrames.load(std::memory_order_relaxed);
    chrome->peakL = run->peakL.load(std::memory_order_relaxed);
    chrome->peakR = run->peakR.load(std::memory_order_relaxed);
}

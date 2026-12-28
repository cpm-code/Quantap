#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkChrome.hpp"
#include "SourceToSinkSettingsLog.hpp"
#include "SourceToSink.h"
#include "AudioDeadlinePolicy.h"
#include "Control.h"
#include "DSPBlock.h"
#include "PlayPathFacts.h"
#include "PolicyTables.h"
#include "SessionExecutionPlayPath.h"
#include "QuantapFieldTrace.h"
#include "QuantapRTLog.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "TapSlidingGrid.h"
#include "TrackRateNotify.h"
#include "PCMRingBridge.h"
#include "DACDeadline.h"

#include <cmath>
#include <utility>
#include <time.h>

namespace {

int32_t sourceToSinkSlotMaySetMix(const quantap::sourcesink::Slot* slot) {
    if (slot == nullptr || slot->loop == nullptr || slot->control == nullptr || slot->control->isVirtual()) {
        return 0;
    }
    return 1;
}

/// Counter delta since the last call; a recreated path/handoff restarts at 0, so a drop reads as the new count.
unsigned long long counterDelta(uint64_t now, uint64_t& last) {
    const uint64_t prev = std::exchange(last, now);
    return (unsigned long long)(now >= prev ? now - prev : now);
}

} // namespace

quantap::sourcesink::Slot* sourceToSinkSlotForMixSet(void) {
    QuantapSessionExecutionPlayBindings bindings{};
    if (quantap_play_path_is_published() != 0 && quantap_play_path_copy(&bindings) != 0 &&
        bindings.control != nullptr) {
        quantap::sourcesink::Slot* slot =
            quantap::sourcesink::find(static_cast<const QuantapControl*>(bindings.control));
        if (slot != nullptr) {
            return slot;
        }
    }
    return quantap::sourcesink::live();
}

int32_t quantap_source_to_sink_stop_restores_system_default(void) {
    return 0;
}

int32_t quantap_source_to_sink_tap_create_muted(void) {
    return 1;
}

int32_t quantap_source_to_sink_copy_source_chrome(QuantapSourceToSinkSourceChrome* out) {
    if (out == nullptr) {
        return 0;
    }
    if (quantap::sourcesink::copyTestSourceChrome(out)) {
        return 1;
    }
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 0;
    }
    const quantap::sourcesink::SourceChromeSnapshot snap =
        quantap::sourcesink::copySourceChromeSnapshot(slot);
    if (quantap::sourcesink::slotUpstreamSource(slot) == quantap::sourcesink::UpstreamSource::kFile) {
        *out = {};
        const double rate = snap.facts.lockedHz >= quantap_pcm_min_rate() ? snap.facts.lockedHz : 0.0;
        out->rate = rate;
        out->lockedHz = rate;
        out->bits = snap.facts.sourceBits >= 16 ? snap.facts.sourceBits : 24;
        const int32_t filePlaying = quantap::sourcesink::slotPlayingForReader(slot);
        out->playing = filePlaying;
        out->gridPhase = filePlaying != 0 ? quantapTrackRatePhasePlaying : quantapTrackRatePhaseIdle;
        out->dspOn = snap.dspOn;
        {
            std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
            out->dspLive = slot->hal.dspRun != nullptr ? 1 : 0;
        }
        out->egressHz = snap.egressHz;
        out->multiplier = snap.multiplier;
        return 1;
    }
    *out = {};
    const double park = snap.parkHz;
    const double locked = snap.facts.lockedHz;
    const double candidate = snap.facts.candidateHz;
    out->rate = locked >= quantap_pcm_min_rate()      ? locked
                : candidate >= quantap_pcm_min_rate() ? candidate
                : park >= quantap_pcm_min_rate()      ? park
                                                      : 0;
    out->bits = snap.facts.sourceBits >= 16 ? snap.facts.sourceBits : 24;
    out->confirmWindows = snap.facts.confirmWindows;
    out->confirmBits = snap.facts.confirmBits;
    const int playDepth = quantap_source_depth_for_play(
        quantap::sourcesink::slotPlayingForReader(slot),
        snap.facts.gridPhase == quantapTrackRatePhaseHunting ? 1 : 0,
        snap.sourceDepthHeld24,
        snap.facts.confirmBits);
    out->payloadKind = playDepth == 16 || playDepth == 24 ? playDepth : 0;
    out->slidingOn = snap.facts.slidingOn;
    out->slidingOff = snap.facts.slidingOff;
    out->slidingBuilding = snap.facts.slidingBuilding;
    out->tapInstalled = snap.tapInstalled;
    out->ioArmed = snap.ioArmed;
    out->playing = quantap::sourcesink::slotPlayingForReader(slot);
    out->gridPhase = snap.facts.gridPhase;
    out->lockedHz = snap.facts.lockedHz;
    out->huntArmed = snap.facts.huntArmed;
    out->huntSweeps = snap.huntSweeps;
    out->musicControlsSeq = slot->musicControlsSeq.load(std::memory_order_relaxed);
    out->dspOn = snap.dspOn;
    quantap::sourcesink::RetainedRef<QuantapTapPath, quantap_tap_path_release> path;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        out->dspLive = slot->hal.dspRun != nullptr ? 1 : 0;
        path = quantap::sourcesink::retainFrom<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(
            slot->hal.path);
    }
    out->egressHz = snap.egressHz;
    out->multiplier = snap.multiplier;
    out->paintSlidingOnly = 0;
    if (path) {
        QuantapTapSlidingStatus status{};
        quantap_tap_path_sliding_status(path.get(), &status);
        out->sawOffUnitDyadic = status.sawOffUnitDyadic;
        out->offIoprocRun = (int32_t)status.offIoprocRun;
        out->ioprocBudget = (int32_t)status.ioprocBudget;
        out->budgetIoprocUsed = (int32_t)status.budgetIoprocUsed;
        out->offBurstHard = (int32_t)status.offBurstHard;
        out->offIoprocTotal = (int32_t)status.offIoprocTotal;
    }
    quantap::sourcesink::fillSourceDisplay(slot, out, &snap);
    return 1;
}

static void logDACWhyTransition(const quantap::sourcesink::Slot* slot, const QuantapDACStatus& st) {
    static int s_lastWhy = -1;
    static int s_lastUnder = -1;
    if (quantap::sourcesink::slotPlayingForReader(slot) == 0 || (st.reason == s_lastWhy && st.underrunStreak == s_lastUnder)) {
        return;
    }
    const int prevWhy = s_lastWhy;
    s_lastWhy = st.reason;
    s_lastUnder = st.underrunStreak;
    static uint64_t s_lastWhyNs = 0;
    const uint64_t now = quantap_now_ns();
    const int shortRecover = (st.reason == quantapDACStatusShort && st.underrunStreak < 3 &&
                              prevWhy == quantapDACStatusPlayed);
    if (!shortRecover || now - s_lastWhyNs > 500000000ULL) {
        s_lastWhyNs = now;
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                QUANTAP_SOURCESINK_PLAY_DAC_WHY_FMT,
                                st.reason, st.live, st.egressAccepting, st.huntGated, st.preRollMet,
                                st.leadFrames, st.wantFrames, st.gotFrames, st.underrunStreak);
    }
}

static void logDACStatusTransitionAndHealth(
    quantap::sourcesink::Slot* slot,
    QuantapDACDeadline* deadline,
    float dl,
    float dr) {
    QuantapDACStatus st{};
    if (quantap_dac_deadline_status(deadline, &st) == 0) {
        return;
    }
    static std::mutex s_dacLogMu;
    std::lock_guard<std::mutex> logGuard(s_dacLogMu);
    logDACWhyTransition(slot, st);
    static long long s_lastDACCallbacks = -1;
    static long long s_lastRead = 0;
    static long long s_lastHAL = 0;
    static QuantapDSPRunPipelineDiag s_lastDSP{};
    static uint64_t s_lastHealthNs = 0;
    if (quantap::sourcesink::slotPlayingForReader(slot) == 0 || st.callbacks == s_lastDACCallbacks || st.callbacks % 50 != 0 ||
        quantap_rt_log_allows(quantapLogAmountGeneral) == 0) {
        return;
    }
    const uint64_t now = quantap_now_ns();
    double rdPerS = -1.0;
    double halPerS = -1.0;
    if (s_lastDACCallbacks >= 0 && now > s_lastHealthNs) {
        const double dt = (double)(now - s_lastHealthNs) / 1e9;
        if (dt > 0.01) {
            rdPerS = (double)(st.readFrames - s_lastRead) / dt;
            halPerS = (double)(st.halFrames - s_lastHAL) / dt;
        }
    }
    s_lastDACCallbacks = st.callbacks;
    s_lastRead = st.readFrames;
    s_lastHAL = st.halFrames;
    s_lastHealthNs = now;
    quantap::sourcesink::RetainedRef<QuantapDSPRun, quantap_dsp_run_release> run;
    uint64_t dspRunID = 0;
    quantap::sourcesink::RetainedRef<QuantapTapPath, quantap_tap_path_release> path;
    size_t inB = 0;
    size_t outB = 0;
    uint64_t tapDrops = 0;
    uint64_t stale = 0;
    uint64_t inW = 0;
    uint64_t inC = 0;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        run = quantap::sourcesink::retainFrom<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(
            slot->hal.dspRun);
        dspRunID = slot->hal.dspRunID;
        path = quantap::sourcesink::retainFrom<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(
            slot->hal.path);
        auto* egressR = slot->hal.egressRing;
        auto* ingressR = slot->hal.ingressRing;
        inB = ingressR != nullptr ? quantap_pcm_ring_storage_available(ingressR) : 0;
        outB = egressR != nullptr ? quantap_pcm_ring_storage_available(egressR) : 0;
        tapDrops = quantap_tap_handoff_dropped(slot->hal.handoff);
        stale = quantap_pcm_ring_stale_refused(egressR) +
                (ingressR != egressR ? quantap_pcm_ring_stale_refused(ingressR) : 0);
        const QuantapPCMRing* dspIn = ingressR != egressR ? ingressR : nullptr;
        inW = quantap_pcm_ring_total_written(dspIn);
        inC = quantap_pcm_ring_total_consumed(dspIn);
    }
    QuantapDSPRunPipelineDiag dsp{};
    if (run) {
        quantap_dsp_run_pipeline_diag(run.get(), &dsp);
    }
    const int egressBpf = dsp.packedBpf > 0 ? dsp.packedBpf : 8;
    static uint64_t s_lastRunID = 0;
    if (std::exchange(s_lastRunID, dspRunID) != dspRunID) s_lastDSP = {};
    const uint64_t dBlk = dsp.blocks - s_lastDSP.blocks;
    const uint64_t dBy = dsp.egressBytes - s_lastDSP.egressBytes;
    const uint64_t dGate = dsp.egressGated - s_lastDSP.egressGated;
    const uint64_t dMiss = dsp.egressMiss - s_lastDSP.egressMiss;
    const uint64_t dStarve = dsp.ingressStarve - s_lastDSP.ingressStarve;
    const uint64_t dRst = dsp.resetDiscard - s_lastDSP.resetDiscard;
    const uint64_t dRstReq = dsp.resetRequests - s_lastDSP.resetRequests;
    const uint64_t dIoff = dsp.ingestOffWipes - s_lastDSP.ingestOffWipes;
    const uint64_t dReadB = (dsp.tapFrames - s_lastDSP.tapFrames) * 8u;
    s_lastDSP = dsp;
    QuantapTapPathIOHealth io{};
    if (path) {
        quantap_tap_path_copy_io_health(path.get(), &io);
    }
    static uint64_t s_lastTapCb = 0;
    static uint64_t s_lastTapDrop = 0;
    static uint64_t s_lastStale = 0;
    static uint64_t s_lastInW = 0;
    static uint64_t s_lastInC = 0;
    const unsigned long long dInW = counterDelta(inW, s_lastInW);
    const unsigned long long dInC = counterDelta(inC, s_lastInC);
    const unsigned long long dInX = dInC > dReadB ? dInC - dReadB : 0;
    quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDAC,
                            QUANTAP_SOURCESINK_PLAY_HEALTH_FMT,
                            st.reason, st.availFrames, st.leadFrames, st.wantFrames, st.gotFrames,
                            st.underrunStreak, (long long)st.silentCallbacks, rdPerS, halPerS, st.sampleRate,
                            st.bytesPerFrame, (unsigned long long)dBlk, (unsigned long long)dBy,
                            (unsigned long long)dGate, (unsigned long long)dMiss, (unsigned long long)dStarve,
                            (unsigned long long)dRst, dsp.ingestOn, (unsigned long long)dsp.tapFrames,
                            inB, outB, egressBpf > 0 ? (int)(outB / (size_t)egressBpf) : 0,
                            quantap_audio_hunt_egress_gated(), (double)dl, (double)dr,
                            io.writeSkip, io.processHop, io.ingestOn, io.isFloat, io.containerBytes,
                            counterDelta(io.callbacks, s_lastTapCb), counterDelta(tapDrops, s_lastTapDrop),
                            counterDelta(stale, s_lastStale), (unsigned long long)dRstReq,
                            (unsigned long long)dIoff, dInW, dInX);
}

namespace quantap::sourcesink {
int takeFilePlaybackVUPeaks(float* tapL, float* tapR, float* dspL, float* dspR, int32_t* dspOn);
} // namespace quantap::sourcesink

int32_t quantap_source_to_sink_take_vu_peaks(
    float* tapL,
    float* tapR,
    float* dspL,
    float* dspR,
    int32_t* dspOn) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (quantap::sourcesink::slotUpstreamSource(slot) == quantap::sourcesink::UpstreamSource::kFile) {
        if (quantap::sourcesink::takeFilePlaybackVUPeaks(tapL, tapR, dspL, dspR, dspOn) != 0) {
            return 1;
        }
        if (tapL != nullptr) *tapL = 0.f;
        if (tapR != nullptr) *tapR = 0.f;
        if (dspL != nullptr) *dspL = 0.f;
        if (dspR != nullptr) *dspR = 0.f;
        if (dspOn != nullptr) *dspOn = 0;
        return 0;
    }
    if (slot == nullptr) {
        return 0;
    }
    float tl = 0.f;
    float tr = 0.f;
    quantap::sourcesink::RetainedRef<QuantapTapPath, quantap_tap_path_release> path;
    quantap::sourcesink::RetainedRef<QuantapDSPRun, quantap_dsp_run_release> dspRun;
    quantap::sourcesink::RetainedRef<QuantapDACDeadline, quantap_dac_deadline_release> deadline;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        path = quantap::sourcesink::retainFrom<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(
            slot->hal.path);
        dspRun = quantap::sourcesink::retainFrom<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(
            slot->hal.dspRun);
        deadline = quantap::sourcesink::retainFrom<
            QuantapDACDeadline, quantap_dac_deadline_retain, quantap_dac_deadline_release>(slot->hal.deadline);
    }
    if (path) {
        quantap_tap_path_take_ingress_peaks(path.get(), &tl, &tr);
    }
    float outL = 0.f;
    float outR = 0.f;
    {
        std::lock_guard<std::mutex> lock(slot->vuMu);
        outL = quantap::sourcesink::sourceVUHeldPeak(
            tl, &slot->vuPeakL, &slot->vuEmptyL, quantap::sourcesink::kSourceVUEmptyHoldTicks);
        outR = quantap::sourcesink::sourceVUHeldPeak(
            tr, &slot->vuPeakR, &slot->vuEmptyR, quantap::sourcesink::kSourceVUEmptyHoldTicks);
    }
    if (tapL != nullptr) *tapL = outL;
    if (tapR != nullptr) *tapR = outR;
    const int wantDSP = quantap::sourcesink::isOffLoop(slot)
                            ? quantap::sourcesink::copySourceChromeSnapshot(slot).dspOn
                            : (slot->settings.dspOn != 0 ? 1 : 0);
    if (dspOn != nullptr) *dspOn = wantDSP;
    float dl = 0.f;
    float dr = 0.f;
    if (wantDSP != 0 && dspRun) {
        quantap_dsp_run_take_peaks(dspRun.get(), &dl, &dr);
    }
    if (dspL != nullptr) *dspL = dl;
    if (dspR != nullptr) *dspR = dr;
    const float tapPeak = std::max(std::max(tl, tr), std::max(outL, outR));
    quantap::sourcesink::halMaybeSilentSourceNudge(slot, tapPeak);
    quantap::sourcesink::halQueuePauseHoldReopen(slot);
    if (deadline) {
        logDACStatusTransitionAndHealth(slot, deadline.get(), dl, dr);
    }
    static std::atomic<int> s_vuNoted{0};
    if ((tl > 0.00005f || tr > 0.00005f || dl > 0.00005f || dr > 0.00005f) &&
        s_vuNoted.load(std::memory_order_relaxed) == 0 &&
        s_vuNoted.exchange(1, std::memory_order_relaxed) == 0) {
        quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDSP,
                                "play vu first peak tap=%.4g/%.4g dsp=%.4g/%.4g on=%d",
                                (double)tl, (double)tr, (double)dl, (double)dr, wantDSP);
    }
    return 1;
}

int32_t quantap_source_to_sink_swift_routes_launch_hijack(void) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 1;
    }
    const uint32_t outputDevice = quantap::sourcesink::isOffLoop(slot)
                                      ? quantap::sourcesink::copySourceChromeSnapshot(slot).outputDevice
                                      : slot->settings.outputDevice;
    return outputDevice != 0 ? 0 : 1;
}

int32_t quantap_source_to_sink_note_music_playing_at(double confirmedHz) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 0;
    }
    const int32_t tapInstalled = quantap::sourcesink::isOffLoop(slot)
                                     ? quantap::sourcesink::copySourceChromeSnapshot(slot).tapInstalled
                                     : (slot->hal.tap != 0 ? 1 : 0);
    if (tapInstalled == 0) {
        return 0;
    }
    slot->pendingTrackHz.store(confirmedHz, std::memory_order_release);
    return quantap::sourcesink::queueOnControlLoop(slot, quantap::sourcesink::musicPlayKickEntry);
}

int32_t quantap_source_to_sink_note_music_playing(void) {
    return quantap_source_to_sink_note_music_playing_at(0);
}

int32_t quantap_source_to_sink_may_set_mix(void) {
    return sourceToSinkSlotMaySetMix(sourceToSinkSlotForMixSet());
}

int32_t quantap_source_to_sink_may_set_mix_for_control(const QuantapControl* control) {
    if (control == nullptr) {
        return quantap_source_to_sink_may_set_mix();
    }
    return sourceToSinkSlotMaySetMix(quantap::sourcesink::find(control));
}

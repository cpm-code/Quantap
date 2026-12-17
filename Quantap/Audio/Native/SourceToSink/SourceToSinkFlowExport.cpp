#include "SourceToSinkInternal.hpp"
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
#include "PCMRingDoor.h"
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
    quantap::sourcesink::halPublishSourceFacts(slot);
    *out = {};
    const double park = slot->parkHz;
    const double locked = slot->facts.lockedHz;
    const double candidate = slot->facts.candidateHz;
    out->rate = locked >= quantap_pcm_min_rate()      ? locked
                : candidate >= quantap_pcm_min_rate() ? candidate
                : park >= quantap_pcm_min_rate()      ? park
                                                      : 0;
    out->bits = slot->facts.sourceBits >= 16 ? slot->facts.sourceBits : 24;
    out->confirmWindows = slot->facts.confirmWindows;
    out->confirmBits = slot->facts.confirmBits;
    const int playDepth = quantap_source_depth_for_play(
        slot->playing,
        slot->facts.gridPhase == quantapTrackRatePhaseHunting ? 1 : 0,
        slot->sourceDepthHeld24,
        slot->facts.confirmBits);
    out->payloadKind = playDepth == 16 || playDepth == 24 ? playDepth : 0;
    out->slidingOn = slot->facts.slidingOn;
    out->slidingOff = slot->facts.slidingOff;
    out->slidingBuilding = slot->facts.slidingBuilding;
    out->tapInstalled = slot->hal.tap != 0 ? 1 : 0;
    slot->facts.tapInstalled = out->tapInstalled;
    slot->facts.processTapInstalled = out->tapInstalled;
    out->ioArmed = slot->hal.ioArmed;
    out->playing = slot->playing;
    out->gridPhase = slot->facts.gridPhase;
    out->lockedHz = slot->facts.lockedHz;
    out->huntArmed = slot->facts.huntArmed;
    out->huntSweeps = slot->huntSweeps;
    out->musicControlsSeq = slot->musicControlsSeq;
    out->dspOn = slot->settings.dspOn != 0 ? 1 : 0;
    quantap::sourcesink::RetainedRef<QuantapTapPath, quantap_tap_path_release> path;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        out->dspLive = slot->hal.dspRun != nullptr ? 1 : 0;
        path = quantap::sourcesink::retainFrom<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(
            slot->hal.path);
    }
    out->egressHz = quantap::sourcesink::halEgressRate(slot);
    out->multiplier = quantap::sourcesink::appliedMultiplier(slot);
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
    quantap::sourcesink::fillSourceDisplay(slot, out);
    return 1;
}

int32_t quantap_source_to_sink_take_vu_peaks(
    float* tapL,
    float* tapR,
    float* dspL,
    float* dspR,
    int32_t* dspOn) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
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
    const float outL = quantap::sourcesink::sourceVUHeldPeak(
        tl, &slot->vuPeakL, &slot->vuEmptyL, quantap::sourcesink::kSourceVUEmptyHoldTicks);
    const float outR = quantap::sourcesink::sourceVUHeldPeak(
        tr, &slot->vuPeakR, &slot->vuEmptyR, quantap::sourcesink::kSourceVUEmptyHoldTicks);
    if (tapL != nullptr) {
        *tapL = outL;
    }
    if (tapR != nullptr) {
        *tapR = outR;
    }
    const int wantDSP = slot->settings.dspOn != 0 ? 1 : 0;
    if (dspOn != nullptr) {
        *dspOn = wantDSP;
    }
    float dl = 0.f;
    float dr = 0.f;
    if (wantDSP != 0 && dspRun) {
        quantap_dsp_run_take_peaks(dspRun.get(), &dl, &dr);
    }
    if (dspL != nullptr) {
        *dspL = dl;
    }
    if (dspR != nullptr) {
        *dspR = dr;
    }
    const float tapPeak = std::max(std::max(tl, tr), std::max(outL, outR));
    quantap::sourcesink::halMaybeSilentSourceNudge(slot, tapPeak);
    quantap::sourcesink::halQueuePauseHoldReopen(slot);
    if (deadline) {
        QuantapDACStatus st{};
        if (quantap_dac_deadline_status(deadline.get(), &st) != 0) {
            static std::mutex s_dacLogMu;
            std::lock_guard<std::mutex> logGuard(s_dacLogMu);
            static int s_lastWhy = -1;
            static int s_lastUnder = -1;
            if (slot->playing != 0 &&
                (st.reason != s_lastWhy || st.underrunStreak != s_lastUnder)) {
                const int why = st.reason;
                const int under = st.underrunStreak;
                const int prevWhy = s_lastWhy;
                s_lastWhy = why;
                s_lastUnder = under;
                static uint64_t s_lastWhyNs = 0;
                const uint64_t now = quantap_now_ns();
                const int shortRecover = (why == quantapDACStatusShort && under < 3 &&
                                          prevWhy == quantapDACStatusPlayed);
                if (!shortRecover || now - s_lastWhyNs > 500000000ULL) {
                    s_lastWhyNs = now;
                    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                            QUANTAP_SOURCESINK_PLAY_DAC_WHY_FMT,
                                            why,
                                            st.live,
                                            st.egressAccepting,
                                            st.huntGated,
                                            st.preRollMet,
                                            st.leadFrames,
                                            st.wantFrames,
                                            st.gotFrames,
                                            under);
                }
            }
            static long long s_lastDACCallbacks = -1;
            static long long s_lastRead = 0;
            static long long s_lastHAL = 0;
            static QuantapDSPRunPipelineDiag s_lastDSP{};
            static uint64_t s_lastHealthNs = 0;
            if (slot->playing != 0 && st.callbacks != s_lastDACCallbacks && st.callbacks % 50 == 0 &&
                quantap_rt_log_allows(quantapLogAmountGeneral) != 0) {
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
                QuantapDSPRunPipelineDiag dsp{};
                if (slot->hal.dspRun != nullptr) {
                    quantap_dsp_run_pipeline_diag(
                        static_cast<QuantapDSPRun*>(slot->hal.dspRun), &dsp);
                }
                size_t inB = 0;
                size_t outB = 0;
                int egressBpf = dsp.packedBpf > 0 ? dsp.packedBpf : 8;
                if (slot->hal.ingressRing != nullptr) {
                    inB = quantap_pcm_ring_storage_available(
                        static_cast<QuantapPCMRing*>(slot->hal.ingressRing));
                }
                if (slot->hal.egressRing != nullptr) {
                    outB = quantap_pcm_ring_storage_available(
                        static_cast<QuantapPCMRing*>(slot->hal.egressRing));
                }
                static void* s_lastRun = nullptr; // a rebuilt run's counters restart at 0
                if (std::exchange(s_lastRun, slot->hal.dspRun) != slot->hal.dspRun) s_lastDSP = {};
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
                if (auto* path = static_cast<QuantapTapPath*>(slot->hal.path)) {
                    quantap_tap_path_copy_io_health(path, &io);
                }
                static uint64_t s_lastTapCb = 0;
                static uint64_t s_lastTapDrop = 0;
                const uint64_t tapDrops = quantap_tap_handoff_dropped(
                    static_cast<const QuantapTapHandoff*>(slot->hal.handoff));
                static uint64_t s_lastStale = 0;
                auto* egressR = static_cast<const QuantapPCMRing*>(slot->hal.egressRing);
                auto* ingressR = static_cast<const QuantapPCMRing*>(slot->hal.ingressRing);
                const uint64_t stale = quantap_pcm_ring_stale_refused(egressR) +
                                       (ingressR != egressR ? quantap_pcm_ring_stale_refused(ingressR) : 0);
                static uint64_t s_lastInW = 0;
                static uint64_t s_lastInC = 0;
                const QuantapPCMRing* dspIn = ingressR != egressR ? ingressR : nullptr;
                const unsigned long long dInW = counterDelta(quantap_pcm_ring_total_written(dspIn), s_lastInW);
                const unsigned long long dInC = counterDelta(quantap_pcm_ring_total_consumed(dspIn), s_lastInC);
                const unsigned long long dInX = dInC > dReadB ? dInC - dReadB : 0;
                quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDAC,
                                        QUANTAP_SOURCESINK_PLAY_HEALTH_FMT,
                                        st.reason,
                                        st.availFrames,
                                        st.leadFrames,
                                        st.wantFrames,
                                        st.gotFrames,
                                        st.underrunStreak,
                                        (long long)st.silentCallbacks,
                                        rdPerS,
                                        halPerS,
                                        st.sampleRate,
                                        st.bytesPerFrame,
                                        (unsigned long long)dBlk,
                                        (unsigned long long)dBy,
                                        (unsigned long long)dGate,
                                        (unsigned long long)dMiss,
                                        (unsigned long long)dStarve,
                                        (unsigned long long)dRst,
                                        dsp.ingestOn,
                                        (unsigned long long)dsp.tapFrames,
                                        inB,
                                        outB,
                                        egressBpf > 0 ? (int)(outB / (size_t)egressBpf) : 0,
                                        quantap_audio_hunt_egress_gated(),
                                        (double)dl,
                                        (double)dr,
                                        io.writeSkip,
                                        io.processHop,
                                        io.ingestOn,
                                        io.isFloat,
                                        io.containerBytes,
                                        counterDelta(io.callbacks, s_lastTapCb),
                                        counterDelta(tapDrops, s_lastTapDrop),
                                        counterDelta(stale, s_lastStale),
                                        (unsigned long long)dRstReq,
                                        (unsigned long long)dIoff,
                                        dInW,
                                        dInX);
            }
        }
    }
    static int s_vuNoted = 0;
    if (s_vuNoted == 0 && (tl > 0.00005f || tr > 0.00005f || dl > 0.00005f || dr > 0.00005f)) {
        s_vuNoted = 1;
        quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDSP,
                                "play vu first peak tap=%.4g/%.4g dsp=%.4g/%.4g on=%d",
                                (double)tl,
                                (double)tr,
                                (double)dl,
                                (double)dr,
                                wantDSP);
    }
    return 1;
}

int32_t quantap_source_to_sink_swift_routes_launch_hijack(void) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 1;
    }
    return slot->settings.outputDevice != 0 ? 0 : 1;
}

int32_t quantap_source_to_sink_note_music_playing_at(double confirmedHz) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr || slot->hal.tap == 0) {
        return 0;
    }
    slot->pendingTrackHz = confirmedHz;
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

int32_t quantap_source_to_sink_may_silence(void) {
    return quantap_source_to_sink_may_set_mix();
}

void quantap_source_to_sink_silence(void) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (sourceToSinkSlotMaySetMix(slot) == 0) {
        return;
    }
    quantap_control_dac_enter_silent_frames(slot->control, quantap_mix_hunt_fade_out_frames());
}

void quantap_source_to_sink_listen(void) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (sourceToSinkSlotMaySetMix(slot) == 0) {
        return;
    }
    quantap::sourcesink::halListen(slot);
}

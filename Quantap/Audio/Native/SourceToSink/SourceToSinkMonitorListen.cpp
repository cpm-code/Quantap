#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "AudioDeadlinePolicy.h"
#include "AudioHALProperty.hpp"
#include "ControlLoop.hpp"
#include "DACControl.h"
#include "DACControl.hpp"
#include "DACDeadline.h"
#include "GridHuntListen.h"
#include "HTTPIdleRearm.h"
#include "PCMRingBridge.h"
#include "MixClockControl.h"
#include "MixHALBridge.h"
#include "MixPlaybackBridge.h"
#include "MusicPostLockBridge.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "SessionOrchestrationState.h"
#include "DSPBlock.h"
#include "TapDepthBridge.h"
#include "TapPath.h"
#include <CoreAudio/CoreAudio.h>
#include <cstring>
#include "SourceToSinkAB.hpp"
#include "SourceToSinkClockTest.h"
#include "SourceToSinkSettingsLog.hpp"
#include "DACAUHALBridge.h"
#include "LocalDACProgramInternal.hpp"
#include "AudioTimingAcc.hpp"
#include "DSPKernelBridge.h"
#include "DSPQuantizer.h"
#include "MixClockPlan.hpp"
#include "TapHALBridge.h"
#include "LivePipelineBridge.h"
#include "LocalDACProgram.h"
#include "TapPathHandoff.h"
#include <CoreFoundation/CoreFoundation.h>

namespace quantap {
namespace sourcesink {

namespace {

void halListenHandleHoldMuted(
    Slot* slot,
    QuantapDACDeadline* deadline,
    int action,
    int heldPolls) {
    MusicTapSourceState* music = musicStateIf(slot);
    if (quantap_mix_hunt_hold_should_drain(0) != 0) {
        const int fadeOut = quantap_mix_hunt_fade_out_frames();
        const int frames = fadeOut > 1 ? fadeOut : 1;
        quantap_dac_deadline_fade(deadline, 0.f, frames);
        if (music != nullptr) music->listenHoldFaded = 1;
    }
    quantap_dac_deadline_set_egress_accepting(deadline, 0);
    // Hold passes do not increment listenEgressPolls so go-live still prepares transport (polls == 0).
    const int retry = action == quantapListenHoldMutedRetry && armListenEgressWait(slot) != 0 ? 1 : 0;
    if (retry != 0 && music != nullptr) {
        music->listenHoldPolls = heldPolls + 1;
    }
    if (heldPolls % 40 == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                "play listen hold-muted cad=%d lost=%d meas=%.0f out=%u retry=%d polls=%d",
                                (int)slot->facts.cadenceMatches,
                                (int)slot->facts.cadenceLost,
                                slot->facts.measuredHz,
                                (unsigned)slot->hal.output,
                                retry,
                                heldPolls);
    }
    if ((music != nullptr && music->postLockSpliceStep > 0) || quantap_music_post_lock_restart_paused() != 0) {
        halRestartTrackFromZeroAfterHunt(slot);
    }
}

void halListenPrepareTransport(Slot* slot, QuantapDACDeadline* deadline) {
    if (slot->hal.hunt != nullptr) {
        auto* hunt = slot->hal.hunt;
        const double lock = slot->facts.lockedHz >= quantap_pcm_min_rate() ? slot->facts.lockedHz : 0.0;
        if (lock >= quantap_pcm_min_rate()) {
            quantap_grid_hunt_apply_set_proven_rate(hunt, lock);
        }
        quantap_grid_hunt_apply_open_egress(hunt);
    }
    if (slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr) {
        halPublishDSPMixRate(slot);
    }
    // StartRenderer already configured AUHAL at the locked rate; avoid a second SetNominal on Listen.
    if (slot->hal.unit != nullptr && quantap_source_to_sink_listen_may_retarget_au() != 0) {
        (void)halRetargetAU(slot);
    } else {
        halPrepare(slot);
    }
    const int ringBytes = slot->hal.egressRing == nullptr
                              ? 0
                              : (int)quantap_pcm_ring_storage_available(slot->hal.egressRing);
    if (quantap_sourcesink_listen_may_reset_preroll(quantap_dac_deadline_egress_accepting(deadline), ringBytes) != 0) {
        quantap_dac_deadline_reset_preroll(deadline);
    }
    if (halMayAcceptEgress(slot) != 0) {
        halRestorePlaybackGain(slot, "listen-prepare");
    }
    if (MusicTapSourceState* music = musicStateIf(slot)) music->listenHoldFaded = 0;
}

int halListenEgressBpf(const Slot* slot, int packedEgress) {
    return halCurrentEgressBpf(slot, packedEgress);
}

bool halListenWaitForEgress(Slot* slot, QuantapDACDeadline* deadline, int action, int packedEgress) {
    const size_t outBytesEarly = slot->hal.egressRing == nullptr
                                     ? 0
                                     : quantap_pcm_ring_storage_available(slot->hal.egressRing);
    const int egressBpfEarly = halListenEgressBpf(slot, packedEgress);
    const int listenMult = quantap_sourcesink_listen_egress_multiplier(packedEgress, appliedMultiplier(slot));
    const size_t needEgress = (size_t)quantap_sourcesink_listen_min_egress_bytes(listenMult, egressBpfEarly);
    const int primed = quantap_sourcesink_live_rate_handoff_egress_primed((int)outBytesEarly, listenMult, egressBpfEarly);
    MusicTapSourceState* music = musicStateIf(slot);
    const int playFromZeroCause = music != nullptr ? music->playFromZeroCause : 0;
    const int postLockSpliceStep = music != nullptr ? music->postLockSpliceStep : 0;
    const int leftoverWipe = music != nullptr ? music->huntSeekLeftoverWipe : 0;
    const int listenEgressPolls = music != nullptr ? music->listenEgressPolls : 0;
    const int restartPending = quantap_sourcesink_listen_holds_for_post_lock_restart(
        playFromZeroCause, postLockSpliceStep, slotKeepsOpeningFill(slot), leftoverWipe);
    const int alreadyOpen = quantap_dac_deadline_egress_accepting(deadline);
    const int periodBytes = 512 * (listenMult > 1 ? listenMult : 1) * (egressBpfEarly > 0 ? egressBpfEarly : 8);
    const int holdOpen = quantap_sourcesink_listen_open_ring_holds(
        alreadyOpen, static_cast<int>(outBytesEarly), static_cast<int>(needEgress), periodBytes);
    const int huntHolds = quantap_sourcesink_may_program_dac(slot->facts.lockedHz) == 0 ? 1 : 0;
    const double parkHz = slotLoopState(slot).parkHz;
    const double cadenceHz = slot->facts.lockedHz >= quantap_pcm_min_rate() ? slot->facts.lockedHz : parkHz;
    const int cadenceKnown = slot->facts.cadenceMatches != 0 || action == quantapListenGoLiveAfterStart ? 1 : 0;
    const int cadence = quantap_sourcesink_go_live_cadence(
        0, huntHolds, cadenceKnown, listenEgressPolls, quantap_mix_cadence_wait_max_polls(cadenceHz));
    if (restartPending != 0 || cadence != quantapMixCadenceWaitComplete ||
        (quantap_sourcesink_live_rate_handoff_may_go_live(primed, slot->facts.lockedHz) == 0 && holdOpen == 0)) {
        const int nextPolls = listenEgressPolls + 1;
        if (music != nullptr) music->listenEgressPolls = nextPolls;
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
        if (quantap_sourcesink_play_log_may_emit(nextPolls) != 0) {
            quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentMusic,
                                    "play listen-wait outB=%zu need=%zu poll=%d mult=%d",
                                    outBytesEarly, needEgress, nextPolls, listenMult);
        }
        if (slot->control != nullptr) {
            quantap_control_dac_bind(slot->control, deadline, slot->hal.output);
        }
        // Arm after bind so a synchronous wait resume cannot consume the next poll before it is scheduled.
        (void)armListenEgressWait(slot);
        return true;
    }
    return false;
}

void halListenGoLive(Slot* slot, QuantapDACDeadline* deadline, int action) {
    if (MusicTapSourceState* music = musicStateIf(slot)) {
        music->powerHoldPolls = 0;
        music->listenEgressPolls = 0;
        if (music->listenHoldFaded != 0) {
            halRestorePlaybackGain(slot, "listen-hold");
            music->listenHoldFaded = 0;
        }
    }
    if (halMayAcceptEgress(slot) != 0) {
        quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    }
    quantap_dac_deadline_set_egress_accepting(deadline, halMayAcceptEgress(slot));
    if (slot->control != nullptr) {
        quantap_control_dac_bind(slot->control, deadline, slot->hal.output);
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play go-live action=%d out=%u unit=%u cad=%d meas=%.0f gated=%d gain=%.3f",
                            action, (unsigned)slot->hal.output, (unsigned)slot->hal.unitDevice,
                            (int)slot->facts.cadenceMatches, slot->facts.measuredHz,
                            quantap_audio_hunt_egress_gated(), halVolumeGain(slot));
    const size_t inBytes = slot->hal.ingressRing == nullptr
                               ? 0
                               : quantap_pcm_ring_storage_available(slot->hal.ingressRing);
    const size_t outBytes = slot->hal.egressRing == nullptr
                                ? 0
                                : quantap_pcm_ring_storage_available(slot->hal.egressRing);
    int egressBpf = 0;
    int ingestOn = 0;
    if (slot->hal.dspRun != nullptr) {
        QuantapDSPRunPipelineDiag dsp{};
        quantap_dsp_run_pipeline_diag(slot->hal.dspRun, &dsp);
        egressBpf = dsp.packedBpf;
        ingestOn = dsp.ingestOn;
    }
    const int inFr = (int)(inBytes / 8);
    const int outFr = egressBpf > 0 ? (int)(outBytes / (size_t)egressBpf) : 0;
    quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentMusic,
                            "play listen-rings inB=%zu outB=%zu inFr=%d outFr=%d bpf=%d ingest=%d playing=%d",
                            inBytes, outBytes, inFr, outFr, egressBpf, ingestOn, (int)slotLoopState(slot).playing);
}

void halListenGoLiveRemote(Slot* slot) {
    if (slot->hal.hunt != nullptr) {
        auto* hunt = slot->hal.hunt;
        if (slot->facts.lockedHz >= quantap_pcm_min_rate()) {
            quantap_grid_hunt_apply_set_proven_rate(hunt, slot->facts.lockedHz);
        }
        quantap_grid_hunt_apply_open_egress(hunt);
    }
    if (slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr) {
        halPublishDSPMixRate(slot);
        quantap_dsp_run_set_ingest(slot->hal.dspRun, 1);
    }
    halPrepare(slot);
    MusicTapSourceState* music = musicStateIf(slot);
    if (music != nullptr && music->playFromZeroCause != quantapPlayFromZeroCauseNone) {
        halRestartTrackFromZeroAfterHunt(slot);
    }
    if (auto* deadline = slot->hal.deadline) {
        if (halMayAcceptEgress(slot) != 0) {
            quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
        }
        quantap_dac_deadline_set_egress_accepting(deadline, halMayAcceptEgress(slot));
    }
    if (music != nullptr) {
        music->powerHoldPolls = 0;
        music->listenEgressPolls = 0;
        music->listenHoldFaded = 0;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                            "play go-live remote out=%u cad=%d meas=%.0f gated=%d",
                            (unsigned)slot->hal.output,
                            (int)slot->facts.cadenceMatches,
                            slot->facts.measuredHz,
                            quantap_audio_hunt_egress_gated());
}

} // namespace

void halListen(Slot* slot, int retryPass) {
    struct Depth {
        Depth() { ++gHALListenDepth; }
        ~Depth() { --gHALListenDepth; }
    } depth;
    if (slotMayOpenEgress(slot) == 0) {
        if (auto* deadline = slot->hal.deadline) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
        }
        return;
    }
    MusicTapSourceState* music = musicStateIf(slot);
    const SlotJobState& ls = slotLoopState(slot);
    const int heldPolls = music != nullptr ? music->listenHoldPolls : 0;
    if (music != nullptr) music->listenHoldPolls = 0;
    halReadCadence(slot);
    if (music != nullptr && music->liveRateHandoff != 0) {
        halStepLiveRateHandoff(slot);
        return;
    }
    if (retryPass != 0 && heldPolls != 0) {
        const int startJob = ls.job == Job::kStart ? 1 : 0;
        const int accepting = quantap_dac_deadline_egress_accepting(slot->hal.deadline);
        if (quantap_listen_hold_retry_may_run(startJob, accepting) == 0) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                    "play listen hold-end start=%d accepting=%d polls=%d", startJob, accepting, heldPolls);
            return;
        }
    }
    if (auto* path = slot->hal.path) {
        if (music != nullptr &&
            music->playFromZeroCause == quantapPlayFromZeroCauseNone &&
            quantap_tap_path_egress_hold_state(path) != 0 &&
            music->listenEgressPolls >= 12) {
            quantap_tap_path_disarm_egress_hold(path);
        }
    }
    if (quantap_sourcesink_may_program_dac(slot->facts.lockedHz) == 0) {
        if (auto* deadline = slot->hal.deadline) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
        }
        if (slot->hal.unit != nullptr) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                    "play listen wait-lock cad=%d meas=%.0f playing=%d",
                                    (int)slot->facts.cadenceMatches, slot->facts.measuredHz, (int)ls.playing);
        }
        return;
    }
    if (slot->facts.cadenceMatches == 0 &&
        quantap_tap_cadence_window_matches_wanted(slot->facts.measuredHz, ls.parkHz, slot->facts.cadenceLost) != 0) {
        slot->facts.cadenceMatches = 1;
    }
    const int action = quantap_listen_action(
        slot->facts.cadenceMatches, slot->facts.cadenceLost, slot->facts.measuredHz,
        slot->hal.unit != nullptr ? 1 : 0, slot->hal.deadline != nullptr ? 1 : 0, ls.playing != 0 ? 1 : 0);
    if (quantap_http_idle_rearm_remote_renderer_now() != 0 &&
        quantap_http_idle_rearm_remote_without_local_monitor_now() != 0 &&
        (slot->hal.deadline != nullptr || slot->hal.unit != nullptr)) {
        halTeardownDACOutput(slot, true);
    }
    auto* deadline = slot->hal.deadline;
    if (deadline == nullptr) {
        if (quantap_http_idle_rearm_remote_renderer_now() != 0 && ls.playing != 0) {
            if (action == quantapListenHoldMuted || action == quantapListenHoldMutedRetry) {
                quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                        "play listen hold remote cad=%d lost=%d meas=%.0f",
                                        (int)slot->facts.cadenceMatches, (int)slot->facts.cadenceLost,
                                        slot->facts.measuredHz);
                return;
            }
            halListenGoLiveRemote(slot);
            return;
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                "play listen hold no-deadline cad=%d lost=%d meas=%.0f unit=%d",
                                (int)slot->facts.cadenceMatches, (int)slot->facts.cadenceLost,
                                slot->facts.measuredHz, slot->hal.unit != nullptr ? 1 : 0);
        return;
    }
    if (action == quantapListenHoldMuted || action == quantapListenHoldMutedRetry) {
        halListenHandleHoldMuted(slot, deadline, action, heldPolls);
        return;
    }
    if (action == quantapListenGoLiveAfterStart) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                "play listen force-live unmeasured cad=%d lost=%d meas=%.0f out=%u",
                                (int)slot->facts.cadenceMatches, (int)slot->facts.cadenceLost,
                                slot->facts.measuredHz, (unsigned)slot->hal.output);
    }
    if (quantap_source_to_sink_listen_may_prepare_transport(music != nullptr ? music->listenEgressPolls : 0) != 0) {
        halListenPrepareTransport(slot, deadline);
    }
    if (music != nullptr && music->playFromZeroCause != quantapPlayFromZeroCauseNone) {
        halRestartTrackFromZeroAfterHunt(slot);
    }
    if (slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr) {
        quantap_dsp_run_set_ingest(slot->hal.dspRun, 1);
    }
    const int dsp = slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr ? 1 : 0;
    const int packedEgress = quantap_source_to_sink_dsp_deadline_packed_egress(
        dsp, slot->hal.dspRun != nullptr ? 1 : 0, slot->hal.egressRing != nullptr ? 1 : 0);
    if (halListenWaitForEgress(slot, deadline, action, packedEgress)) {
        return;
    }
    if (halMayAcceptEgress(slot) == 0) {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                "play sleep-stop asleep=%d stopped=%d physical=%.0f egress=%.0f",
                                slot->power.asleep(),
                                slot->power.stopped(),
                                slot->hal.physicalHz,
                                halEgressRate(slot));
        return;
    }
    halListenGoLive(slot, deadline, action);
}

int slotMayOpenEgress(Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    return slot->power.blocksEgress() == 0 ? 1 : 0;
}

int halMayAcceptEgress(Slot* slot) {
    if (slotMayOpenEgress(slot) == 0) {
        return 0;
    }
    if (slot->hal.unit == nullptr || slot->hal.deadline == nullptr) {
        return 1;
    }
    if (quantap_http_idle_rearm_remote_renderer_now() != 0 &&
        quantap_http_idle_rearm_remote_without_local_monitor_now() != 0) {
        return 1;
    }
    return integerClientRateStillLags(slot, halEgressRate(slot)) == 0 ? 1 : 0;
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

void halTeardownDSP(Slot* slot, bool keepIngress) {
    halDropCompare(slot);
    slot->hal.dspHoldDelay = -1;
    slot->hal.dspDryHoldDelay = -1;
    if (slot->hal.dspRun != nullptr) {
        auto* run = slot->hal.dspRun;
        {
            // Clear pointer under lock so chrome drain's retain/destroy stays ordered.
            std::lock_guard<std::mutex> lock(gTapPathMu);
            slot->hal.dspRun = nullptr;
            slot->hal.dspRunID = 0;
        }
        halUnpublishFileDSPRun(run);
        quantap_dsp_run_request_stop(run);
        quantap_dsp_run_join(run);
        quantap_dsp_run_destroy(run);
    }
    if (slot->hal.dspGraph != nullptr) {
        QuantapDSPLiveGraph* deadGraph = nullptr;
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            deadGraph = slot->hal.dspGraph;
            slot->hal.dspGraph = nullptr;
        }
        quantap_timing_set_dsp_graph(nullptr);
        quantap_dsp_live_graph_destroy(deadGraph);
    }
    halDetachTone(slot->hal.dspTone);
    if (!keepIngress) {
        QuantapPCMRing* deadIngress = nullptr;
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            if (slot->hal.ingressRing != nullptr && slot->hal.ingressRing != slot->hal.egressRing) {
                deadIngress = slot->hal.ingressRing;
                slot->hal.ingressRing = nullptr;
            }
        }
        if (deadIngress != nullptr) {
            quantap_pcm_ring_storage_destroy(deadIngress);
        }
    }
    slot->hal.dspParkHz = 0;
    slot->hal.dspMultiplier = 0;
    slot->hal.dspEmitBits = 0;
    slot->hal.dspRingBpf = 0;
}

int halDSPNeedsConfigure(const Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    // Tear down any active dsp_run when DSP is turned off so hop-0 egress and the DSP feeder never run concurrently.
    if (slot->settings.dspOn == 0) {
        return slot->hal.dspRun != nullptr ? 1 : 0;
    }
    if (slot->hal.dspRun == nullptr) {
        return 1;
    }
    const int wantL = appliedMultiplier(slot);
    if (slot->hal.dspMultiplier != wantL) {
        return 1;
    }
    const DSPWidths widths = dspWidths(slot);
    if (slot->hal.dspEmitBits != widths.emitBits || slot->hal.dspRingBpf != widths.ringBpf) {
        return 1;
    }
    const double park = slotLoopState(slot).parkHz >= quantap_pcm_min_rate() ? slotLoopState(slot).parkHz : 0;
    if (!(slot->hal.dspParkHz >= quantap_pcm_min_rate()) ||
        quantap_hal_rate_matches(slot->hal.dspParkHz, park) == 0) {
        return 1;
    }
    const QuantapLivePipelineKernelSnap want = wantedDSPKernelSnap(slot);
    if (slot->hal.dspGraph != nullptr) {
        QuantapDSPLiveGraphInfo info{};
        quantap_dsp_live_graph_read(slot->hal.dspGraph, &info);
        if (quantap_live_pipeline_matches_kernels(&info.snap, &want) == 0) {
            return 1;
        }
    }
    return 0;
}

void halPublishDSPMixRate(Slot* slot) {
    if (slot == nullptr || slot->settings.dspOn == 0 || slot->hal.dspRun == nullptr) {
        return;
    }
    const int mult = slot->hal.dspMultiplier > 1
                         ? slot->hal.dspMultiplier
                         : appliedMultiplier(slot);
    const double publishHz = quantap_sourcesink_dsp_publish_rate_hz(slotLoopState(slot).parkHz);
    quantap_dsp_run_publish_rate(
        slot->hal.dspRun, publishHz, nullptr, 0, nullptr);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "play dsp-publish hz=%.0f mult=%d", publishHz, mult);
}

// One order for every DSP run (re)start (`kind` from quantap_sourcesink_dsp_feed_restart_kind).
static int halRestartDSPFeed(Slot* slot, int kind);

int halConfigureDSP(Slot* slot) {
    static std::mutex configureMu;
    std::lock_guard<std::mutex> lock(configureMu);
    if (slot == nullptr) {
        return 0;
    }
    if (slot->settings.dspOn == 0) {
        if (slot->hal.dspRun == nullptr) {
            return 1;
        }
        const int wasMixL = slot->hal.dspMultiplier > 1 ? 1 : 0;
        if (slot->hal.deadline != nullptr) {
            quantap_dac_deadline_set_egress_accepting(
                slot->hal.deadline, 0);
        }
        testInterleave(kConfigureOffWiped);
        // TAP may write the ingress ring until the next publish: keep it (freed in halRelease).
        halTeardownDSP(slot, true);
        slot->hal.dspMixLTeardown = wasMixL;
        halPublish(slot);
        (void)halEgressNewGeneration(slot, "dsp-off"); // after the join: no old block can land
        halPrepare(slot);
        slot->hal.dspMixLTeardown = 0;
        const SlotJobState& ls = slotLoopState(slot);
        const int offStart = ls.job == Job::kStart ? 1 : 0;
        if (quantap_sourcesink_live_rate_handoff_defer(ls.playing, 1, offStart) != 0) {
            halBeginLiveRateHandoff(slot);
            return 1;
        }
        if (halRetargetAU(slot) != 0) {
            return 0;
        }
        halReopenEgress(slot);
        logSourceToSinkSettings(
            "configure-off",
            slot,
            slot->settings.multiplier,
            appliedMultiplier(slot),
            0,
            0,
            0,
            0,
            slot->dspKernelStaged,
            -1,
            -1,
            nullptr,
            -1.0,
            -1,
            -1,
            -1,
            -1,
            -1,
            wasMixL);
        return 1;
    }
    const SlotJobState& ls = slotLoopState(slot);
    const double egress = quantap_sourcesink_open_client_hz(
        0,
        quantap_sourcesink_locked_egress_hz(
            slot->facts.lockedHz >= quantap_pcm_min_rate() ? slot->facts.lockedHz : ls.parkHz,
            slot->settings.dspOn,
            appliedMultiplier(slot)));
    const double current = slot->hal.physicalHz >= quantap_pcm_min_rate() ? slot->hal.physicalHz : slot->hal.clientHz;
    const int startJob = ls.job == Job::kStart ? 1 : 0;
    const int keepAU = quantap_sourcesink_dsp_feed_keeps_au(
        dspRebuildKeepsAU(slot, wantedDSPKernelSnap(slot).multiplier, dspWidths(slot)) ? 1 : 0,
        startJob,
        slot->hal.unitRunning,
        quantap_sourcesink_live_rate_handoff_should_set_nominal(current, egress) == 0 ? 1 : 0);
    return halRestartDSPFeed(slot, quantap_sourcesink_dsp_feed_restart_kind(slot->hal.dspRun != nullptr ? 1 : 0, keepAU,
                                                                            ls.playing, startJob));
}

static QuantapDSPRun* halAssembleAndStartDSPRun(
    Slot* slot,
    const QuantapLivePipelineKernelSnap& snap,
    const DSPWidths& widths) {
    const double parkHz = slotLoopState(slot).parkHz;
    const int dither = widths.emitBits < 32 ? quantap_dsp_last_stage_dither(snap.multiplier) : quantapDitherModeTruncate;
    const double limitDb = liveCeilingDb(slot);
    slot->hal.dspTone = quantap_tone_eq_create(parkHz, 1);
    halAttachTone(slot->hal.dspTone, parkHz);
    QuantapDSPLiveGraph* graph = nullptr;
    if (quantap_dsp_live_open(&snap, slot->hal.dspTone, parkHz, dither, 1, limitDb, 1, &graph) == 0 ||
        graph == nullptr) {
        halDetachTone(slot->hal.dspTone);
        logSourceToSinkSettings(
            "configure-fail", slot, slot->settings.multiplier, appliedMultiplier(slot),
            0, 0, 0, 4, slot->dspKernelStaged);
        return nullptr;
    }
    storeHALPointer(slot, &HAL::dspGraph, graph);
    quantap_timing_set_dsp_graph(graph);
    QuantapPCMRing* ingressRing = ensureHALRing(slot, &HAL::ingressRing);
    if (ingressRing == nullptr) {
        storeHALPointer(slot, &HAL::dspGraph, static_cast<QuantapDSPLiveGraph*>(nullptr));
        quantap_timing_set_dsp_graph(nullptr);
        quantap_dsp_live_graph_destroy(graph);
        halDetachTone(slot->hal.dspTone);
        return nullptr;
    }
    QuantapDSPRun* run = quantap_dsp_run_create();
    if (run == nullptr) {
        storeHALPointer(slot, &HAL::dspGraph, static_cast<QuantapDSPLiveGraph*>(nullptr));
        quantap_timing_set_dsp_graph(nullptr);
        quantap_dsp_live_graph_destroy(graph);
        halDetachTone(slot->hal.dspTone);
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        slot->hal.dspRun = run;
        slot->hal.dspRunID = run != nullptr ? nextHALObjectID() : 0;
    }
    halPublishFileDSPRun(run);
    quantap_dsp_run_set_bits(run, quantap_dsp_live_emit_bits(0, widths.emitBits));
    quantap_dsp_run_set_dither(run, dither);
    const int egressCeiling =
        quantap_sourcesink_dsp_egress_ring_ceiling_bytes(snap.multiplier, widths.ringBpf, snap.blockFrames, parkHz);
    quantap_dsp_run_set_transport(run, widths.ringBpf, egressCeiling);
    slot->hal.dspParkHz = parkHz;
    slot->hal.dspMultiplier = snap.multiplier;
    slot->hal.dspEmitBits = widths.emitBits;
    slot->hal.dspRingBpf = widths.ringBpf;
    slot->hal.dspHoldDelay = -1;
    slot->hal.dspDryHoldDelay = -1;
    halApplyLiveRunCommands(slot);
    quantap_dsp_run_start(
        run,
        quantap_dsp_live_graph_block(graph),
        quantap_pcm_ring_storage_raw(ingressRing),
        quantap_pcm_ring_storage_raw(slot->hal.egressRing));
    quantap_dsp_run_set_egress_gen(run, quantap_tap_path_generation(slot->hal.path));
    const int ingressLead = quantap_dsp_run_ingress_preroll_frames(parkHz);
    quantap_dsp_run_set_egress_lead(run, ingressLead);
    if (slot->hal.ingressRing != nullptr) {
        const int floorBytes = quantap_ring_consumer_floor_frames(ingressLead, snap.blockFrames) * 8;
        quantap_pcm_ring_set_consumer_floor(slot->hal.ingressRing, floorBytes);
    }
    quantap_dsp_run_set_ingest(run, 0);
    return run;
}

static int halRestartDSPFeed(Slot* slot, int kind) {
    const SlotJobState& ls = slotLoopState(slot);
    const QuantapLivePipelineKernelSnap snap = wantedDSPKernelSnap(slot);
    const DSPWidths widths = dspWidths(slot);
    if (slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
    }
    if (slot->hal.dspRun != nullptr) {
        halTeardownDSP(slot, true);
    }
    QuantapDSPRun* run = halAssembleAndStartDSPRun(slot, snap, widths);
    if (run == nullptr) {
        return 0;
    }
    halPublishDSPMixRate(slot);
    logSourceToSinkSettings(
        "configure", slot, slot->settings.multiplier, appliedMultiplier(slot),
        0, 0, 1, 0, slot->dspKernelStaged, -1, -1, nullptr, -1.0,
        snap.blockFrames, snap.blockFrames * snap.multiplier, widths.ringBpf, widths.emitBits,
        quantap_dsp_run_ingress_preroll_frames(ls.parkHz));
    testInterleave(kConfigureOnAssembled);
    halPublish(slot);
    (void)halEgressNewGeneration(slot, "dsp-feed");
    if (quantap_sourcesink_may_program_dac(slot->facts.lockedHz) == 0) {
        quantap_dsp_run_set_ingest(
            run, quantap_sourcesink_dsp_feed_ingest_on(ls.playing, ls.job == Job::kStart ? 1 : 0));
        return 1;
    }
    if (kind == quantapDSPFeedLiveHandoff) {
        halBeginLiveRateHandoff(slot);
        return 1;
    }
    if (kind == quantapDSPFeedKeepAU) {
        halPrepare(slot);
    } else if (halRetargetAU(slot) != 0) {
        return 0;
    }
    quantap_dsp_run_set_ingest(run, quantap_sourcesink_dsp_feed_ingest_on(ls.playing, ls.job == Job::kStart ? 1 : 0));
    halReopenEgress(slot);
    if (kind != quantapDSPFeedFresh) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP,
                                "play dsp-swap au=%s park=%.0f L=%d emit=%d bpf=%d taps=%d playing=%d",
                                kind == quantapDSPFeedKeepAU ? "kept" : "restart",
                                ls.parkHz, snap.multiplier, widths.emitBits, widths.ringBpf,
                                snap.filterLength, ls.playing);
    }
    return 1;
}

} // namespace sourcesink
} // namespace quantap

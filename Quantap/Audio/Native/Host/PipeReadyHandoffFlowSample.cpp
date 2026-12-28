#include "PipeReadyHandoffSession.h"
#include <atomic>
#include "DACControl.h"
#include "DACDeadline.h"
#include "GridHuntListen.h"
#include "GridSessionBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPostLockCallbacks.h"
#include "MusicPostLockBridge.h"
#include "AudioDeadlinePolicy.h"
#include "EgressRateBridge.h"
#include "MixPlaybackBridge.h"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "PipeModeBridge.h"
#include "PolicyTables.h"
#include "PostLockSession.hpp"
#include "ReclockState.h"
#include "SessionExecutionPlayPath.h"
#include "TapPath.h"
#include "HostPipeDSPChromeBridge.h"
#include "HostPipeSamplePolicyBridge.h"
#include "HostPostLockInternal.hpp"
#include "KeepLeaveBridge.h"
#include "LocalDACProgramInternal.hpp"
#include "QuantapRTLog.h"
#include "SessionOrchestrationState.h"
#include "SourceToSink.h"
#include <cmath>

namespace {

using quantap::hostSession::postLockPipe;

void sampleInitialPolicy(
    QuantapPipeReadyHandoffSession* session,
    int32_t huntPhase,
    int32_t streaming,
    int32_t dacLive,
    int32_t dacExclusive,
    int32_t monitorLive) {
    QuantapPipeReadyHandoffInitialPolicyIn policyIn{};
    policyIn.huntPhase = huntPhase;
    policyIn.streaming = streaming;
    policyIn.dacLive = dacLive;
    policyIn.dacExclusive = dacExclusive;
    policyIn.monitorLive = monitorLive;
    QuantapPipeReadyHandoffInitialPolicyOut policyOut{};
    quantap_pipe_ready_handoff_initial_policy_fill(&policyIn, &policyOut);
    session->present = policyOut.present;
    session->holdsReadyUnmute = policyOut.holdsReadyUnmute;
}

void overlayPipeTarget(QuantapPipeReadyHandoffSession* session, const QuantapSessionExecutionPlayBindings& path) {
    if (path.packRing == nullptr) {
        return;
    }
    const QuantapPCMRingFormat pack = quantap_pcm_ring_load_format(path.packRing);
    if (pack.sampleRate >= quantap_pcm_min_rate()) {
        session->targetHz = pack.sampleRate;
        session->targetBits = pack.bitDepth;
        session->targetChannels = pack.channels;
    }
}

} // namespace

extern "C" {

void quantap_pipe_ready_handoff_sample_fill(
    void* ctx, QuantapPipeReadyHandoffSession* session, int32_t firstFill) {
    if (session == nullptr) {
        return;
    }
    QuantapSessionExecutionPlayBindings path{};
    const int havePath = quantap_play_path_copy(&path);
    const int32_t huntPhase = havePath != 0 ? path.sessionHuntPhase : quantap_pipe_source_bound_phase();
    const int32_t streaming = havePath != 0 ? path.isStreaming : 0;
    if (firstFill != 0) {
        int32_t dacLive = 0;
        int32_t dacExclusive = 0;
        int32_t monitorLive = 0;
        overlayPipeTarget(session, path);
        if (quantap_host_session_bound(ctx) != 0) {
            QuantapHostPostLockDACSense sense{};
            const QuantapHostPostLockPipe pipe =
                postLockPipe(session->targetHz, session->targetBits, session->targetChannels);
            quantap_host_post_lock_sense_dac(ctx, &pipe, &sense);
            dacLive = sense.localDACLive;
            dacExclusive = sense.localDACMode;
            monitorLive = sense.monitorLive;
        }
        sampleInitialPolicy(session, huntPhase, streaming, dacLive, dacExclusive, monitorLive);
        session->scrubPending = quantap_session_orch_scrub_seek_pending();
        session->streaming = streaming;
        session->localDACMode = dacExclusive;
        session->dacLive = dacLive;
    }
    if (havePath != 0) {
        overlayPipeTarget(session, path);
    }
    session->huntPhase = huntPhase;
}

} // extern "C"

namespace {

int needsDACWait(const QuantapPipeReadyHandoffSession* session) {
    const int live = (session->localDACMode != 0 || session->dacLive != 0) ? 1 : 0;
    return (live != 0 && session->targetHz >= quantap_pcm_min_rate()) ? 1 : 0;
}

int blockedAfterReenter(const QuantapPipeReadyHandoffSession* session) {
    if (session->gateOpen == 0) return 1;
    return quantap_pipe_mode_may_restore_playback_after_ready(0, session->scrubPending) == 0 ? 1
                                                                                             : 0;
}

bool shouldSkipDACFailClose(double targetHz) {
    QuantapSourceToSinkDACChrome chrome{};
    if (quantap_source_to_sink_copy_dac_chrome(&chrome) == 0) {
        return false;
    }
    return quantap_pipe_ready_dac_fail_leaves_live(
               chrome.egressAccepting,
               quantap_source_to_sink_live_handoff_idle(),
               targetHz,
               chrome.clientHz) != 0;
}

} // namespace

// Wipes hunt egress rings and resets preroll; never restarts Music (only post-lock hunt seek does).
static int quantap_pipe_ready_play_zero(QuantapPipeReadyHandoffSession* session) {
    QuantapSessionExecutionPlayBindings path{};
    if (session == nullptr || quantap_play_path_copy(&path) == 0) {
        return 0;
    }
    quantap_session_execution_wipe_hunt_egress_rings(&path);
    if (path.deadline != nullptr) {
        quantap_dac_deadline_reset_preroll(path.deadline);
    }
    session->playZeroDone = 1;
    return 1;
}

namespace {

std::atomic<float> gRestoreGain{1.f};
thread_local const QuantapRestoreFacts* gPresampledRestore = nullptr;
thread_local int32_t* gPresampledDidRestore = nullptr;

void loadRestoreFacts(void* ctx, int32_t held, QuantapRestoreFacts* out) {
    if (gPresampledRestore != nullptr) {
        *out = *gPresampledRestore;
        QuantapSessionExecutionPlayBindings path{};
        out->huntPhase = quantap_play_path_copy(&path) != 0 ? path.sessionHuntPhase : quantap_pipe_source_bound_phase();
        out->held = held;
        return;
    }
    out->held = held;
    quantap_host_sample(ctx, quantapHostSampleRestore, out);
}

} // namespace

namespace {

int finishRestoreWithGain(int held, float gain) {
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0 || path.deadline == nullptr) {
        return -1;
    }
    quantap_dac_deadline_snap_gain(path.deadline, 0.f);
    quantap_dac_deadline_set_egress_accepting(
        path.deadline, quantap_source_to_sink_may_accept_egress());
    QuantapPCMRingFormat ring{};
    if (path.packRing != nullptr) ring = quantap_pcm_ring_load_format(path.packRing);
    const double rate = ring.sampleRate >= quantap_pcm_min_rate() ? ring.sampleRate : quantap_pcm_min_rate();
    const int cover = quantap_mix_hunt_fade_in_after_hold_frames();
    const double seconds = static_cast<double>(cover > 0 ? cover : 1) / rate;
    quantap_host_post_lock_hold(static_cast<uint64_t>(std::llround(seconds * 1e9)));
    const int frames = quantap_mix_hunt_fade_in_for_hold(held);
    quantap_dac_deadline_fade(path.deadline, gain, frames > 0 ? frames : 1);
    return 1;
}

} // namespace

int quantap_play_path_finish_restore(int held) {
    return finishRestoreWithGain(held, gRestoreGain.load(std::memory_order_acquire));
}

int quantap_restore_run_held(void* ctx, int32_t op, int32_t held) {
    const int presampled = gPresampledRestore != nullptr ? 1 : 0;
    if (quantap_host_session_bound(ctx) == 0) {
        if (presampled == 0) {
            quantap_host_perform(ctx, op);
        }
        return presampled != 0 ? 0 : -1;
    }
    QuantapRestoreFacts facts{};
    loadRestoreFacts(ctx, held, &facts);
    if (quantap_grid_session_may_program_pipe_ready_usb_now() == 0) {
        return 0;
    }
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0 || path.deadline == nullptr) {
        if (presampled == 0) {
            quantap_host_perform(ctx, op);
        }
        return presampled != 0 ? 0 : -1;
    }
    if (path.control != nullptr) {
        auto* control = static_cast<QuantapControl*>(path.control);
        (void)quantap_source_to_sink_bind_dac_control(control);
        if (quantap_control_dac_set_volume(control, &facts.volume) == 0) {
            return 0;
        }
    }
    gRestoreGain.store(facts.gain, std::memory_order_release);
    const int finished = finishRestoreWithGain(facts.held, facts.gain);
    if (finished > 0 && gPresampledDidRestore != nullptr) {
        *gPresampledDidRestore = 1;
    }
    return finished < 0 ? 0 : finished;
}

int quantap_restore_run(void* ctx, int32_t op) {
    return quantap_restore_run_held(ctx, op, 0);
}

namespace {

bool dispatchPipeReadyHandoff(void* ctx, QuantapPipeReadyHandoffSession* session, int32_t op) {
    using namespace quantap::postLockHost;
    switch (op) {
    case quantapPipeReadyHandoffHostWaitDAC:
        session->dacReady = waitDACReady(ctx, session->targetHz, session->targetBits, session->targetChannels);
        return true;
    case quantapPipeReadyHandoffHostRetryEgress: {
        QuantapSessionExecutionPlayBindings path{};
        const int dspOn = quantap_play_path_copy(&path) != 0 && path.dspUpsampling != 0;
        const int reason = dspOn != 0 ? quantapEgressReasonPipeReadyOn : quantapEgressReasonPipeReadyOff;
        if (gPresampledRestore != nullptr) {
            quantap_egress_run_presampled(
                ctx, reason, session->targetHz, session->targetBits, session->targetChannels, 0);
        } else {
            quantap_egress_run(
                ctx, reason, session->targetHz, session->targetBits, session->targetChannels, 0);
        }
        return true;
    }
    case quantapPipeReadyHandoffHostPlayZero:
        if (gPresampledRestore == nullptr) {
            quantap_host_sample(ctx, quantapHostSamplePipeReadyHandoff, session);
        }
        if (quantap_pipe_ready_play_zero(session) == 0 && gPresampledRestore == nullptr) {
            quantap_host_perform(ctx, op);
        }
        return true;
    case quantapPipeReadyHandoffHostRestore:
        if (restorePlayback(ctx, op, session->restored, session->wasHeld) >= 0) {
            session->holdsUntilLock = quantap_grid_session_holds_until_lock(session->huntPhase);
        }
        return true;
    default:
        return false;
    }
}

void execHandoffOp(
    void* ctx, QuantapPipeReadyHandoffSession* session, int32_t op, bool allowHostPerform) {
    quantap_pipe_ready_handoff_sample_fill(ctx, session, 0);
    if (dispatchPipeReadyHandoff(ctx, session, op)) {
        return;
    }
    if (quantap_pipe_ready_handoff_perform(ctx, session, op) != 0) {
        return;
    }
    if (allowHostPerform) {
        quantap_host_perform(ctx, op);
    }
}

void holdAfterLoggedBlock(
    void* ctx, QuantapPipeReadyHandoffSession* session, bool allowHostPerform) {
    if (session->holdsUntilLock != 0) {
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostSetHuntCause, allowHostPerform);
    }
    execHandoffOp(ctx, session, quantapPipeReadyHandoffHostHold, allowHostPerform);
}

void runPipeReadyHandoff(
    void* ctx, QuantapPipeReadyHandoffSession* session, bool allowHostPerform) {
    if (session->present == 0) {
        return;
    }
    if (quantap_pipe_mode_may_restore_playback_after_ready(
            session->holdsReadyUnmute, session->scrubPending) == 0) {
        if (session->scrubPending != 0) {
            session->logKind = quantapPipeReadyHandoffLogDeferred;
            execHandoffOp(ctx, session, quantapPipeReadyHandoffHostLog, allowHostPerform);
        } else {
            execHandoffOp(ctx, session, quantapPipeReadyHandoffHostHold, allowHostPerform);
        }
        return;
    }
    if (session->streaming == 0) {
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostMonitoring, allowHostPerform);
        return;
    }
    execHandoffOp(ctx, session, quantapPipeReadyHandoffHostClearHold, allowHostPerform);
    if (needsDACWait(session) == 0) {
        session->dacReady = 1;
    } else {
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostWaitDAC, allowHostPerform);
        if (session->dacReady == 0 && session->localDACMode != 0) {
            execHandoffOp(ctx, session, quantapPipeReadyHandoffHostRetryEgress, allowHostPerform);
            execHandoffOp(ctx, session, quantapPipeReadyHandoffHostWaitDAC, allowHostPerform);
        }
        if (session->dacReady == 0) {
            if (!shouldSkipDACFailClose(session->targetHz)) {
                execHandoffOp(
                    ctx, session, quantapPipeReadyHandoffHostSetMixHuntWait, allowHostPerform);
                execHandoffOp(ctx, session, quantapPipeReadyHandoffHostHold, allowHostPerform);
                session->logKind = quantapPipeReadyHandoffLogDACNotRendering;
                execHandoffOp(ctx, session, quantapPipeReadyHandoffHostLog, allowHostPerform);
            }
            return;
        }
    }
    session->reenterKind = quantapPipeReadyHandoffReenterPlayZero;
    execHandoffOp(ctx, session, quantapPipeReadyHandoffHostReenter, allowHostPerform);
    if (blockedAfterReenter(session) != 0) {
        session->logKind = quantapPipeReadyHandoffLogPlayZeroHeld;
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostLog, allowHostPerform);
        holdAfterLoggedBlock(ctx, session, allowHostPerform);
        return;
    }
    execHandoffOp(ctx, session, quantapPipeReadyHandoffHostPlayZero, allowHostPerform);
    if (quantap_pipe_mode_may_open(session->dacReady, session->playZeroDone) == 0) {
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostSetMixHuntWait, allowHostPerform);
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostHold, allowHostPerform);
        session->logKind = quantapPipeReadyHandoffLogFlushIncomplete;
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostLog, allowHostPerform);
        return;
    }
    session->reenterKind = quantapPipeReadyHandoffReenterUnmute;
    execHandoffOp(ctx, session, quantapPipeReadyHandoffHostReenter, allowHostPerform);
    if (blockedAfterReenter(session) != 0) {
        session->logKind = quantapPipeReadyHandoffLogUnmuteHeld;
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostLog, allowHostPerform);
        holdAfterLoggedBlock(ctx, session, allowHostPerform);
        return;
    }
    switch (quantap_music_post_lock_handoff_unmute_gate(session->huntPhase, 0)) {
    case quantapMusicPostLockHandoffApplyTransition:
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostUnmuteApply, allowHostPerform);
        break;
    case quantapMusicPostLockHandoffSideEffectsOnly:
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostUnmuteSide, allowHostPerform);
        break;
    default:
        execHandoffOp(ctx, session, quantapPipeReadyHandoffHostHold, allowHostPerform);
        return;
    }
    execHandoffOp(ctx, session, quantapPipeReadyHandoffHostRestore, allowHostPerform);
    if (session->restored == 0) {
        holdAfterLoggedBlock(ctx, session, allowHostPerform);
    }
}

} // namespace

void quantap_pipe_ready_handoff_flow(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    QuantapPipeReadyHandoffSession session = {};
    quantap_host_sample(ctx, quantapHostSamplePipeReadyHandoff, &session);
    runPipeReadyHandoff(ctx, &session, true);
    quantap_host_sample(ctx, quantapHostSamplePipeReadyHandoff, &session);
}

void quantap_pipe_ready_handoff_flow_presampled(
    void* ctx,
    QuantapPipeReadyHandoffSession* session,
    const QuantapRestoreFacts* restore,
    int32_t* outRestored) {
    if (outRestored != nullptr) *outRestored = 0;
    if (ctx == nullptr || session == nullptr || restore == nullptr) {
        return;
    }
    const QuantapRestoreFacts* prevRestore = gPresampledRestore;
    int32_t* prevDidRestore = gPresampledDidRestore;
    gPresampledRestore = restore;
    gPresampledDidRestore = outRestored;
    struct RestoreGuard {
        const QuantapRestoreFacts* r;
        int32_t* d;
        ~RestoreGuard() {
            gPresampledRestore = r;
            gPresampledDidRestore = d;
        }
    } guard{prevRestore, prevDidRestore};
    runPipeReadyHandoff(ctx, session, false);
}

namespace {

void unmuteReady() {
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0) {
        return;
    }
    auto* box = static_cast<QuantapReclockBox*>(path.reclockBox);
    if (box != nullptr) {
        const uint64_t generation = quantap_reclock_box_generation(box);
        quantap_reclock_box_mark_unchecked(box, generation);
    }
    quantap_session_orch_set_reclock_phase(quantapReclockReady);
    quantap_hunt_egress_set_pending_open(0);
}

} // namespace

extern "C" {

int quantap_pipe_ready_handoff_perform(void* ctx, QuantapPipeReadyHandoffSession* session, int32_t op) {
    if (session == nullptr) {
        return 0;
    }
    switch (op) {
    case quantapPipeReadyHandoffHostLog: {
        const char* line = quantap_pipe_ready_handoff_log_line(session->logKind);
        if (line[0] != '\0') {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "%s", line);
        }
        return 1;
    }
    case quantapPipeReadyHandoffHostHold:
        (void)quantap_play_path_hold_downstream();
        return 1;
    case quantapPipeReadyHandoffHostSetMixHuntWait:
        quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldMixHuntWait);
        return 1;
    case quantapPipeReadyHandoffHostSetHuntCause:
        quantap_session_orch_set_hold_cause(quantap_grid_mix_hunt_hold_cause(session->huntPhase));
        return 1;
    case quantapPipeReadyHandoffHostClearHold: {
        const int32_t cause = quantap_session_orch_hold_cause();
        session->wasHeld = quantap_local_dac_hold_is_holding(cause);
        quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
        return 1;
    }
    case quantapPipeReadyHandoffHostReenter: {
        QuantapSessionExecutionPlayBindings path{};
        if (quantap_play_path_copy(&path) != 0) {
            session->huntPhase = path.sessionHuntPhase;
        }
        const char* label = quantap_pipe_ready_handoff_reenter_gate_label(session->reenterKind);
        session->gateOpen = quantap_grid_session_may_program_pipe_ready_usb_now();
        if (session->gateOpen == 0 && label[0] != '\0') {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                    "%s held after await — rate unproven phase=%d streaming=%d",
                                    label,
                                    session->huntPhase,
                                    session->streaming);
        }
        session->scrubPending = quantap_session_orch_scrub_seek_pending();
        quantap_pipe_ready_handoff_reenter_sample_fill(
            session->huntPhase, &session->holdsUntilLock);
        return 1;
    }
    case quantapPipeReadyHandoffHostUnmuteApply:
        unmuteReady();
        return 1;
    case quantapPipeReadyHandoffHostUnmuteSide:
        unmuteReady();
        return 1;
    case quantapPipeReadyHandoffHostMonitoring: {
        if (quantap_host_session_bound(ctx) == 0) {
            return 0;
        }
        QuantapSessionExecutionPlayBindings path{};
        if (quantap_play_path_copy(&path) == 0 || path.deadline == nullptr) {
            return 0;
        }
        QuantapRestoreFacts facts{};
        loadRestoreFacts(ctx, 0, &facts);
        if (path.control != nullptr) {
            auto* control = static_cast<QuantapControl*>(path.control);
            (void)quantap_source_to_sink_bind_dac_control(control);
            if (quantap_control_dac_set_volume(control, &facts.volume) == 0) {
                return 0;
            }
            quantap_dac_deadline_set_egress_accepting(
                path.deadline, quantap_source_to_sink_may_accept_egress());
            if (quantap_control_dac_fade_frames(control, facts.gain, quantap_mix_hunt_fade_in_frames()) ==
                0) {
                return 0;
            }
        } else {
            quantap_dac_deadline_set_egress_accepting(
                path.deadline, quantap_source_to_sink_may_accept_egress());
            const int frames = quantap_mix_hunt_fade_in_frames();
            quantap_dac_deadline_fade(path.deadline, facts.gain, frames > 0 ? frames : 1);
        }
        return 1;
    }
    default:
        return 0;
    }
}

} // extern "C"

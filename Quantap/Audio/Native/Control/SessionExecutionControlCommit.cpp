#include "SessionExecutionControlState.h"
#include "AudioDeadlinePolicy.h"
#include "CaptureChromePaintDoor.h"
#include "DACDeadline.h"
#include "DSPMultiplierSession.h"
#include "FixedText.hpp"
#include "GridHuntApplyOrchestrator.h"
#include "GridHuntKeep.h"
#include "GridHuntListen.h"
#include "GridHuntMixExecutionDoor.h"
#include "GridSessionDoor.h"
#include "HardLeaveCommitExecution.h"
#include "HardLeaveDoor.h"
#include "HostHuntPackCallbacks.h"
#include "KeepLeaveDoor.h"
#include "MixClockControl.h"
#include "MusicFileRateDoor.h"
#include "MusicPostLockDoor.h"
#include "PCMFanoutRT.h"
#include "PolicyTables.h"
#include "PolicyTablesSourceToSink.h"
#include "QuantapRTLog.h"
#include "ReclockState.h"
#include "SessionExecutionHostRunDoor.h"
#include "SessionExecutionPlayPath.h"
#include "SessionExecutionRunContext.h"
#include "SessionExecutionRunnerRun.h"
#include "SessionOrchestrationState.h"
#include "TrackRateNotify.h"
#include "GridHuntApplyOutcomeExecutionDoor.h"
#include "GridHuntPlayExecutionDoor.h"
#include "MusicRateSeedDoor.h"
#include "PlayPathFacts.h"
#include "SessionExecutionInternal.h"
#include "TapPath.h"
#include <cstring>

namespace {

void note(const char* text) {
    if (text == nullptr || text[0] == '\0') {
        return;
    }
    if (!quantap_rt_log_allows(quantapLogAmountGeneral)) {
        return;
    }
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    record.amount = (uint8_t)quantapLogAmountGeneral;
    record.kind = (uint8_t)quantapRTLogKindNote;
    record.component = (uint32_t)quantapLogComponentHunt;
    quantap_rt_log_record_set_text(&record, text);
    (void)quantap_rt_log_push(&record);
}

} // namespace

extern "C" {

void quantap_session_execution_reopen_downstream_play_path(
    const QuantapSessionExecutionPlayBindings* bindings,
    int32_t fadeHeld,
    const char* label) {
    if (bindings == nullptr) {
        return;
    }
    const char* tag = label != nullptr && label[0] != '\0' ? label : "reopen downstream";
    if (quantap_grid_session_may_egress_proven_gate(bindings->sessionHuntPhase) == 0) {
        char line[160];
        (void)formatInto(line, "{} held after await — rate unproven", tag);
        note(line);
        quantap_session_execution_hold_downstream_play_path(bindings);
        return;
    }
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    if (bindings->fanout != nullptr) {
        quantap_fanout_start(bindings->fanout);
    }
    if (QuantapReclockBox* box = quantapSessionExecutionPlayReclockBox(bindings)) {
        (void)quantap_reclock_box_mark_unchecked(box, quantap_reclock_box_generation(box));
    }
    if (bindings->deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(bindings->deadline, 1);
        float gain = 1.f;
        int silent = 0;
        quantap_dac_deadline_gain_snapshot(
            bindings->deadline, &gain, nullptr, nullptr, &silent, nullptr);
        if (fadeHeld != 0 || silent == 0) {
            int frames = quantap_mix_hunt_fade_in_for_hold(fadeHeld != 0);
            if (frames < 1) {
                frames = 1;
            }
            quantap_dac_deadline_fade(bindings->deadline, gain, frames);
        } else {
            quantap_dac_deadline_snap_gain(bindings->deadline, gain);
        }
    }
}

void quantap_session_execution_apply_keep_notify_control(
    QuantapSessionExecutionKeepNotifyState* state,
    const QuantapSessionExecutionPlayBindings* bindings) {
    if (state == nullptr) {
        return;
    }
    quantap_session_execution_commit_keep_notify_session_stamps(state);
    if (state->holdDownstreamPlayPath != 0) {
        quantap_session_execution_hold_downstream_play_path(bindings);
    }
    if (state->reopenDownstreamAfterOpen != 0) {
        const char* label = state->reopenDownstreamLabelStale != 0 ? "stale wrongHz drop"
                                                                   : "hunt-identity keep";
        const int owns =
            bindings != nullptr ? quantap_grid_session_owns_lock_rate(bindings->sessionHuntPhase)
                                : 0;
        const int accepting = bindings != nullptr ? bindings->egressAccepting : 0;
        const int ingest = bindings != nullptr ? bindings->ingestEnabled : 0;
        const int holdWait = bindings != nullptr ? bindings->holdMixHuntWait : 0;
        const int holdProve = bindings != nullptr ? bindings->holdKeepProve : 0;
        if (quantap_keep_notify_should_reopen_swift_downstream_after_open_egress(
                quantap_audio_hunt_egress_gated(),
                owns,
                holdWait,
                holdProve,
                accepting,
                ingest) != 0) {
            quantap_session_execution_reopen_downstream_play_path(bindings, 0, label);
        }
    }
    if (state->reopenDownstreamAfterHuntGate != 0) {
        quantap_session_execution_reopen_downstream_play_path(
            bindings, state->reopenDownstreamFadeHeld, "keep release accepting");
    }
    quantap_session_keep_notify_state_init(state);
}

void quantap_session_execution_apply_hard_leave_control(
    QuantapSessionExecutionHardLeaveState* state) {
    if (state != nullptr) {
        quantap_session_hard_leave_state_init(state);
    }
}

void quantap_session_execution_apply_play_exec_control(
    QuantapSessionExecutionPlayExecState* state,
    const QuantapSessionExecutionPlayBindings* bindings) {
    if (state == nullptr) {
        return;
    }
    quantap_session_execution_commit_play_exec_session_stamps(state);
    if (state->logPlayFormat != 0) {
        char line[96];
        const double hz = state->rememberMusicHz >= quantap_pcm_min_rate()
                              ? state->rememberMusicHz
                              : (bindings != nullptr ? bindings->lockedHz : 0);
        (void)formatInto(line, "Grid hunt locked {:.0f} Hz / {}-bit", hz, (int)state->rememberMusicBits);
        note(line);
    }
    if (state->walkRelockHz >= quantap_pcm_min_rate()) {
        QuantapHardLeaveState leave{};
        quantap_session_orch_hard_leave_copy(&leave);
        int32_t logSame = 0;
        (void)quantap_hard_leave_orchestrate_walk_relock(&leave, state->walkRelockHz, &logSame);
        quantap_session_orch_hard_leave_store(&leave);
    }
    if (state->rememberMusicHz >= quantap_pcm_min_rate() && state->rememberMusicBits > 0) {
        void* hostCtx = bindings != nullptr
                            ? (bindings->hostSession != nullptr ? bindings->hostSession : bindings->ctx)
                            : nullptr;
        if (hostCtx != nullptr) {
            quantap_dsp_multiplier_apply(
                hostCtx,
                state->rememberMusicHz,
                (int)state->rememberMusicBits,
                2,
                quantap_sourcesink_execution_is_playing(
                    bindings != nullptr ? bindings->isStreaming : 0) == 0
                    ? 1
                    : 0);
        }
        const double originHz = state->rememberMusicHz >= quantap_pcm_min_rate()
                                    ? state->rememberMusicHz
                                    : (bindings != nullptr ? bindings->lockedHz : 0);
        quantap_session_orch_set_source_rate_origin(1, quantap_music_lock_rate_origin(originHz));
    }
    quantap_session_play_exec_state_init(state);
}

void quantap_session_execution_apply_prove_control(
    QuantapSessionExecutionProveState* state,
    const QuantapSessionExecutionPlayBindings* bindings) {
    if (state == nullptr) {
        return;
    }
    quantap_session_execution_commit_prove_session_stamps(state);
    if (state->publishHuntSensors > 0) {
        quantap_play_path_publish_hunt_sensors();
        if (bindings != nullptr && bindings->publishHuntSensors != nullptr) {
            bindings->publishHuntSensors(bindings->engineCtx);
        }
    }
    if (state->keepNotify.holdDownstreamPlayPath != 0 ||
        state->keepNotify.reopenDownstreamAfterOpen != 0 ||
        state->keepNotify.reopenDownstreamAfterHuntGate != 0 ||
        state->keepNotify.clearMixHuntWaitHold != 0) {
        quantap_session_execution_apply_keep_notify_control(&state->keepNotify, bindings);
    }
    quantap_session_prove_state_init(state);
}

} // extern "C"

namespace {

constexpr int32_t kUnset = -1;

void proveCommitUnsetField(int32_t value, void (*setter)(int32_t)) {
    if (value >= 0) {
        setter(value);
    }
}

} // namespace

extern "C" {

void quantap_session_play_exec_state_init(QuantapSessionExecutionPlayExecState* state) {
    if (state == nullptr) {
        return;
    }
    *state = QuantapSessionExecutionPlayExecState{};
    state->gridHuntPhaseCode = kUnset;
    state->lockedHz = -1.0;
    state->mixLocalDACHoldCauseCode = kUnset;
    state->reclockPhaseCode = kUnset;
    state->walkRelockHz = -1.0;
    state->rememberMusicHz = -1.0;
    state->rememberMusicBits = kUnset;
    state->musicLockAction = kUnset;
}

void quantap_session_execution_commit_play_exec_session_stamps(
    const QuantapSessionExecutionPlayExecState* state) {
    if (state == nullptr) {
        return;
    }
    const int hasPhase = state->gridHuntPhaseCode >= 0 ? 1 : 0;
    const int hasLocked = state->lockedHz >= 0.0 ? 1 : 0;
    if (hasPhase != 0 || hasLocked != 0) {
        quantap_pipe_source_snapshot_publish_fields(
            hasPhase, state->gridHuntPhaseCode, hasLocked, state->lockedHz);
    }
    if (state->mixLocalDACHoldCauseCode >= 0) {
        quantap_session_orch_set_hold_cause(state->mixLocalDACHoldCauseCode);
    }
    if (state->reclockPhaseCode >= 0) {
        quantap_session_orch_set_reclock_phase(state->reclockPhaseCode);
    }
    if (state->sessionPreparing != 0) {
        quantap_session_orch_set_session_phase(quantapMixFollowSessionPreparing);
    }
}

void quantap_session_prove_state_init(QuantapSessionExecutionProveState* state) {
    if (state == nullptr) {
        return;
    }
    std::memset(state, 0, sizeof(*state));
    state->gridProveStateCode = kUnset;
    state->gridProveKindCode = kUnset;
    state->tapGridProve = kUnset;
    state->tapSoftFeed = kUnset;
    state->gaplessPreFence = kUnset;
    state->scrubFreshWindow = kUnset;
    state->scrubSeekPending = kUnset;
    state->mixLocalDACHoldCauseCode = kUnset;
    state->gridProveMaskEvent = kUnset;
    state->publishHuntSensors = kUnset;
    state->keepNotify.deferPendingOpen = kUnset;
}

void quantap_session_execution_commit_prove_session_stamps(
    const QuantapSessionExecutionProveState* state) {
    if (state == nullptr) {
        return;
    }
    proveCommitUnsetField(state->gridProveStateCode, quantap_session_orch_set_prove_state);
    proveCommitUnsetField(state->gridProveKindCode, quantap_session_orch_set_prove_kind);
    proveCommitUnsetField(state->gaplessPreFence, quantap_session_orch_set_gapless_pre_fence);
    proveCommitUnsetField(state->scrubFreshWindow, quantap_session_orch_set_scrub_fresh_window);
    proveCommitUnsetField(state->scrubSeekPending, quantap_session_orch_set_scrub_seek_pending);
    proveCommitUnsetField(state->mixLocalDACHoldCauseCode, quantap_session_orch_set_hold_cause);
}

void quantap_session_keep_notify_state_init(QuantapSessionExecutionKeepNotifyState* state) {
    if (state == nullptr) {
        return;
    }
    std::memset(state, 0, sizeof(*state));
    state->deferPendingOpen = kUnset;
}

void quantap_session_execution_commit_keep_notify_session_stamps(
    const QuantapSessionExecutionKeepNotifyState* state) {
    if (state == nullptr) {
        return;
    }
    if (state->clearMixHuntWaitHold != 0) {
        quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    }
    if (state->deferPendingOpen >= 0) {
        quantap_hunt_egress_set_pending_open(state->deferPendingOpen != 0 ? 1 : 0);
    }
    if (state->setKeepEgressPending != 0) {
        quantap_hunt_egress_set_pending_open(1);
    }
    if (state->clearKeepEgressPending != 0) {
        quantap_hunt_egress_set_pending_open(0);
    }
    if (state->clearPreserveLockPending != 0) {
        quantap_hunt_egress_set_preserve_lock_pending(0);
    }
}

void quantap_session_execution_keep_notify_apply_open_egress(
    QuantapSessionExecutionKeepNotifyState* outState) {
    if (outState != nullptr) {
        *outState = QuantapSessionExecutionKeepNotifyState{};
        outState->deferPendingOpen = kUnset;
        outState->clearKeepEgressPending = 1;
    }
}

void quantap_session_execution_apply_stale_wrong_hz_open_egress(
    const QuantapSessionExecutionPlayBindings* bindings,
    QuantapSessionExecutionKeepNotifyState* outState) {
    if (quantap_audio_hunt_egress_gated() == 0) {
        return;
    }
    quantap_session_execution_keep_notify_apply_open_egress(outState);
    quantap_session_execution_apply_keep_notify_control(outState, bindings);
}

void quantap_session_execution_reopen_downstream_after_proven_gate(
    const QuantapSessionExecutionPlayBindings* bindings,
    int32_t fadeHeld,
    QuantapSessionExecutionKeepNotifyState* outState) {
    if (outState != nullptr) {
        *outState = QuantapSessionExecutionKeepNotifyState{};
        outState->deferPendingOpen = kUnset;
        outState->reopenDownstreamAfterHuntGate = 1;
        outState->reopenDownstreamFadeHeld = fadeHeld != 0 ? 1 : 0;
    }
    quantap_session_execution_apply_keep_notify_control(outState, bindings);
}

void quantap_session_execution_hal_grid_hunt_apply_wake(
    int32_t op,
    const QuantapSessionExecutionRunContext* run_ctx) {
    if (run_ctx == nullptr) {
        return;
    }
    if (op == quantapGridHuntApplyWakeOpTickHardLeave) {
        QuantapHardLeaveState state{};
        quantap_session_orch_hard_leave_copy(&state);
        int32_t next = 0;
        (void)quantap_hard_leave_orchestrate_tick(&state, &next);
        quantap_session_orch_hard_leave_store(&state);
    }
}

void quantap_session_hard_leave_state_init(QuantapSessionExecutionHardLeaveState* state) {
    if (state == nullptr) {
        return;
    }
    quantap_hard_leave_state_zero(&state->state);
    state->armReasonCode = 0;
    state->armLogEpoch = 0;
    state->commitWalkRequested = 0;
    state->keepProveArmPosted = 0;
    state->keepProveApplyArm = QuantapKeepProveApply{};
}

void quantap_session_pipe_mode_step_effect_init(QuantapSessionExecutionPipeModeStepEffect* effect) {
    if (effect == nullptr) {
        return;
    }
    std::memset(effect, 0, sizeof(*effect));
    effect->pendingStep = kUnset;
    effect->pendingPoint = kUnset;
}

int32_t quantap_session_pipe_mode_step_effect_has_pending_work(
    const QuantapSessionExecutionPipeModeStepEffect* effect) {
    if (effect == nullptr) {
        return 0;
    }
    return effect->pendingStep >= 0 ? 1 : 0;
}

int32_t quantap_session_pipe_mode_step_effect_resolve_point(
    const QuantapSessionExecutionPipeModeStepEffect* effect) {
    if (effect == nullptr || effect->pendingPoint < 0) {
        return 0;
    }
    return effect->pendingPoint;
}

void quantap_session_hunt_step_gate_state_init(QuantapHardLeaveCommitGateState* state) {
    if (state == nullptr) {
        return;
    }
    std::memset(state, 0, sizeof(*state));
}

void quantap_session_execution_commit_hunt_step_gate_session(
    const QuantapSessionExecutionHuntStepGateState* state) {
    quantap_hunt_egress_set_pending_open(0);
    quantap_hunt_egress_set_preserve_lock_pending(0);
    if (state == nullptr) {
        return;
    }
    if (state->holdCauseCode != 0) {
        quantap_session_orch_set_hold_cause(state->holdCauseCode);
    }
    if (state->reclockPhaseCode != 0) {
        quantap_session_orch_set_reclock_phase(state->reclockPhaseCode);
    }
    if (state->leaveLockRate != 0) {
        quantap_pipe_source_snapshot_leave_lock_rate();
        quantap_session_orch_clear_source_rate_origin();
    }
    if (state->sessionPreparing != 0) {
        quantap_session_orch_set_session_phase(quantapMixFollowSessionPreparing);
    }
}

} // extern "C"

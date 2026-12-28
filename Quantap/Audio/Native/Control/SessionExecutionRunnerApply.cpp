#include "SessionExecutionRunnerRun.h"
#include "SessionExecutionRunnerRunInternal.h"
#include "MixClockControl.h"
#include "SessionExecutionControlState.h"
#include "SessionExecutionInternal.h"
#include "SessionExecutionPlayPath.h"

#include "DACDeadline.h"
#include "FixedText.hpp"
#include "GridHuntApplyOrchestrator.h"
#include "GridHuntListen.h"
#include "GridProveApplyExecutionBridge.h"
#include "GridSessionBridge.h"
#include "MusicPostLockBridge.h"
#include "TrackRateNotify.h"

namespace {

void runApplyHoldTimeoutOp(
    struct QuantapGridHunt* hunt,
    const QuantapSessionExecutionPlayBindings* playBindings,
    QuantapSessionExecutionPlayExecState* playExecState) {
    const int phase = playBindings != nullptr ? playBindings->sessionHuntPhase
                                              : quantapTrackRatePhaseIdle;
    int outPhase = phase;
    int outMode = quantapGridPlayingModeProven;
    int effects[quantapGridSessionMaxEffects]{};
    (void)quantap_grid_session_transition(
        phase,
        quantapGridSessionEventHoldTimeout,
        quantapGridPlayingModeProven,
        1,
        0,
        0,
        1,
        1,
        &outPhase,
        &outMode,
        effects);
    if (hunt != nullptr) {
        quantap_grid_hunt_set_session_phase(hunt, outPhase);
    }
    if (playExecState != nullptr) {
        playExecState->gridHuntPhaseCode = outPhase;
        playExecState->mixLocalDACHoldCauseCode = quantapMusicPostLockHoldWaitExpired;
        quantap_session_execution_commit_play_exec_session_stamps(playExecState);
    }
}

void runApplyProveMaskOp(
    const QuantapGridHuntApplyOutcomeExecutionPlan* plan,
    const QuantapSessionExecutionPlayBindings* playBindings,
    QuantapSessionExecutionProveState* proveState) {
    if (playBindings == nullptr || proveState == nullptr) {
        return;
    }
    QuantapGridProveApplyExecutionPlan provePlan{};
    quantap_grid_prove_apply_execution_plan(
        playBindings->gridProveStateCode,
        playBindings->gridProveKindCode,
        plan->proveMaskEvent,
        0,
        &provePlan);
    if (provePlan.action == quantapGridProveActionNone) {
        return;
    }
    QuantapGridProveApplyRunInputs inputs{};
    inputs.gapless = provePlan.useGaplessPreFence;
    inputs.wasKeep = provePlan.releaseFromKeep;
    inputs.wasScrub = provePlan.releaseFromScrub;
    quantap_session_execution_run_grid_prove_apply(
        &provePlan, &inputs, playBindings, proveState);
}

void runApplyGateDownstreamOp(
    const QuantapGridHuntApplyOutcomeExecutionPlan* plan,
    const QuantapSessionExecutionPlayBindings* playBindings,
    QuantapSessionExecutionHuntStepGateState* huntStepGateState) {
    if (playBindings == nullptr) return;
    const char* reason =
        quantap_session_execution_hunt_step_gate_reason(plan->gateDownstreamExec);
    quantap_session_execution_apply_hunt_step_gate(
        playBindings, reason, huntStepGateState);
    if (huntStepGateState != nullptr) {
        quantap_session_hunt_step_gate_state_init(huntStepGateState);
    }
}

void runApplyOutcomeCppOp(
    struct QuantapGridHunt* hunt,
    const QuantapGridHuntApplyOutcome* outcome,
    const QuantapGridHuntApplyOutcomeExecutionPlan* plan,
    QuantapSessionExecutionSnapshot* snap,
    const QuantapSessionExecutionPlayBindings* play_bindings,
    QuantapSessionExecutionHuntStepGateState* hunt_step_gate_state,
    QuantapSessionExecutionKeepNotifyState* keep_notify_state,
    QuantapSessionExecutionPlayExecState* play_exec_state,
    QuantapSessionExecutionProveState* prove_state,
    uint64_t step_epoch,
    QuantapSessionExecutionRunContext* run_ctx,
    int32_t op) {
    switch (op) {
    case quantapGridHuntApplyOutcomeOpLogDropWrongHz:
        quantap_session_execution_log_drop_wrong_hz();
        break;
    case quantapGridHuntApplyOutcomeOpRequeueLogSkipHardLeave:
        quantap_session_execution_log_requeue_skip_hard_leave();
        break;
    case quantapGridHuntApplyOutcomeOpRequeueLog:
        quantap_session_execution_log_requeue(plan->parkJobInFlight);
        break;
    case quantapGridHuntApplyOutcomeOpSyncDecisionFields:
        if (snap != nullptr) {
            snap->hasDecisionMetrics = 1;
            snap->aliveWindows = outcome->decision.aliveWindows;
            snap->candidateHz = outcome->decision.candidateHz;
        }
        break;
    case quantapGridHuntApplyOutcomeOpGateDownstream:
        runApplyGateDownstreamOp(plan, play_bindings, hunt_step_gate_state);
        break;
    case quantapGridHuntApplyOutcomeOpTrustIdentity:
        if (snap != nullptr) {
            snap->hasIdentityTrusted = 1;
            snap->identityTrusted = 1;
        }
        break;
    case quantapGridHuntApplyOutcomeOpSetProvenBeforeJob:
        if (hunt != nullptr) {
            quantap_grid_hunt_apply_set_proven_rate(hunt, plan->provenHz);
        }
        break;
    case quantapGridHuntApplyOutcomeOpLogStepHz:
        quantap_session_execution_log_step_hz(plan->jobHz);
        break;
    case quantapGridHuntApplyOutcomeOpSetHeld:
        if (hunt != nullptr) {
            quantap_grid_hunt_apply_set_held(hunt);
        }
        break;
    case quantapGridHuntApplyOutcomeOpLogWalkHeld:
        quantap_session_execution_log_walk_held();
        break;
    case quantapGridHuntApplyOutcomeOpLogRehunt:
        quantap_session_execution_log_rehunt();
        break;
    case quantapGridHuntApplyOutcomeOpLogJobAbort:
        quantap_session_execution_log_job_abort(outcome->exec);
        break;
    case quantapGridHuntApplyOutcomeOpLogSkip:
        quantap_session_execution_log_apply_skip(
            hunt, plan->skipReason, outcome->decision.candidateHz);
        break;
    case quantapGridHuntApplyOutcomeOpOpenEgressStaleDrop:
        quantap_session_execution_apply_stale_wrong_hz_open_egress(
            play_bindings, keep_notify_state);
        break;
    case quantapGridHuntApplyOutcomeOpApplyHoldTimeout:
        runApplyHoldTimeoutOp(hunt, play_bindings, play_exec_state);
        break;
    case quantapGridHuntApplyOutcomeOpApplyProveMask:
        runApplyProveMaskOp(plan, play_bindings, prove_state);
        break;
    case quantapGridHuntApplyOutcomeOpSpawnJob:
        quantap_session_execution_apply_outcome_spawn_job(&plan->job, step_epoch, run_ctx);
        break;
    case quantapGridHuntApplyOutcomeOpSchedulePackRefresh:
        if (play_exec_state != nullptr) {
            play_exec_state->scheduleConfirmedSourcePackRefresh = 1;
        }
        break;
    case quantapGridHuntApplyOutcomeOpRequeueArmHardLeave:
        break;
    case quantapGridHuntApplyOutcomeOpArmHardLeaveStep:
        break;
    case quantapGridHuntApplyOutcomeOpCommitHardLeaveWalk:
        break;
    default:
        break;
    }
}

} // namespace

extern "C" {

int32_t quantap_session_execution_run_apply_outcome(
    struct QuantapGridHunt* hunt,
    const QuantapGridHuntApplyOutcome* outcome,
    const QuantapGridHuntApplyOutcomeExecutionPlan* plan,
    uint64_t step_epoch,
    QuantapSessionExecutionSnapshot* snap,
    const QuantapSessionExecutionPlayBindings* play_bindings,
    QuantapSessionExecutionHuntStepGateState* hunt_step_gate_state,
    QuantapSessionExecutionKeepNotifyState* keep_notify_state,
    QuantapSessionExecutionPlayExecState* play_exec_state,
    QuantapSessionExecutionProveState* prove_state,
    QuantapSessionExecutionHardLeaveState* hard_leave_state,
    QuantapSessionExecutionRunContext* run_ctx) {
    if (outcome == nullptr || plan == nullptr) {
        return quantapSessionExecRunStopped;
    }
    QuantapSessionExecutionResume* resume = run_ctx != nullptr ? run_ctx->resume : nullptr;
    int32_t index = resume != nullptr ? resume->opIndex : 0;
    if (resume != nullptr) {
        resume->yielded = 0;
    }
    while (index < plan->count) {
        const int32_t op = plan->ops[index];
        runApplyOutcomeCppOp(
            hunt,
            outcome,
            plan,
            snap,
            play_bindings,
            hunt_step_gate_state,
            keep_notify_state,
            play_exec_state,
            prove_state,
            step_epoch,
            run_ctx,
            op);
        ++index;
        if (resume != nullptr) {
            resume->opIndex = index;
        }
    }

    quantap_session_execution_apply_keep_notify_control(keep_notify_state, play_bindings);
    quantap_session_execution_apply_play_exec_control(play_exec_state, play_bindings);
    quantap_session_execution_apply_prove_control(prove_state, play_bindings);
    quantap_session_execution_apply_hard_leave_control(
        hard_leave_state);

    return quantapSessionExecRunFinished;
}

int32_t quantap_session_execution_run_keep_prove_posted(
    const QuantapKeepProvePostedExecutionPlan* plan,
    const QuantapKeepProveApply* apply,
    const QuantapSessionExecutionPlayBindings* play,
    QuantapSessionExecutionSnapshot* snap,
    QuantapSessionExecutionProveState* prove_state,
    const QuantapSessionExecutionRunContext* /*run_ctx*/) {
    if (plan == nullptr || apply == nullptr) {
        return quantapSessionExecRunStopped;
    }
    quantap_session_prove_state_init(prove_state);
    for (int32_t index = 0; index < plan->count; ++index) {
        switch (plan->ops[index]) {
        case quantapKeepProvePostedOpApplyProvenSame:
            if (play != nullptr &&
                quantap_grid_prove_mask_may_release_keep(
                    play->gridProveStateCode, play->gridProveKindCode) != 0) {
                if (prove_state != nullptr) {
                    prove_state->gridProveMaskEvent = quantapGridProveEventProvenSame;
                }
            }
            break;
        case quantapKeepProvePostedOpArmHardLeave:
            if (snap != nullptr) {
                snap->hasIdentityTrusted = 1;
                snap->identityTrusted = 1;
            }
            break;
        case quantapKeepProvePostedOpApplyDropRehunt:
            if (prove_state != nullptr) {
                prove_state->gridProveMaskEvent = quantapGridProveEventDropRehunt;
            }
            break;
        default:
            break;
        }
    }
    return quantapSessionExecRunFinished;
}

namespace {

const char* trackRatePhaseLabel(int phase) {
    switch (phase) {
    case quantapTrackRatePhaseHunting:
        return "hunting";
    case quantapTrackRatePhaseHandingOff:
        return "handingOff";
    case quantapTrackRatePhasePlaying:
        return "playing";
    case quantapTrackRatePhaseHeld:
        return "held";
    default:
        return "idle";
    }
}

} // namespace

void quantap_session_execution_log_apply_skip(
    const QuantapGridHunt* hunt,
    int32_t skip_reason,
    double hz) {
    const int phase = hunt != nullptr ? quantap_grid_hunt_session_phase(hunt) : quantapTrackRatePhaseIdle;
    const char* phaseLabel = trackRatePhaseLabel(phase);
    char buf[96];
    switch (skip_reason) {
    case quantapGridHuntApplySkipPlayLocked:
        (void)formatInto(buf, "grid-hunt play skip phase={} {:.0f} Hz", phaseLabel, hz);
        pushMixClockNote(buf);
        break;
    case quantapGridHuntApplySkipHeldLocked:
        (void)formatInto(buf, "grid-hunt held ignored — locked phase={}", phaseLabel);
        pushMixClockNote(buf);
        break;
    case quantapGridHuntApplySkipRehuntPhase:
        pushMixClockNote("grid-hunt drop → re-hunt skip handingOff");
        break;
    case quantapGridHuntApplySkipRehuntProve:
        pushMixClockNote("grid-hunt drop → re-hunt skip post-lock prove");
        break;
    default:
        break;
    }
}

static void logProveDACMixClockNote(const QuantapDACDeadline* deadline, std::format_string<double, int&> message) {
    float gain = 0.f;
    int fade_left = 0;
    quantap_dac_deadline_gain_snapshot(
        const_cast<QuantapDACDeadline*>(deadline), &gain, nullptr, nullptr, nullptr, &fade_left);
    char buf[160];
    (void)formatInto(buf, message, static_cast<double>(gain), fade_left);
    pushMixClockNote(buf);
}

void quantap_session_execution_log_prove_arm_keep_gapless(const QuantapDACDeadline* deadline) {
    logProveDACMixClockNote(
        deadline,
        "keep arm — playing through until clean IOProcs (no grid reset); DAC gain={:.3f} fadeFramesLeft={}");
}

void quantap_session_execution_log_prove_keep_release_soft(const QuantapDACDeadline* deadline) {
    logProveDACMixClockNote(
        deadline,
        "keep release — playing (same rate); DAC gain={:.3f} fadeFramesLeft={}");
}

} // extern "C"

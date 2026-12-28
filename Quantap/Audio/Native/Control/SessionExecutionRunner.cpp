#include "SessionExecutionRunnerRun.h"
#include "SessionExecutionRunnerRunInternal.h"
#include "HardLeaveCommitExecutionInternal.h"
#include "SessionExecutionControlState.h"
#include "SessionExecutionInternal.h"
#include "GridHuntJobSpawnExecutionBridge.h"
#include "GridHuntListen.h"
#include "HardLeaveCommitExecution.h"
#include "HardLeaveBridge.h"
#include "MusicPostLockBridge.h"
#include "QuantapRTLog.h"
#include "SessionExecutionHostRunBridge.h"
#include "SessionExecutionPlayPath.h"
#include "StartIngestExecutionBridge.h"
#include <cstring>
#include "DACDeadline.h"
#include "GridHuntApplyOrchestrator.h"
#include "GridHuntPlayExecutionBridge.h"
#include "GridProveApplyExecutionBridge.h"
#include "GridSessionBridge.h"
#include "KeepLeaveBridge.h"
#include "MusicRateSeedBridge.h"
#include "ReclockState.h"
#include "TrackRateNotify.h"
#include "GridHuntApplyOutcomeExecutionBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "SourceToSink.h"
#include "PipeModeBridge.h"
#include "PipeModeExecApply.h"

extern "C" {

void quantap_session_execution_run_grid_hunt_apply_wake(
    const QuantapGridHuntApplyWakePlan* plan,
    const QuantapSessionExecutionRunContext* run_ctx) {
    if (plan == nullptr || run_ctx == nullptr) {
        return;
    }
    for (int32_t index = 0; index < plan->count; ++index) {
        quantap_session_execution_hal_grid_hunt_apply_wake(plan->ops[index], run_ctx);
    }
}

void quantap_session_execution_run_hard_leave_commit(
    const QuantapHardLeaveCommitExecutionPlan* plan,
    const char* reason,
    const QuantapHardLeaveCommitBindings* bindings,
    QuantapHardLeaveCommitGateState* gateState) {
    if (plan == nullptr || reason == nullptr) {
        return;
    }
    for (int32_t index = 0; index < plan->count; ++index) {
        switch (plan->ops[index]) {
        case quantapHardLeaveCommitMute:
            quantap_hard_leave_commit_apply_mute(bindings, reason);
            break;
        case quantapHardLeaveCommitFanoutStop:
            quantap_hard_leave_commit_apply_fanout_stop(bindings);
            break;
        case quantapHardLeaveCommitWipe:
            quantap_hard_leave_commit_apply_wipe(bindings, plan->cutFrames);
            break;
        case quantapHardLeaveCommitGate:
            quantap_hard_leave_commit_apply_gate(bindings, reason, gateState);
            break;
        default:
            break;
        }
    }
}

void quantap_session_execution_run_job_spawn(
    const QuantapGridHuntJobSpawnExecutionPlan* plan,
    QuantapSessionExecutionRunContext* run_ctx) {
    if (plan == nullptr || run_ctx == nullptr) {
        return;
    }
    for (int32_t index = 0; index < plan->count; ++index) {
        switch (plan->ops[index]) {
        case quantapGridHuntJobSpawnOpSetParkInFlight:
            run_ctx->gridHuntParkJobInFlight = 1;
            quantap_session_execution_job_spawn_note_park_in_flight(run_ctx);
            break;
        default:
            break;
        }
    }
}

} // extern "C"

namespace {

void initProveState(QuantapSessionExecutionProveState* state) {
    quantap_session_prove_state_init(state);
}

struct ProveStateFlagRow {
    int32_t op;
    int32_t QuantapSessionExecutionProveState::* field;
    int32_t value;
};

constexpr ProveStateFlagRow kProveStateFlagRows[] = {
    {quantapGridProveApplyOpClearScrubFreshWindow, &QuantapSessionExecutionProveState::scrubFreshWindow, 0},
    {quantapGridProveApplyOpClearCounts, &QuantapSessionExecutionProveState::clearProveCounts, 1},
    {quantapGridProveApplyOpClearGaplessKeepPack, &QuantapSessionExecutionProveState::clearGaplessKeepPack, 1},
    {quantapGridProveApplyOpResetGridRamp, &QuantapSessionExecutionProveState::resetGridRamp, 1},
    {quantapGridProveApplyOpSetGaplessKeepPack, &QuantapSessionExecutionProveState::setGaplessKeepPack, 1},
    {quantapGridProveApplyOpResetSlidingDepthOnly, &QuantapSessionExecutionProveState::resetSlidingDepthOnly, 1},
    {quantapGridProveApplyOpTapGridProveOff, &QuantapSessionExecutionProveState::tapGridProve, 0},
    {quantapGridProveApplyOpTapSoftFeedOff, &QuantapSessionExecutionProveState::tapSoftFeed, 0},
    {quantapGridProveApplyOpClearGaplessPreFenceFlag, &QuantapSessionExecutionProveState::gaplessPreFence, 0},
    {quantapGridProveApplyOpArmKeepCounter, &QuantapSessionExecutionProveState::armKeepCounter, 1},
    {quantapGridProveApplyOpArmScrubAllowance, &QuantapSessionExecutionProveState::armScrubAllowance, 1},
    {quantapGridProveApplyOpWipeDropHoldMixHuntWait,
     &QuantapSessionExecutionProveState::mixLocalDACHoldCauseCode,
     quantapMusicPostLockHoldMixHuntWait},
    {quantapGridProveApplyOpClearScrubSeekPending, &QuantapSessionExecutionProveState::scrubSeekPending, 0},
};

void runGridProveKeepReleaseReenterGate(
    const QuantapGridProveApplyRunInputs* inputs,
    const QuantapSessionExecutionPlayBindings* play,
    QuantapSessionExecutionProveState* state) {
    if (inputs->wasKeep == 0 || play == nullptr || play->holdKeepProve == 0) {
        return;
    }
    if (quantap_grid_session_holds_egress_until_proven(play->sessionHuntPhase) != 0) {
        quantap_session_execution_log_keep_release_reenter_held();
        if (state != nullptr) {
            state->mixLocalDACHoldCauseCode = quantapMusicPostLockHoldNone;
        }
        quantap_session_execution_hold_downstream_play_path(play);
        return;
    }
    if (state != nullptr) {
        state->mixLocalDACHoldCauseCode = quantapMusicPostLockHoldNone;
    }
    quantap_session_execution_reopen_downstream_after_proven_gate(
        play, 1, state != nullptr ? &state->keepNotify : nullptr);
}

void runGridProveApplyOp(
    int32_t op,
    const QuantapGridProveApplyExecutionPlan* plan,
    const QuantapGridProveApplyRunInputs* inputs,
    const QuantapSessionExecutionPlayBindings* play,
    QuantapSessionExecutionProveState* state) {
    for (const ProveStateFlagRow& row : kProveStateFlagRows) {
        if (op == row.op) {
            if (state != nullptr) {
                state->*row.field = row.value;
            }
            return;
        }
    }
    switch (op) {
    case quantapGridProveApplyOpWipePlayPath:
        quantap_session_execution_wipe_hunt_egress_rings(play);
        break;
    case quantapGridProveApplyOpCommitStateKind:
        if (state != nullptr) {
            state->gridProveStateCode = plan->nextState;
            state->gridProveKindCode = plan->nextKind;
        }
        break;
    case quantapGridProveApplyOpTapGridProveFromShield:
        if (state != nullptr && plan != nullptr) {
            state->tapGridProve = quantap_grid_prove_mask_shields_rehunt(
                plan->nextState, plan->nextKind);
        }
        break;
    case quantapGridProveApplyOpTapSoftFeedFromGapless:
        if (state != nullptr) {
            state->tapSoftFeed = inputs->gapless;
        }
        break;
    case quantapGridProveApplyOpSetGaplessPreFence:
        if (state != nullptr) {
            state->gaplessPreFence = inputs->gapless;
        }
        break;
    case quantapGridProveApplyOpLogArmKeepGrace:
        quantap_session_execution_log_prove_arm_keep_grace();
        break;
    case quantapGridProveApplyOpLogArmScrub:
        quantap_session_execution_log_prove_arm_scrub();
        break;
    case quantapGridProveApplyOpSoftReleaseReopenEgress:
        if (quantap_keep_notify_soft_release_must_reopen(inputs->softKeep, quantap_audio_hunt_egress_gated()) != 0) {
            quantap_session_execution_keep_notify_apply_open_egress(
                state != nullptr ? &state->keepNotify : nullptr);
        }
        break;
    case quantapGridProveApplyOpWipeDropHoldDownstream:
        quantap_session_execution_hold_downstream_play_path(play);
        break;
    case quantapGridProveApplyOpLogWipeDrop:
        quantap_session_execution_log_prove_wipe_drop();
        break;
    case quantapGridProveApplyOpClearOnlyClearHold:
        if (state != nullptr && play != nullptr && play->holdKeepProve != 0) {
            state->mixLocalDACHoldCauseCode = quantapMusicPostLockHoldNone;
        }
        break;
    case quantapGridProveApplyOpLogKeepRelease:
        if (inputs->wasKeep != 0 && inputs->softKeep == 0) {
            quantap_session_execution_log_prove_keep_release();
        }
        break;
    case quantapGridProveApplyOpLogScrubSettle:
        if (inputs->wasScrub != 0) {
            quantap_session_execution_log_prove_scrub_settle();
        }
        break;
    case quantapGridProveApplyOpKeepReleaseReopenDownstream:
    case quantapGridProveApplyOpKeepReleaseClearHold:
    case quantapGridProveApplyOpKeepReleaseHoldDownstream:
        break;
    case quantapGridProveApplyOpLogArmKeepGapless:
        quantap_session_execution_log_prove_arm_keep_gapless(
            play != nullptr ? play->deadline : nullptr);
        break;
    case quantapGridProveApplyOpLogKeepReleaseSoft:
        if (inputs->wasKeep != 0 && inputs->softKeep != 0) {
            quantap_session_execution_log_prove_keep_release_soft(
                play != nullptr ? play->deadline : nullptr);
        }
        break;
    case quantapGridProveApplyOpKeepReleaseReenterGate:
        runGridProveKeepReleaseReenterGate(inputs, play, state);
        break;
    default:
        break;
    }
}

} // namespace

extern "C" {

void quantap_session_execution_run_grid_prove_apply(
    const QuantapGridProveApplyExecutionPlan* plan,
    const QuantapGridProveApplyRunInputs* inputs,
    const QuantapSessionExecutionPlayBindings* play,
    QuantapSessionExecutionProveState* proveState) {
    if (plan == nullptr || inputs == nullptr) {
        return;
    }
    initProveState(proveState);
    for (int32_t index = 0; index < plan->count; ++index) {
        runGridProveApplyOp(
            plan->ops[index], plan, inputs, play, proveState);
    }
    quantap_session_execution_apply_prove_control(proveState, play);
}

} // extern "C"

namespace {

int flatPlanAlreadyQueued(const QuantapSessionExecutionRunContext* run_ctx) {
    return run_ctx->resume != nullptr && run_ctx->resume->opIndex != 0 ? 1 : 0;
}

int32_t finishFlatPlan(const QuantapSessionExecutionRunContext* run_ctx) {
    QuantapSessionExecutionResume* resume = run_ctx->resume;
    if (resume == nullptr || resume->yielded == 0) {
        return quantapSessionExecRunFinished;
    }
    resume->opIndex = 1;
    resume->yielded = 1;
    return quantapSessionExecRunNeedsEffect;
}

using FlatPlanRunner = void (*)(
    const void* plan,
    const QuantapSessionExecutionRunContext* run_ctx);

template <typename Plan,
          void (*Run)(const Plan*, const QuantapSessionExecutionRunContext*)>
void runFlat(const void* plan, const QuantapSessionExecutionRunContext* run_ctx) {
    Run(static_cast<const Plan*>(plan), run_ctx);
}

struct FlatPlanEntry {
    int32_t kind;
    FlatPlanRunner run;
};

constexpr FlatPlanEntry kFlatPlans[] = {
    {quantapSessionExecutionPlanGridHuntApplyWake,
     runFlat<QuantapGridHuntApplyWakePlan, quantap_session_execution_run_grid_hunt_apply_wake>},
};

FlatPlanRunner flatPlanRunner(int32_t plan_kind) {
    for (const FlatPlanEntry& entry : kFlatPlans) {
        if (entry.kind == plan_kind) {
            return entry.run;
        }
    }
    return nullptr;
}

int32_t runPipeModePlan(const QuantapPipeModeExecutionPlan* plan,
                        QuantapSessionExecutionRunContext* run_ctx) {
    QuantapSessionExecutionResume* resume = run_ctx->resume;
    QuantapPipeModeExecStepSession* session = run_ctx->pipeModeSession;
    if (resume == nullptr || session == nullptr || plan == nullptr) {
        return quantapSessionExecRunStopped;
    }
    if (run_ctx->pipeModeStepEffect != nullptr) {
        quantap_session_pipe_mode_step_effect_init(run_ctx->pipeModeStepEffect);
    }
    session->wantsOn = plan->wantsOn;
    if (session->pipeModeLastAction == 0) {
        session->pipeModeLastAction = run_ctx->pipeModeLastAction;
    }
    const int32_t status = quantap_pipe_mode_exec_run_segment(
        session, &resume->opIndex, run_ctx->pipeModeStepEffect);
    run_ctx->pipeModeLastAction = session->pipeModeLastAction;
    run_ctx->isStreaming = session->isStreaming;
    if (status == quantapSessionExecRunNeedsEffect) {
        resume->yielded = 1;
    }
    return status;
}

int32_t runFlatPlan(FlatPlanRunner run, const QuantapSessionExecutionRunPayload* payload) {
    if (payload->plan == nullptr || payload->runContext == nullptr) {
        return 0;
    }
    if (flatPlanAlreadyQueued(payload->runContext) != 0) {
        return quantapSessionExecRunFinished;
    }
    run(payload->plan, payload->runContext);
    return finishFlatPlan(payload->runContext);
}

} // namespace

extern "C" {

int32_t quantap_session_execution_run(
    int32_t plan_kind,
    QuantapSessionExecutionRunPayload* payload) {
    if (payload == nullptr) {
        return 0;
    }
    if (payload->runContext != nullptr && payload->runContext->resume != nullptr) {
        payload->runContext->resume->yielded = 0;
    }
    if (FlatPlanRunner run = flatPlanRunner(plan_kind)) {
        return runFlatPlan(run, payload);
    }
    switch (plan_kind) {
    case quantapSessionExecutionPlanApplyOutcome:
        if (payload->applyOutcome == nullptr || payload->applyOutcomePlan == nullptr) {
            return 0;
        }
        return quantap_session_execution_run_apply_outcome(
            payload->hunt,
            payload->applyOutcome,
            payload->applyOutcomePlan,
            payload->stepEpoch,
            payload->snapshot,
            payload->playBindings,
            payload->huntStepGateState,
            payload->keepNotifyState,
            payload->playExecState,
            payload->proveState,
            payload->hardLeaveState,
            payload->runContext);
    case quantapSessionExecutionPlanHardLeaveCommit:
        if (payload->plan == nullptr || payload->reason == nullptr) {
            return 0;
        }
        quantap_session_execution_run_hard_leave_commit(
            static_cast<const QuantapHardLeaveCommitExecutionPlan*>(payload->plan),
            payload->reason,
            payload->playBindings,
            payload->hardLeaveGateState);
        return 1;
    case quantapSessionExecutionPlanJobSpawn:
        if (payload->plan == nullptr || payload->runContext == nullptr) {
            return 0;
        }
        if (flatPlanAlreadyQueued(payload->runContext) != 0) {
            return quantapSessionExecRunFinished;
        }
        quantap_session_execution_run_job_spawn(
            static_cast<const QuantapGridHuntJobSpawnExecutionPlan*>(payload->plan),
            payload->runContext);
        return finishFlatPlan(payload->runContext);
    case quantapSessionExecutionPlanGridProveApply:
        if (payload->plan == nullptr || payload->proveInputs == nullptr) {
            return 0;
        }
        quantap_session_execution_run_grid_prove_apply(
            static_cast<const QuantapGridProveApplyExecutionPlan*>(payload->plan),
            payload->proveInputs,
            payload->playBindings,
            payload->proveState);
        return quantapSessionExecRunFinished;
    case quantapSessionExecutionPlanKeepProvePosted:
        if (payload->plan == nullptr || payload->keepProveApply == nullptr) {
            return 0;
        }
        return quantap_session_execution_run_keep_prove_posted(
            static_cast<const QuantapKeepProvePostedExecutionPlan*>(payload->plan),
            payload->keepProveApply,
            payload->playBindings,
            payload->snapshot,
            payload->proveState,
            payload->runContext);
    case quantapSessionExecutionPlanPipeMode:
        if (payload->plan == nullptr || payload->runContext == nullptr) {
            return 0;
        }
        return runPipeModePlan(
            static_cast<const QuantapPipeModeExecutionPlan*>(payload->plan), payload->runContext);
    default:
        return 0;
    }
}

} // extern "C"

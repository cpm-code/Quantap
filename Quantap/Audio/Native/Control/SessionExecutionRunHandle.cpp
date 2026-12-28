#include "SessionExecutionRunHandle.h"
#include "SessionExecutionRunnerRunInternal.h"
#include "QuantapRTLog.h"

#include "SessionExecutionHostRunBridge.h"
#include "SessionExecutionControlState.h"

#include "HuntPackParkState.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include "UnfairLock.hpp"
#include <memory>
#include <new>
#include <vector>

#include "GridHuntPlayExecutionBridge.h"
#include "GridHuntMixExecutionBridge.h"
#include "HardLeaveBridge.h"
#include "MixClockWriteExecutionBridge.h"
#include "StartIngestExecutionBridge.h"
#include "PipeModeBridge.h"
#include "SessionExecutionRunnerRun.h"
#include "KeepLeaveBridge.h"
#include "GridHuntJobSpawnExecutionBridge.h"
#include "GridHuntApplyOutcomeExecutionBridge.h"
#include "GridProveApplyExecutionBridge.h"
#include "SessionOrchestrationState.h"

namespace {

union SessionExecutionStepPlan {
    QuantapGridHuntApplyWakePlan applyWake;
    QuantapPipeModeExecutionPlan pipeMode;
    QuantapGridHuntApplyOutcomeExecutionPlan applyOutcome;
    QuantapGridHuntJobSpawnExecutionPlan jobSpawn;
    QuantapKeepProvePostedExecutionPlan keepProvePosted;
    QuantapHardLeaveCommitExecutionPlan hardLeaveCommit;
    QuantapGridProveApplyExecutionPlan gridProveApply;
};

/// Plan size for a step kind; 0 for a kind the handle does not run.
uint32_t stepPlanSize(int32_t kind) {
    switch (kind) {
    case quantapSessionExecutionPlanGridHuntApplyWake:
        return sizeof(QuantapGridHuntApplyWakePlan);
    case quantapSessionExecutionPlanPipeMode:
        return sizeof(QuantapPipeModeExecutionPlan);
    case quantapSessionExecutionPlanApplyOutcome:
        return sizeof(QuantapGridHuntApplyOutcomeExecutionPlan);
    case quantapSessionExecutionPlanJobSpawn:
        return sizeof(QuantapGridHuntJobSpawnExecutionPlan);
    case quantapSessionExecutionPlanKeepProvePosted:
        return sizeof(QuantapKeepProvePostedExecutionPlan);
    case quantapSessionExecutionPlanHardLeaveCommit:
        return sizeof(QuantapHardLeaveCommitExecutionPlan);
    case quantapSessionExecutionPlanGridProveApply:
        return sizeof(QuantapGridProveApplyExecutionPlan);
    default:
        return 0;
    }
}

} // namespace

struct QuantapSessionExecutionRunHandle {
    QuantapSessionExecutionRunShared shared;
    QuantapSessionExecutionHuntStepGateState gateState;
    QuantapSessionExecutionKeepNotifyState keepNotifyState;
    QuantapSessionExecutionPlayExecState playExecState;
    QuantapSessionExecutionProveState proveState;
    QuantapSessionExecutionHardLeaveState hardLeaveState;
    QuantapSessionExecutionResume resume;
    SessionExecutionStepPlan plan;
    uint64_t jobEpoch;
    int32_t kind;
    int32_t ready;
};

extern "C" {

QuantapSessionExecutionRunHandle* quantap_session_execution_run_handle_create(void) {
    return std::unique_ptr<QuantapSessionExecutionRunHandle>(
               new (std::nothrow) QuantapSessionExecutionRunHandle{})
        .release();
}

void quantap_session_execution_run_handle_destroy(QuantapSessionExecutionRunHandle* handle) {
    auto owned = std::unique_ptr<QuantapSessionExecutionRunHandle>(handle);
}

QuantapSessionExecutionRunShared* quantap_session_execution_run_handle_shared(
    QuantapSessionExecutionRunHandle* handle) {
    if (handle == nullptr) return nullptr;
    return &handle->shared;
}

int32_t quantap_session_execution_run_handle_begin(
    QuantapSessionExecutionRunHandle* handle,
    int32_t kind,
    uint64_t job_epoch,
    const void* plan,
    uint32_t plan_size) {
    if (handle == nullptr) return 0;
    handle->ready = 0;
    const uint32_t expected = stepPlanSize(kind);
    if (expected == 0 || plan == nullptr || plan_size != expected) {
        quantap_rt_log_notef("session-exec plan-refused kind=%d size=%u expected=%u",
                             static_cast<int>(kind), plan == nullptr ? 0u : plan_size, expected);
        return 0;
    }
    handle->plan = SessionExecutionStepPlan{};
    if (plan != nullptr) {
        std::memcpy(&handle->plan, plan, expected);
    }
    const int32_t tapSoftFeed = handle->shared.gridProveTapSoftFeed;
    const int32_t gaplessPreFence = handle->shared.gridProveGaplessPreFence;
    handle->resume = QuantapSessionExecutionResume{};
    handle->gateState = QuantapSessionExecutionHuntStepGateState{};
    handle->shared.hunt = nullptr;
    handle->shared.applyOutcome = QuantapGridHuntApplyOutcome{};
    handle->shared.stepEpoch = 0;
    handle->shared.playBindings = QuantapSessionExecutionPlayBindings{};
    handle->shared.snapshot = QuantapSessionExecutionSnapshot{};
    quantap_session_keep_notify_state_init(&handle->keepNotifyState);
    quantap_session_play_exec_state_init(&handle->playExecState);
    quantap_session_prove_state_init(&handle->proveState);
    quantap_session_hard_leave_state_init(&handle->hardLeaveState);
    quantap_session_pipe_mode_step_effect_init(&handle->shared.pipeModeEffect);
    handle->shared.keepProveApply = QuantapKeepProveApply{};
    handle->shared.jobKind = 0;
    handle->shared.jobHz = 0;
    handle->shared.playBits = 0;
    handle->shared.hardLeaveReason[0] = '\0';
    handle->shared.mixWriteReasonStorage[0] = '\0';
    handle->shared.mixWriteMixClockReasonStorage[0] = '\0';
    handle->shared.packRebuildReasonStorage[0] = '\0';
    handle->shared.mixWriteContextOwned = 0;
    handle->shared.gridProveTapSoftFeed = 0;
    handle->shared.gridProveGaplessPreFence = 0;
    handle->shared.gridProveRunInputs = QuantapGridProveApplyRunInputs{};
    if (kind == quantapSessionExecutionPlanGridProveApply && plan != nullptr) {
        quantap_grid_prove_apply_run_inputs_from_plan(
            static_cast<const QuantapGridProveApplyExecutionPlan*>(plan),
            tapSoftFeed,
            gaplessPreFence,
            &handle->shared.gridProveRunInputs);
    }
    handle->jobEpoch = job_epoch;
    handle->kind = kind;
    handle->ready = 1;
    return 1;
}

int32_t quantap_session_execution_run_handle_step(QuantapSessionExecutionRunHandle* handle) {
    if (handle == nullptr || handle->ready == 0) {
        return quantapSessionExecRunStopped;
    }
    QuantapSessionExecutionRunShared& shared = handle->shared;
    shared.context.resume = &handle->resume;
    shared.context.playBindings = &shared.playBindings;
    shared.context.gateState = &handle->gateState;
    shared.context.playExecState = &handle->playExecState;
    shared.context.proveState = &handle->proveState;
    shared.context.keepNotifyState = &handle->keepNotifyState;
    shared.context.hardLeaveState = &handle->hardLeaveState;
    shared.context.snapshot = &shared.snapshot;
    shared.context.pipeModeStepEffect = &shared.pipeModeEffect;
    shared.context.pipeModeSession = &shared.pipeModeSession;
    QuantapSessionExecutionRunPayload payload{};
    payload.plan = &handle->plan;
    payload.jobEpoch = handle->jobEpoch;
    payload.runContext = &shared.context;
    payload.hunt = shared.hunt;
    payload.applyOutcome = &shared.applyOutcome;
    payload.applyOutcomePlan =
        handle->kind == quantapSessionExecutionPlanApplyOutcome
            ? &handle->plan.applyOutcome
            : nullptr;
    payload.stepEpoch = shared.stepEpoch;
    payload.playBindings = &shared.playBindings;
    payload.snapshot = &shared.snapshot;
    payload.huntStepGateState = &handle->gateState;
    payload.keepNotifyState = &handle->keepNotifyState;
    payload.playExecState = &handle->playExecState;
    payload.proveState = &handle->proveState;
    payload.hardLeaveState = &handle->hardLeaveState;
    payload.keepProveApply = &shared.keepProveApply;
    payload.jobKind = shared.jobKind;
    payload.jobHz = shared.jobHz;
    payload.playBits = shared.playBits;
    if (handle->kind == quantapSessionExecutionPlanJobSpawn) {
        payload.plan = &handle->plan.jobSpawn;
    } else if (handle->kind == quantapSessionExecutionPlanKeepProvePosted) {
        payload.plan = &handle->plan.keepProvePosted;
    } else if (handle->kind == quantapSessionExecutionPlanHardLeaveCommit) {
        payload.plan = &handle->plan.hardLeaveCommit;
    } else if (handle->kind == quantapSessionExecutionPlanGridProveApply) {
        payload.plan = &handle->plan.gridProveApply;
    } else if (handle->kind == quantapSessionExecutionPlanApplyOutcome) {
        payload.plan = &handle->plan.applyOutcome;
    }
    payload.hardLeaveGateState = &handle->gateState;
    payload.proveInputs = &shared.gridProveRunInputs;
    payload.reason =
        handle->shared.hardLeaveReason[0] != '\0' ? handle->shared.hardLeaveReason : nullptr;
    const int32_t status = quantap_session_execution_run(handle->kind, &payload);
    quantap_session_orch_read_snapshot(&shared.snapshot);
    if (status != quantapSessionExecRunNeedsEffect) {
        handle->ready = 0;
    }
    return status;
}

namespace {
quantap::support::UnfairLock gLiveRunContextMu;
// Reserved at init so publish does not allocate while the lock is held.
std::vector<QuantapSessionExecutionRunContext*> gLiveRunContextStack = [] {
    std::vector<QuantapSessionExecutionRunContext*> stack;
    stack.reserve(32);
    return stack;
}();
} // namespace

void quantap_session_execution_run_context_publish_live(QuantapSessionExecutionRunContext* ctx) {
    quantap::support::UnfairLockGuard lock(gLiveRunContextMu);
    if (ctx == nullptr) {
        gLiveRunContextStack.clear();
        return;
    }
    gLiveRunContextStack.erase(
        std::remove(gLiveRunContextStack.begin(), gLiveRunContextStack.end(), ctx),
        gLiveRunContextStack.end());
    gLiveRunContextStack.push_back(ctx);
}

void quantap_session_execution_run_context_clear_live(QuantapSessionExecutionRunContext* ctx) {
    if (ctx == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard lock(gLiveRunContextMu);
    gLiveRunContextStack.erase(
        std::remove(gLiveRunContextStack.begin(), gLiveRunContextStack.end(), ctx),
        gLiveRunContextStack.end());
}

void quantap_session_execution_note_grid_hunt_park_job_ended(void) {
    quantap_hunt_pack_park_live_set_in_flight(0);
    quantap::support::UnfairLockGuard lock(gLiveRunContextMu);
    if (!gLiveRunContextStack.empty() && gLiveRunContextStack.back() != nullptr) {
        gLiveRunContextStack.back()->gridHuntParkJobInFlight = 0;
    }
}

} // extern "C"

#pragma once

#include <stdint.h>

#include "GridHuntMixExecutionDoor.h"
#include "GridHuntJobSpawnExecutionDoor.h"
#include "GridHuntPlayExecutionDoor.h"
#include "HardLeaveDoor.h"
#include "HardLeaveCommitExecution.h"
#include "MixClockWriteExecutionDoor.h"
#include "MusicPostLockDoor.h"
#include "PipeModeDoor.h"
#include "SessionExecutionRunContext.h"
#include "GridProveApplyExecutionDoor.h"
#include "GridHuntApplyOutcomeExecutionDoor.h"
#include "KeepLeaveDoor.h"
#include "SessionExecutionPlayPath.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

struct QuantapSessionExecutionPlayExecState;
struct QuantapSessionExecutionProveState;
struct QuantapSessionExecutionHardLeaveState;

enum {
    quantapSessionExecutionPlanApplyOutcome = 1,
    quantapSessionExecutionPlanHardLeaveCommit = 3,
    quantapSessionExecutionPlanJobSpawn = 4,
    quantapSessionExecutionPlanGridProveApply = 5,
    quantapSessionExecutionPlanKeepProvePosted = 6,
    quantapSessionExecutionPlanGridHuntApplyWake = 11,
    quantapSessionExecutionPlanPipeMode = 14
};

typedef struct QuantapSessionExecutionRunPayload {
    const void* _Nullable plan;
    struct QuantapGridHunt* _Nullable hunt;
    const QuantapGridHuntApplyOutcome* _Nullable applyOutcome;
    const QuantapGridHuntApplyOutcomeExecutionPlan* _Nullable applyOutcomePlan;
    const QuantapGridProveApplyRunInputs* _Nullable proveInputs;
    const QuantapKeepProveApply* _Nullable keepProveApply;
    const char* _Nullable reason;
    uint64_t stepEpoch;
    int32_t jobKind;
    double jobHz;
    int32_t playBits;
    uint64_t jobEpoch;
    QuantapSessionExecutionPlayBindings* _Nullable playBindings;
    QuantapSessionExecutionSnapshot* _Nullable snapshot;
    QuantapSessionExecutionHuntStepGateState* _Nullable huntStepGateState;
    QuantapSessionExecutionKeepNotifyState* _Nullable keepNotifyState;
    struct QuantapSessionExecutionPlayExecState* _Nullable playExecState;
    struct QuantapSessionExecutionProveState* _Nullable proveState;
    struct QuantapSessionExecutionHardLeaveState* _Nullable hardLeaveState;
    QuantapHardLeaveCommitGateState* _Nullable hardLeaveGateState;
    QuantapSessionExecutionRunContext* _Nullable runContext;
} QuantapSessionExecutionRunPayload;

int32_t quantap_session_execution_run(
    int32_t plan_kind,
    QuantapSessionExecutionRunPayload* _Nonnull payload);

enum {
    quantapSessionExecRunStopped = 0,
    quantapSessionExecRunFinished = 1,
    quantapSessionExecRunNeedsEffect = 2
};

struct QuantapGridHunt;

int32_t quantap_session_execution_run_apply_outcome(
    struct QuantapGridHunt* _Nullable hunt,
    const QuantapGridHuntApplyOutcome* _Nonnull outcome,
    const QuantapGridHuntApplyOutcomeExecutionPlan* _Nonnull plan,
    uint64_t stepEpoch,
    QuantapSessionExecutionSnapshot* _Nullable snap,
    const QuantapSessionExecutionPlayBindings* _Nullable playBindings,
    QuantapSessionExecutionHuntStepGateState* _Nullable huntStepGateState,
    QuantapSessionExecutionKeepNotifyState* _Nullable keepNotifyState,
    struct QuantapSessionExecutionPlayExecState* _Nullable playExecState,
    struct QuantapSessionExecutionProveState* _Nullable proveState,
    struct QuantapSessionExecutionHardLeaveState* _Nullable hardLeaveState,
    QuantapSessionExecutionRunContext* _Nullable runContext);

void quantap_session_execution_run_hard_leave_commit(
    const QuantapHardLeaveCommitExecutionPlan* _Nonnull plan,
    const char* _Nonnull reason,
    const QuantapHardLeaveCommitBindings* _Nullable bindings,
    QuantapHardLeaveCommitGateState* _Nullable gateState);

void quantap_session_execution_run_job_spawn(
    const QuantapGridHuntJobSpawnExecutionPlan* _Nonnull plan,
    QuantapSessionExecutionRunContext* _Nonnull runContext);

void quantap_session_execution_run_grid_prove_apply(
    const QuantapGridProveApplyExecutionPlan* _Nonnull plan,
    const QuantapGridProveApplyRunInputs* _Nonnull inputs,
    const QuantapSessionExecutionPlayBindings* _Nullable playBindings,
    struct QuantapSessionExecutionProveState* _Nullable proveState);

int32_t quantap_session_execution_run_keep_prove_posted(
    const QuantapKeepProvePostedExecutionPlan* _Nonnull plan,
    const QuantapKeepProveApply* _Nonnull apply,
    const QuantapSessionExecutionPlayBindings* _Nullable playBindings,
    QuantapSessionExecutionSnapshot* _Nullable snap,
    struct QuantapSessionExecutionProveState* _Nullable proveState,
    const QuantapSessionExecutionRunContext* _Nullable runContext);

void quantap_session_execution_log_drop_wrong_hz(void);
void quantap_session_execution_log_requeue_skip_hard_leave(void);
void quantap_session_execution_log_requeue(int park_job_in_flight);
void quantap_session_execution_log_step_hz(double job_hz);
void quantap_session_execution_log_walk_held(void);
void quantap_session_execution_log_rehunt(void);
void quantap_session_execution_log_job_abort(int exec);
void quantap_session_execution_log_prove_arm_keep_grace(void);
void quantap_session_execution_log_prove_arm_scrub(void);
void quantap_session_execution_log_prove_wipe_drop(void);
void quantap_session_execution_log_prove_keep_release(void);
void quantap_session_execution_log_prove_scrub_settle(void);
struct QuantapGridHunt;
void quantap_session_execution_log_apply_skip(
    const struct QuantapGridHunt* _Nullable hunt,
    int32_t skip_reason,
    double hz);
void quantap_session_execution_log_prove_arm_keep_gapless(
    const struct QuantapDACDeadline* _Nullable deadline);
void quantap_session_execution_log_prove_keep_release_soft(
    const struct QuantapDACDeadline* _Nullable deadline);
void quantap_session_execution_log_keep_release_reenter_held(void);

QUANTAP_C_BRIDGE_END

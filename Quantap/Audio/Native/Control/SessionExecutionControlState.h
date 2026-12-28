#pragma once

#include <stdint.h>

#include "GridHuntApplyOrchestrator.h"
#include "GridHuntApplyOutcomeExecutionBridge.h"
#include "HardLeaveBridge.h"
#include "KeepLeaveBridge.h"
#include "SessionExecutionPlayPath.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

struct QuantapSessionExecutionRunContext;

typedef struct QuantapSessionExecutionPlayExecState {
    int32_t gridHuntPhaseCode;
    double lockedHz;
    int32_t mixLocalDACHoldCauseCode;
    int32_t reclockPhaseCode;
    int32_t sessionPreparing;
    int32_t clearGridHuntTask;
    int32_t logPlayFormat;
    int32_t clearFinalEgress;
    double walkRelockHz;
    double rememberMusicHz;
    int32_t rememberMusicBits;
    int32_t musicLockAction;
    int32_t resetGridRampCaptureChrome;
    int32_t scheduleConfirmedSourcePackRefresh;
} QuantapSessionExecutionPlayExecState;

void quantap_session_play_exec_state_init(
    QuantapSessionExecutionPlayExecState* _Nullable state);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_execution_commit_play_exec_session_stamps(
    const QuantapSessionExecutionPlayExecState* _Nullable state);
#endif

typedef struct QuantapSessionExecutionProveState {
    int32_t gridProveStateCode;
    int32_t gridProveKindCode;
    int32_t tapGridProve;
    int32_t tapSoftFeed;
    int32_t gaplessPreFence;
    int32_t scrubFreshWindow;
    int32_t scrubSeekPending;
    int32_t mixLocalDACHoldCauseCode;
    int32_t armKeepCounter;
    int32_t armScrubAllowance;
    int32_t clearProveCounts;
    int32_t clearGaplessKeepPack;
    int32_t resetGridRamp;
    int32_t setGaplessKeepPack;
    int32_t resetSlidingDepthOnly;
    int32_t gridProveMaskEvent;
    int32_t publishHuntSensors;
    QuantapSessionExecutionKeepNotifyState keepNotify;
    QuantapSessionExecutionHuntStepGateState huntStep;
} QuantapSessionExecutionProveState;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_prove_state_init(QuantapSessionExecutionProveState* _Nullable state);

void quantap_session_execution_commit_prove_session_stamps(
    const QuantapSessionExecutionProveState* _Nullable state);

void quantap_session_keep_notify_state_init(QuantapSessionExecutionKeepNotifyState* _Nullable state);

void quantap_session_execution_commit_keep_notify_session_stamps(
    const QuantapSessionExecutionKeepNotifyState* _Nullable state);
#endif

typedef struct QuantapSessionExecutionHardLeaveState {
    QuantapHardLeaveState state;
    int32_t armReasonCode;
    uint64_t armLogEpoch;
    int32_t commitWalkRequested;
    int32_t keepProveArmPosted;
    QuantapKeepProveApply keepProveApplyArm;
} QuantapSessionExecutionHardLeaveState;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_hard_leave_state_init(
    QuantapSessionExecutionHardLeaveState* _Nullable state);

void quantap_session_hunt_step_gate_state_init(QuantapHardLeaveCommitGateState* _Nullable state);

void quantap_session_execution_commit_hunt_step_gate_session(
    const QuantapSessionExecutionHuntStepGateState* _Nullable state);

void quantap_session_execution_job_spawn_note_park_in_flight(
    struct QuantapSessionExecutionRunContext* _Nullable run_ctx);

void quantap_session_execution_apply_outcome_spawn_job(
    const QuantapGridHuntJobPlan* _Nonnull job,
    uint64_t step_epoch,
    struct QuantapSessionExecutionRunContext* _Nullable run_ctx);

void quantap_session_execution_reopen_downstream_play_path(
    const QuantapSessionExecutionPlayBindings* _Nullable bindings,
    int32_t fadeHeld,
    const char* _Nullable label);

void quantap_session_execution_apply_keep_notify_control(
    QuantapSessionExecutionKeepNotifyState* _Nullable state,
    const QuantapSessionExecutionPlayBindings* _Nullable bindings);

void quantap_session_execution_apply_hard_leave_control(
    QuantapSessionExecutionHardLeaveState* _Nullable state);
#endif

void quantap_session_execution_apply_play_exec_control(
    QuantapSessionExecutionPlayExecState* _Nullable state,
    const QuantapSessionExecutionPlayBindings* _Nullable bindings);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_execution_apply_prove_control(
    QuantapSessionExecutionProveState* _Nullable state,
    const QuantapSessionExecutionPlayBindings* _Nullable bindings);
#endif

typedef struct QuantapSessionExecutionPipeModeStepEffect {
    int32_t pendingStep;
    int32_t pendingPoint;
} QuantapSessionExecutionPipeModeStepEffect;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_pipe_mode_step_effect_init(
    QuantapSessionExecutionPipeModeStepEffect* _Nullable effect);

int32_t quantap_session_pipe_mode_step_effect_has_pending_work(
    const QuantapSessionExecutionPipeModeStepEffect* _Nullable effect);

int32_t quantap_session_pipe_mode_step_effect_resolve_point(
    const QuantapSessionExecutionPipeModeStepEffect* _Nullable effect);
#endif

QUANTAP_C_BRIDGE_END

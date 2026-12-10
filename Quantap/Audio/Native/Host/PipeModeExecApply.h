#pragma once

#include <stdint.h>
#include "PipeModeDoor.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapPipeModeExecStepSession {
    int32_t step;
    int32_t point;
    int32_t wantsOn;
    uint64_t jobGeneration;
    uint64_t offEpoch;
    int32_t deferShrink;
    int32_t willRebuild;
    int32_t sourceConfirmed;
    uint64_t dspPipeGeneration;
    int32_t isUpsamplingEnabled;
    int32_t isStreaming;
    double mixHzOff;
    char reason[192];
    int32_t pipeModeLastAction;
    int32_t deferPlanApply;
    int32_t stagedPlanValid;
    QuantapPipeModeActionPlan stagedPlan;
} QuantapPipeModeExecStepSession;

/// Host perform codes for session-execution PipeMode Decide duties (bit order).
enum {
    quantapPipeModeExecHostDutyHoldDownstream = 900,
    quantapPipeModeExecHostDutyClearUpsampling = 901,
    quantapPipeModeExecHostDutyArmOffOversampleGate = 902,
    quantapPipeModeExecHostDutySetMultiplierOne = 903,
    quantapPipeModeExecHostDutyBumpPipeGeneration = 904,
    quantapPipeModeExecHostDutySetPipeMode = 905,
    quantapPipeModeExecHostDutySetHoldCauseMixHuntWait = 906,
    quantapPipeModeExecHostDutyPushDSPSettings = 907,
    quantapPipeModeExecHostDutySetUpsampling = 908,
    quantapPipeModeExecHostDutyAllowOversampledClock = 909,
    quantapPipeModeExecHostDutyApplyDSPMultiplier = 910,
    quantapPipeModeExecHostDutyRefreshTapEgressLead = 911,
    quantapPipeModeExecHostDutyAdoptDSPLastStage = 912,
    quantapPipeModeExecHostDutyApplyRememberedMusicChain = 913,
    quantapPipeModeExecHostDutyTryApplyOutputVolume = 914,
    quantapPipeModeExecHostDutyApplyLiveBuffer = 915,
    quantapPipeModeExecHostDutyCommitPipeMode = 916,
    quantapPipeModeExecHostDutyLogCommit = 917,
    quantapPipeModeExecHostStepMuteDone = 918,
    quantapPipeModeExecHostStepWaitSource = 919,
    quantapPipeModeExecHostStepPrepareOn = 920,
    quantapPipeModeExecHostStepPrepareOff = 921,
    quantapPipeModeExecHostStepRestoreReady = 922,
    quantapPipeModeExecHostApplyPlan = 923
};

/// Publish the session the host steps write back into. Null clears it.
void quantap_pipe_mode_exec_bind_session(QuantapPipeModeExecStepSession* _Nullable session);

struct QuantapSessionExecutionPipeModeStepEffect;

/// Run remaining On/Off steps; returns 1 when done, 0 if no host context is bound.
int32_t quantap_pipe_mode_exec_run_steps(
    QuantapPipeModeExecStepSession* _Nullable session, int32_t* _Nullable cursor);

/// Run synchronous steps until WaitSourceRate/RestoreReady (or Mute/Prepare/Decide when `deferPlanApply` is set).
int32_t quantap_pipe_mode_exec_run_segment(
    QuantapPipeModeExecStepSession* _Nullable session,
    int32_t* _Nullable cursor,
    struct QuantapSessionExecutionPipeModeStepEffect* _Nullable effect);

/// Run a yielded Mute or Prepare step on the main actor after control loop returns.
void quantap_pipe_mode_exec_apply_yielded_step(
    void* _Nullable ctx,
    QuantapPipeModeExecStepSession* _Nullable session,
    int32_t step);

/// 1 for host step duties that use `hostAwait` (WaitSource, RestoreReady).
int32_t quantap_pipe_mode_exec_host_step_needs_host_await(int32_t action);

/// 1 when the host should run a step yield (MuteDone, WaitSource, RestoreReady).
int32_t quantap_pipe_mode_exec_perform_step_yields_swift(int32_t action);

/// Sample `quantapHostSamplePipeModeExecPrepare`, then `quantap_dsp_prepare_commit_flow`.
void quantap_pipe_mode_exec_prepare_host_flow(
    void* _Nullable ctx,
    QuantapPipeModeExecStepSession* _Nullable session);

/// Applies `plan->duties` through `quantap_host_perform` in policy bit order.
void quantap_pipe_mode_action_apply_flow(
    void* _Nullable ctx,
    const QuantapPipeModeActionPlan* _Nullable plan,
    const char* _Nullable reason);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

enum {
    quantapPipeModeExecPrepareReasonCap = 192
};

typedef struct QuantapPipeModeExecPrepareSampleBindOut {
    int32_t kind;
    uint64_t jobGeneration;
    uint64_t offEpoch;
    char rebuildReason[quantapPipeModeExecPrepareReasonCap];
    int32_t deferShrink;
    int32_t willRebuild;
    int32_t gateOpen;
    int32_t tail;
    int32_t aborting;
    int32_t hasMixHz;
    double mixHz;
} QuantapPipeModeExecPrepareSampleBindOut;

void quantap_pipe_mode_exec_prepare_sample_bind(
    const QuantapPipeModeExecStepSession* _Nullable session,
    QuantapPipeModeExecPrepareSampleBindOut* _Nullable bindOut);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef struct QuantapPipeModeExecPerformFacts {
    int32_t pipeMode;
    const char* _Nullable reason;
} QuantapPipeModeExecPerformFacts;

int32_t quantap_pipe_mode_exec_perform_is_duty(int32_t op);

void quantap_pipe_mode_exec_perform(
    void* _Nullable ctx, int32_t op, const QuantapPipeModeExecPerformFacts* _Nullable facts);

/// Route a plan step perform: hostAwait steps and MuteDone only.
void quantap_pipe_mode_exec_perform_step(void* _Nullable ctx, int32_t op);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif

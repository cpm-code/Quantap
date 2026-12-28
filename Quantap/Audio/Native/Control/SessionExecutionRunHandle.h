#pragma once

#include <stdint.h>

#include "SessionExecutionRunContext.h"
#include "SessionExecutionHostRunBridge.h"
#include "SessionExecutionControlState.h"
#include "PipeModeExecApply.h"
#include "MixClockWriteExecutionBridge.h"
#include "SessionExecutionPlayPath.h"
#include "GridHuntApplyOutcomeExecutionBridge.h"
#include "KeepLeaveBridge.h"
#include "SessionExecutionRunnerRun.h"
#include "HardLeaveBridge.h"
#include "GridProveApplyExecutionBridge.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapSessionExecutionRunShared {
    QuantapSessionExecutionRunContext context;
    QuantapSessionExecutionPlayBindings playBindings;
    QuantapPipeModeExecStepSession pipeModeSession;
    struct QuantapGridHunt* _Nullable hunt;
    QuantapGridHuntApplyOutcome applyOutcome;
    uint64_t stepEpoch;
    QuantapKeepProveApply keepProveApply;
    int32_t jobKind;
    double jobHz;
    int32_t playBits;
    char hardLeaveReason[128];
    char mixWriteReasonStorage[128];
    char mixWriteMixClockReasonStorage[128];
    char packRebuildReasonStorage[128];
    int32_t mixWriteContextOwned;
    int32_t gridProveTapSoftFeed;
    int32_t gridProveGaplessPreFence;
    QuantapGridProveApplyRunInputs gridProveRunInputs;
    QuantapSessionExecutionSnapshot snapshot;
    QuantapSessionExecutionPipeModeStepEffect pipeModeEffect;
} QuantapSessionExecutionRunShared;

typedef struct QuantapSessionExecutionRunHandle QuantapSessionExecutionRunHandle;

QuantapSessionExecutionRunHandle* _Nullable quantap_session_execution_run_handle_create(void);

void quantap_session_execution_run_handle_destroy(QuantapSessionExecutionRunHandle* _Nullable handle);

QuantapSessionExecutionRunShared* _Nullable quantap_session_execution_run_handle_shared(
    QuantapSessionExecutionRunHandle* _Nullable handle);

int32_t quantap_session_execution_run_handle_begin(
    QuantapSessionExecutionRunHandle* _Nullable handle,
    int32_t kind,
    uint64_t job_epoch,
    const void* _Nullable plan,
    uint32_t plan_size);

int32_t quantap_session_execution_run_handle_step(QuantapSessionExecutionRunHandle* _Nullable handle);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_execution_run_shared_bind_hard_leave_reason(
    QuantapSessionExecutionRunShared* shared,
    const char* reason);
#endif

void quantap_session_execution_run_shared_bind_grid_prove_facts(
    QuantapSessionExecutionRunShared* shared,
    int32_t tapGridSoftFeed,
    int32_t gridProveGaplessPreFence);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_execution_run_shared_bind_mix_clock_run_seed(
    QuantapSessionExecutionRunShared* shared,
    const QuantapSessionExecutionMixClockRunSeed* seed);

void quantap_session_execution_run_shared_bind_grid_hunt_mix_run_seed(
    QuantapSessionExecutionRunShared* shared,
    const QuantapSessionExecutionGridHuntMixRunSeed* seed);

void quantap_session_execution_run_shared_rewire_mix_write_context(
    QuantapSessionExecutionRunShared* shared);
#endif
void quantap_session_execution_run_shared_prepare_resume(
    QuantapSessionExecutionRunShared* shared,
    uint64_t parkEpoch,
    int32_t taskCancelled,
    const char* hostMixWriteReason,
    const char* hostMixWriteMixClockReason,
    const char* hostPackRebuildReason);

void quantap_session_execution_run_context_publish_live(
    QuantapSessionExecutionRunContext* _Nullable ctx);

void quantap_session_execution_run_context_clear_live(
    QuantapSessionExecutionRunContext* _Nullable ctx);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_session_execution_note_grid_hunt_park_job_ended(void);
#endif

QUANTAP_C_BRIDGE_END

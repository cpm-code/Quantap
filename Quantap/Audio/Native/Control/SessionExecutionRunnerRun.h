#pragma once

#include <stdint.h>

#include "GridHuntMixExecutionBridge.h"
#include "GridHuntJobSpawnExecutionBridge.h"
#include "GridHuntPlayExecutionBridge.h"
#include "HardLeaveBridge.h"
#include "HardLeaveCommitExecution.h"
#include "MixClockWriteExecutionBridge.h"
#include "MusicPostLockBridge.h"
#include "PipeModeBridge.h"
#include "SessionExecutionRunContext.h"
#include "GridProveApplyExecutionBridge.h"
#include "GridHuntApplyOutcomeExecutionBridge.h"
#include "KeepLeaveBridge.h"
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

enum {
    quantapSessionExecRunStopped = 0,
    quantapSessionExecRunFinished = 1,
    quantapSessionExecRunNeedsEffect = 2
};

struct QuantapGridHunt;

QUANTAP_C_BRIDGE_END

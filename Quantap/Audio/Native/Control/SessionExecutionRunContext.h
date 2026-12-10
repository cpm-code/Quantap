#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

struct QuantapHardLeaveCommitBindings;
struct QuantapHardLeaveCommitGateState;
struct QuantapSessionExecutionPlayExecState;
struct QuantapSessionExecutionPipeModeStepEffect;
struct QuantapPipeModeExecStepSession;
struct QuantapSessionExecutionProveState;
struct QuantapSessionExecutionKeepNotifyState;
struct QuantapSessionExecutionHardLeaveState;
struct QuantapSessionExecutionSnapshot;

typedef struct QuantapSessionExecutionResume {
    int32_t opIndex;
    int32_t opPhase;
    int32_t yielded;
} QuantapSessionExecutionResume;

typedef struct QuantapSessionExecutionSnapshot {
    int32_t hasOrchestration;
    int32_t hasDecisionMetrics;
    int32_t hasIdentityTrusted;
    int32_t holdCause;
    int32_t reclockPhase;
    int32_t sessionPhase;
    int32_t hasSourceRateOrigin;
    int32_t sourceRateOrigin;
    int32_t huntPhase;
    int32_t proveState;
    int32_t proveKind;
    double candidateHz;
    double lockedHz;
    int32_t ownsLockRate;
    int32_t aliveWindows;
    int32_t identityTrusted;
} QuantapSessionExecutionSnapshot;

typedef struct QuantapSessionExecutionRunContext {
    uint64_t parkEpoch;
    uint64_t jobEpoch;
    int32_t taskCancelled;
    int32_t isStreaming;
    int32_t tapIOArmed;
    uint32_t mixDumpDevice;
    double mixWriteRate;
    int32_t mixWriteAuthorityCode;
    int32_t mixWriteHasPath;
    int32_t mixWritePath;
    const char* _Nullable mixWriteMixClockReason;
    const char* _Nullable packRebuildReason;
    const char* _Nullable mixWriteReason;
    int32_t dedupedSameRateRepark;
    int32_t playCandidateBits;
    double playLockedHz;
    double loopbackRate;
    int32_t dspUpsampling;
    int32_t lockOwnsEgress;
    int32_t huntPackMixOk;
    int32_t huntPackBufferMatches;
    int32_t dspLoopLive;
    int32_t gridHuntParkJobInFlight;
    int32_t pipeModeLastAction;
    double mixClockOpenCadenceHz;
    int32_t mixClockOpenCadenceLost;
    int32_t mixClockOpenAbnormalStops;
    int32_t mixClockOpenTapOverloads;
    QuantapSessionExecutionResume* _Nullable resume;
    const struct QuantapHardLeaveCommitBindings* _Nullable playBindings;
    struct QuantapHardLeaveCommitGateState* _Nullable gateState;
    struct QuantapSessionExecutionPlayExecState* _Nullable playExecState;
    struct QuantapSessionExecutionProveState* _Nullable proveState;
    struct QuantapSessionExecutionKeepNotifyState* _Nullable keepNotifyState;
    struct QuantapSessionExecutionHardLeaveState* _Nullable hardLeaveState;
    struct QuantapSessionExecutionSnapshot* _Nullable snapshot;
    struct QuantapSessionExecutionPipeModeStepEffect* _Nullable pipeModeStepEffect;
    struct QuantapPipeModeExecStepSession* _Nullable pipeModeSession;
} QuantapSessionExecutionRunContext;

QUANTAP_C_BRIDGE_END

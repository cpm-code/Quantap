#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

struct QuantapDACDeadline;
typedef struct QuantapPCMRing QuantapPCMRing;
typedef struct QuantapFanout QuantapFanout;

/// Ring/fanout types stay incomplete so the Swift bridge avoids LockFreePCMRingBuffer / PCMFanoutRT internals.
typedef struct QuantapHardLeaveCommitBindings {
    struct QuantapDACDeadline* _Nullable deadline;
    QuantapFanout* _Nullable fanout;
    QuantapPCMRing* _Nullable packRing;
    QuantapPCMRing* _Nullable httpRing;
    int32_t dspUpsampling;
    int32_t sessionHuntPhase;
    int32_t isStreaming;
    int32_t captureRunning;
    int32_t egressAccepting;
    int32_t ingestEnabled;
    int32_t holdMixHuntWait;
    int32_t holdKeepProve;
    double lockedHz;
    int32_t gridProveStateCode;
    int32_t gridProveKindCode;
    void* _Nullable ctx;
    void (*_Nullable disableIngest)(void* _Nullable ctx);
    void* _Nullable engineCtx;
    void (*_Nullable publishHuntSensors)(void* _Nullable ctx);
    void* _Nullable control;
    void* _Nullable reclockBox;
    void* _Nullable rendererRing;
    void* _Nullable dmrRenderer;
    void* _Nullable hostSession;
} QuantapHardLeaveCommitBindings;

typedef struct QuantapHardLeaveCommitGateState {
    int32_t holdCauseCode;
    int32_t reclockPhaseCode;
    int32_t leaveLockRate;
    int32_t gridHuntPhaseCode;
    int32_t syncLiveSessionPhase;
    int32_t sessionPreparing;
    int32_t syncLocalDACSilent;
} QuantapHardLeaveCommitGateState;

QUANTAP_C_BRIDGE_END

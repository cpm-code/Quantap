#pragma once

#include <stdint.h>

#include "GridHuntListen.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapGridHunt QuantapGridHunt;

enum {
    quantapGridHuntApplyOutcomeNone = 0,
    quantapGridHuntApplyOutcomeDropWrongHz = 1,
    quantapGridHuntApplyOutcomeRequeue = 2,
    quantapGridHuntApplyOutcomeSkip = 3,
    quantapGridHuntApplyOutcomeExec = 4
};

enum {
    quantapGridHuntApplyExecNone = 0,
    quantapGridHuntApplyExecPlay = 1,
    quantapGridHuntApplyExecStep = 2,
    quantapGridHuntApplyExecStepHardLeave = 3,
    quantapGridHuntApplyExecHeld = 4,
    quantapGridHuntApplyExecPark = 5,
    quantapGridHuntApplyExecRehunt = 6,
    quantapGridHuntApplyExecWalkExhausted = 7
};

enum {
    quantapGridHuntApplyProveEventNone = -1
};

enum {
    quantapGridHuntApplySkipPlayLocked = 0,
    quantapGridHuntApplySkipHeldLocked = 1,
    quantapGridHuntApplySkipRehuntPhase = 2,
    quantapGridHuntApplySkipRehuntProve = 3,
    quantapGridHuntApplySkipInvalidPlayBits = 4
};

enum {
    quantapGridHuntJobKindNone = 0,
    quantapGridHuntJobKindPark = 1,
    quantapGridHuntJobKindStep = 2,
    quantapGridHuntJobKindPlay = 3
};

typedef struct QuantapGridHuntJobPlan {
    int32_t hasJob;
    int32_t kind;
    int32_t invalidateGeneration;
    int32_t disarmOnInvalidate;
    int32_t mintGeneration;
    int32_t forceColdStart;
    int32_t playBits;
    double hz;
} QuantapGridHuntJobPlan;

typedef struct QuantapGridHuntApplyContext {
    int32_t ownsLockRate;
    int32_t shieldUp;
    int32_t hardResidual;
    int32_t parkInFlight;
    int32_t huntTaskInFlight;
    int32_t huntPhase;
    int32_t proveState;
    int32_t proveKind;
    double lockedHz;
    double measuredHz;
    int32_t cadenceLost;
    uint64_t parkEpoch;
} QuantapGridHuntApplyContext;

typedef struct QuantapGridHuntApplyOutcome {
    int32_t kind;
    int32_t exec;
    int32_t skipReason;
    int32_t armHardLeaveOnRequeue;
    int32_t openEgressOnDropWrongHz;
    int32_t proveMaskEvent;
    int32_t gateDownstream;
    int32_t trustIdentityAfterRehunt;
    int32_t applyHoldTimeoutTransition;
    int32_t setProvenBeforeJob;
    int32_t cutFrames;
    double jobHz;
    int32_t playBits;
    QuantapGridHuntJobPlan job;
    QuantapGridHuntDecision decision;
} QuantapGridHuntApplyOutcome;

QUANTAP_C_BRIDGE_END

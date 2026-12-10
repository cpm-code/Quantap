#pragma once

#include <stdint.h>

#include "GridHuntApplyOrchestrator.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapGridHuntApplyOutcomeOpSchedulePackRefresh = 1,
    quantapGridHuntApplyOutcomeOpLogDropWrongHz = 2,
    quantapGridHuntApplyOutcomeOpOpenEgressStaleDrop = 3,
    quantapGridHuntApplyOutcomeOpRequeueArmHardLeave = 4,
    quantapGridHuntApplyOutcomeOpRequeueLogSkipHardLeave = 5,
    quantapGridHuntApplyOutcomeOpRequeueLog = 6,
    quantapGridHuntApplyOutcomeOpLogSkip = 7,
    quantapGridHuntApplyOutcomeOpSyncDecisionFields = 8,
    quantapGridHuntApplyOutcomeOpApplyProveMask = 9,
    quantapGridHuntApplyOutcomeOpGateDownstream = 10,
    quantapGridHuntApplyOutcomeOpTrustIdentity = 11,
    quantapGridHuntApplyOutcomeOpSetProvenBeforeJob = 12,
    quantapGridHuntApplyOutcomeOpLogStepHz = 13,
    quantapGridHuntApplyOutcomeOpArmHardLeaveStep = 14,
    quantapGridHuntApplyOutcomeOpCommitHardLeaveWalk = 15,
    quantapGridHuntApplyOutcomeOpApplyHoldTimeout = 16,
    quantapGridHuntApplyOutcomeOpSetHeld = 17,
    quantapGridHuntApplyOutcomeOpLogWalkHeld = 18,
    quantapGridHuntApplyOutcomeOpLogRehunt = 19,
    quantapGridHuntApplyOutcomeOpLogJobAbort = 20,
    quantapGridHuntApplyOutcomeOpSpawnJob = 21
};

enum { quantapGridHuntApplyOutcomeExecMaxOps = 24 };

typedef struct QuantapGridHuntApplyOutcomeExecutionPlan {
    int32_t count;
    int32_t ops[quantapGridHuntApplyOutcomeExecMaxOps];
    int32_t parkJobInFlight;
    int32_t skipReason;
    int32_t proveMaskEvent;
    int32_t gateDownstreamExec;
    int32_t cutFrames;
    double jobHz;
    double provenHz;
    QuantapGridHuntJobPlan job;
} QuantapGridHuntApplyOutcomeExecutionPlan;

QUANTAP_C_BRIDGE_END

#pragma once

#include <stdint.h>

#include "GridHuntApplyOrchestrator.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapGridHuntJobSpawnOpInvalidate = 1,
    quantapGridHuntJobSpawnOpMintEpoch = 2,
    quantapGridHuntJobSpawnOpSetParkInFlight = 3,
    quantapGridHuntJobSpawnOpSpawnTask = 4
};

enum { quantapGridHuntJobSpawnExecMaxOps = 6 };

typedef struct QuantapGridHuntJobSpawnExecutionPlan {
    int32_t count;
    int32_t ops[quantapGridHuntJobSpawnExecMaxOps];
    int32_t jobKind;
    int32_t disarmOnInvalidate;
    int32_t forceColdStart;
    int32_t playBits;
    double hz;
    uint64_t epoch;
} QuantapGridHuntJobSpawnExecutionPlan;

/// Standalone job-spawn plan outside the apply-drain path.
void quantap_grid_hunt_job_spawn_execution_plan(
    int32_t jobKind,
    int invalidateFirst,
    int disarmOnInvalidate,
    int mintBeforeStepPlay,
    int forceColdStart,
    int32_t playBits,
    double hz,
    uint64_t epoch,
    QuantapGridHuntJobSpawnExecutionPlan* outPlan);

QUANTAP_C_BRIDGE_END

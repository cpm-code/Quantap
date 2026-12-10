#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapStartIngestOpInstallTap = 1,
    quantapStartIngestOpArmTapIO = 2,
    quantapStartIngestOpPrepareFormats = 3,
    quantapStartIngestOpMusicVolumeForce = 4,
    quantapStartIngestOpParkHunt = 5,
    quantapStartIngestOpWriteMixClock = 6,
    quantapStartIngestOpStartRenderer = 7,
    quantapStartIngestOpWaitTapDSP = 8,
    quantapStartIngestOpFinishBringUp = 9,
    quantapStartIngestOpListenStart = 10
};

enum { quantapStartIngestExecMaxOps = 16 };

typedef struct QuantapStartIngestExecutionPlan {
    int32_t count;
    int32_t ops[quantapStartIngestExecMaxOps];
    int32_t tapAction;
    int32_t parkSkip;
    double parkHz;
    int32_t blockedWaitSheet;
} QuantapStartIngestExecutionPlan;

void quantap_start_ingest_execution_plan_write(
    int tapAction,
    int parkSkip,
    double parkHz,
    QuantapStartIngestExecutionPlan* outPlan);

QUANTAP_C_BRIDGE_END

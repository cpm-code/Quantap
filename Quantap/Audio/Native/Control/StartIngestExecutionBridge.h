#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    kStartIngestOpInstallTap = 1,
    kStartIngestOpArmTapIO = 2,
    kStartIngestOpPrepareFormats = 3,
    kStartIngestOpMusicVolumeForce = 4,
    kStartIngestOpParkHunt = 5,
    kStartIngestOpWriteMixClock = 6,
    kStartIngestOpStartRenderer = 7,
    kStartIngestOpWaitTapDSP = 8,
    kStartIngestOpFinishBringUp = 9,
    kStartIngestOpListenStart = 10
};

enum { kStartIngestExecMaxOps = 16 };

typedef struct QuantapStartIngestExecutionPlan {
    int32_t count;
    int32_t ops[kStartIngestExecMaxOps];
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

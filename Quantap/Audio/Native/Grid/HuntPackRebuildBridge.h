#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Hunt pack rebuild plan (stamp-only vs rebuild), applied via `SessionExecutionHuntPackBridge` and the host hunt-pack flow.

enum {
    quantapHuntPackPlanStampOnly = 0,
    quantapHuntPackPlanRebuild = 1,
    quantapHuntPackPlanSkipDone = 2
};

/// `bufferMatchesTarget` is egress format when upsampling, Mix-rate pipe when DSP off.
int quantap_hunt_pack_rebuild_plan(
    int upsamplingEnabled,
    int mixPackOK,
    int bufferMatchesTarget,
    int dspLoopIsLive,
    int lockOwnsEgress);

/// Host steps for a plan code (rebuild includes stamp; skip/unknown do neither).
typedef struct QuantapHuntPackApplySteps {
    // cppcheck-suppress uninitMemberVarNoCtor
    int rebuild;
    // cppcheck-suppress uninitMemberVarNoCtor
    int stamp;
} QuantapHuntPackApplySteps;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_hunt_pack_apply_steps(int planCode, QuantapHuntPackApplySteps* _Nonnull out);
#endif

QUANTAP_C_BRIDGE_END

#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Prove-mask side-effect opcode order; the decide tables stay in KeepLeaveBridge.
enum {
    quantapGridProveApplyOpClearCounts = 1,
    quantapGridProveApplyOpClearGaplessKeepPack = 2,
    quantapGridProveApplyOpResetGridRamp = 3,
    quantapGridProveApplyOpWipePlayPath = 4,
    quantapGridProveApplyOpSetGaplessKeepPack = 5,
    quantapGridProveApplyOpResetSlidingDepthOnly = 6,
    quantapGridProveApplyOpCommitStateKind = 7,
    quantapGridProveApplyOpTapGridProveOff = 8,
    quantapGridProveApplyOpTapSoftFeedFromGapless = 9,
    quantapGridProveApplyOpSetGaplessPreFence = 10,
    quantapGridProveApplyOpArmKeepCounter = 11,
    quantapGridProveApplyOpArmScrubAllowance = 12,
    quantapGridProveApplyOpLogArmKeepGapless = 13,
    quantapGridProveApplyOpLogArmKeepGrace = 14,
    quantapGridProveApplyOpLogArmScrub = 15,
    quantapGridProveApplyOpSoftReleaseReopenEgress = 16,
    quantapGridProveApplyOpKeepReleaseReenterGate = 17,
    quantapGridProveApplyOpKeepReleaseReopenDownstream = 18,
    quantapGridProveApplyOpKeepReleaseClearHold = 19,
    quantapGridProveApplyOpKeepReleaseHoldDownstream = 20,
    quantapGridProveApplyOpLogKeepReleaseSoft = 21,
    quantapGridProveApplyOpLogKeepRelease = 22,
    quantapGridProveApplyOpLogScrubSettle = 23,
    quantapGridProveApplyOpWipeDropHoldMixHuntWait = 24,
    quantapGridProveApplyOpWipeDropHoldDownstream = 25,
    quantapGridProveApplyOpLogWipeDrop = 26,
    quantapGridProveApplyOpClearOnlyClearHold = 27,
    quantapGridProveApplyOpClearScrubFreshWindow = 28,
    quantapGridProveApplyOpClearGaplessPreFenceFlag = 29,
    quantapGridProveApplyOpTapSoftFeedOff = 30,
    quantapGridProveApplyOpTapGridProveFromShield = 31,
    quantapGridProveApplyOpClearScrubSeekPending = 32
};

enum { quantapGridProveApplyExecMaxOps = 20 };

typedef struct QuantapGridProveApplyExecutionPlan {
    int32_t action;
    int32_t nextState;
    int32_t nextKind;
    int32_t useGaplessPreFence;
    int32_t releaseFromKeep;
    int32_t releaseFromScrub;
    int32_t count;
    int32_t ops[quantapGridProveApplyExecMaxOps];
} QuantapGridProveApplyExecutionPlan;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_grid_prove_apply_execution_plan(
    int state,
    int kind,
    int event,
    int gaplessPreFence,
    QuantapGridProveApplyExecutionPlan* outPlan);
#endif

typedef struct QuantapGridProveApplyRunInputs {
    int32_t gapless;
    int32_t softKeep;
    int32_t wasKeep;
    int32_t wasScrub;
} QuantapGridProveApplyRunInputs;

#if defined(__cplusplus) || !defined(__OBJC__)
/// Live session sensors for prove soft-keep (bound on run-handle `begin`).
void quantap_grid_prove_apply_run_inputs_from_plan(
    const QuantapGridProveApplyExecutionPlan* plan,
    int32_t tapGridSoftFeed,
    int32_t gridProveGaplessPreFence,
    QuantapGridProveApplyRunInputs* outInputs);
#endif

/// Keep-prove mailbox apply kinds (`quantapKeepProveApply*`).
enum {
    quantapKeepProvePostedOpApplyProvenSame = 1,
    quantapKeepProvePostedOpArmHardLeave = 2,
    quantapKeepProvePostedOpApplyDropRehunt = 3
};

enum { quantapKeepProvePostedExecMaxOps = 4 };

typedef struct QuantapKeepProvePostedExecutionPlan {
    int32_t applyKind;
    int32_t count;
    int32_t ops[quantapKeepProvePostedExecMaxOps];
} QuantapKeepProvePostedExecutionPlan;

QUANTAP_C_BRIDGE_END

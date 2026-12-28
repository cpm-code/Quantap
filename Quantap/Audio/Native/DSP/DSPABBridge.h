#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapDSPABSlotLive = 0,
    quantapDSPABSlotPreset = 1,
    quantapDSPABSlotBypass = 2
};

enum {
    quantapDSPABCycleNeedsDSP = 0,
    quantapDSPABCycleCycle = 1
};

enum {
    quantapDSPABOutputLiveFIR = 0,
    quantapDSPABOutputHold = 1,
    quantapDSPABOutputDual = 2
};

enum {
    quantapDSPABKindNone = 0,
    quantapDSPABKindPEQOff = 1,
    quantapDSPABKindPEQCurve = 2,
    quantapDSPABKindDSP = 3
};

enum {
    quantapDSPABGateNeedsDSP = 0,
    quantapDSPABGateAlreadyOn = 1,
    quantapDSPABGateHold = 2,
    quantapDSPABGateLive = 3
};

enum {
    quantapDSPABTargetHold = 0,
    quantapDSPABTargetPEQOff = 1,
    quantapDSPABTargetDSP = 2,
    quantapDSPABTargetPEQ = 3
};

typedef struct QuantapDSPABCompareTarget {
    int32_t kindCode;
    int32_t hasUUID;
    unsigned char uuidBytes[16];
} QuantapDSPABCompareTarget;

enum {
    quantapDSPABBlockAllow = -1,
    quantapDSPABBlockDSPOff = 0,
    quantapDSPABBlockPEQNeedsShaping = 1,
    quantapDSPABBlockPresetMissing = 2,
    quantapDSPABBlockPresetDSPOff = 3,
    quantapDSPABBlockPresetSameParameters = 4,
    quantapDSPABBlockPresetDifferentL = 5,
    quantapDSPABBlockPEQNotShaping = 6
};

typedef struct QuantapDSPABTapPad {
    int padA;
    int padB;
} QuantapDSPABTapPad;

typedef struct QuantapDSPABVerdict {
    int block;
    int liveL;
    int wantL;
} QuantapDSPABVerdict;

int quantap_dspab_slot_cycle(int slot, int presetReady);

int quantap_dspab_cycle_action_resolve(int dspOn);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dspab_output_resolve(int interp, int peq);

int quantap_dspab_output_needs_dual(int interp, int peq, int toneShaping);

int quantap_dspab_output_effective(int interp, int peq, int toneShaping);

int quantap_dspab_kind_resolve(int interp, int peq);
#endif

int quantap_dspab_target_needs_dual_interpolator(int targetKind);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dspab_gate_on(int interp, int peq);

int quantap_dspab_gate_action_resolve(int dspOn, int wantOn, int interp, int peq);
#endif

int quantap_dspab_should_kick_second_interpolator(int hasPipeline, int kind);

QuantapDSPABTapPad quantap_dspab_tap_pad_frames(int groupDelayA, int groupDelayB);
#if defined(__cplusplus) || !defined(__OBJC__)
QuantapDSPABTapPad quantap_dspab_egress_pad_frames(int delayOutA, int delayOutB);
#endif

int quantap_dspab_resolved_l_matches(
    int liveMode, int liveL, int presetMode, int presetResolvedL);

QuantapDSPABVerdict quantap_dspab_verdict(
    int targetKind,
    int dspEnabled,
    int liveL,
    int toneShaping,
    int hasDSPPreset,
    int dspUpsamplingEnabled,
    int liveMatchesDSP,
    int hasResolvedPresetL,
    int resolvedPresetL,
    int hasPEQPreset,
    int peqCurveShaping);

enum {
    quantapDSPABCostLiveOnly = 0,
    quantapDSPABCostHoldPack = 1,
    quantapDSPABCostSecondInterpolator = 2
};

typedef struct QuantapDSPABPlanFacts {
    int32_t interp;
    int32_t peq;
    int32_t dspOn;
    int32_t wantGateOn;
    int32_t hasPipeline;
    int32_t running;
    int32_t toneShaping;
    int32_t presetReady;
} QuantapDSPABPlanFacts;

typedef struct QuantapDSPABPlan {
    int32_t cycleAction;
    int32_t output;
    int32_t effectiveOutput;
    int32_t needsDual;
    int32_t kind;
    int32_t cost;
    int32_t gateAction;
    int32_t gateOn;
    int32_t shouldKick;
    int32_t liveToneBypass;
    int32_t compareToneBypass;
    int32_t secondLive;
    int32_t keepDual;
    int32_t radiosEnabled;
    int32_t reminderTriangle;
    int32_t presetRadioEnabled;
    int32_t targetKind;
} QuantapDSPABPlan;

int quantap_dspab_cost_resolve(int output);

void quantap_dspab_plan(
    const QuantapDSPABPlanFacts* _Nullable facts,
    QuantapDSPABPlan* _Nullable out);

QUANTAP_C_BRIDGE_END

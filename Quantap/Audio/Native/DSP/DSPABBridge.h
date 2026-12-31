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

QUANTAP_C_BRIDGE_END
